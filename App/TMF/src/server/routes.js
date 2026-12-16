// Owner: Time And Time Studio
// Date: 2026-10-11 19:30 +0700

import path from 'node:path';
import os from 'node:os';
import { randomUUID } from 'node:crypto';
import fsp from 'node:fs/promises';
import { spawn } from 'node:child_process';
import { createRouter } from './router.js';
import { NotFoundError, ValidationError } from '../core/errors.js';
import { publicConfig } from '../core/config.js';
import { assignChooserWindow, claimChooserWindow, chooserResult, chooserWindowWasClaimed, completeChooserRequest, createChooserRequest, listChooserRequests, waitForChooserResult } from './chooser.js';
import { listDirectory, searchDirectory, measureDirectorySize, statEntry } from '../files/list.js';
import { serveFile } from '../files/serve.js';
import { readTextFile } from '../files/text.js';
import { removeTarget, removeTargetsWithProgress, renameTarget, copyTarget, transferTargets, createDirectory, createEmptyFile, extractArchive, createArchive, getArchiveFormats, writeTextTarget } from '../files/manage.js';
import { getPlayableSource, pruneMediaCache } from '../files/transcode.js';
import { streamVideoFrames, streamAudioPcm, probeMedia, getImageThumbnailSource, getHighResImageSource, isRawImage } from '../files/media.js';
import { playAudio, stopAudio, stopWindowAudio, audioStatus } from '../files/play.js';
import { listDisks, performDiskAction } from '../disks.js';

const extractionJobs = new Map();
const archiveJobs = new Map();
const transferJobs = new Map();
const deleteJobs = new Map();
const WINDOW_SESSION_STALE_MS = 5 * 60 * 1000;

function pruneExtractionJob(id) {
  const timer = setTimeout(() => extractionJobs.delete(id), 5 * 60 * 1000);
  timer.unref?.();
}

function pruneArchiveJob(id) {
  const timer = setTimeout(() => archiveJobs.delete(id), 5 * 60 * 1000);
  timer.unref?.();
}

function spawnDetachedApp(command, args) {
  return new Promise((resolve, reject) => {
    const proc = spawn(command, args, {
      stdio: 'ignore',
      detached: true,
    });
    proc.once('error', reject);
    proc.once('spawn', () => {
      proc.unref();
      resolve();
    });
  });
}

async function findTmtLauncher(config) {
  const candidates = [
    process.env.TMT_LAUNCHER,
    '/opt/tmos/apps/tmt/run-tmt.sh',
    path.resolve(config.projectRoot, '..', 'TMT', 'run-tmt.sh'),
    path.resolve(config.projectRoot, '..', 'tmt', 'run-tmt.sh'),
  ].filter(Boolean);
  for (const candidate of candidates) {
    try { await fsp.access(candidate, 1); return candidate; } catch { /* try next install location */ }
  }
  return null;
}

function requireQueryPath(query, field = 'path') {
  const value = query.get(field);
  if (typeof value !== 'string' || value.trim() === '') {
    throw new ValidationError(`Query parameter "${field}" is required`, {
      details: { field },
    });
  }
  return value.trim();
}

export function createApiRouter({ config, logger, buildId = null, onWindowsClosed = null }) {
  const router = createRouter();
  const launchRequests = [];
  router.post('/api/launch/open', async ({ body }) => {
    if (!Array.isArray(body?.paths) || !body.paths.length || body.paths.length > 100 ||
        body.paths.some((value) => typeof value !== 'string' || !path.isAbsolute(value))) {
      throw new ValidationError('Specify up to 100 absolute local paths');
    }
    const entries = await Promise.all(body.paths.map(async (value) => statEntry(await fsp.realpath(value))));
    const now = Date.now();
    while (launchRequests.length && launchRequests[0].expires < now) launchRequests.shift();
    if (launchRequests.length >= 100) throw new ValidationError('Too many pending launches');
    launchRequests.push({ entries, expires: now + 60000 });
    return { status: 200, body: { ok: true } };
  });
  router.get('/api/launch/claim', () => {
    const now = Date.now();
    while (launchRequests.length && launchRequests[0].expires < now) launchRequests.shift();
    return { status: 200, body: { entries: launchRequests.shift()?.entries ?? [] } };
  });
  const windowSessions = new Map();
  const closedWindowSessions = new Set();
  let hasHadWindow = false;
  let shutdownRequested = false;
  let idleShutdownTimer = null;
  const closeWindowSession = (id) => {
    windowSessions.delete(id);
    closedWindowSessions.add(id);
    stopWindowAudio(id);
    for (const [childId, session] of windowSessions) {
      if (session.ownerId === id) closeWindowSession(childId);
    }
    if (!windowSessions.size) stopAudio();
  };
  const hasRunningTransfer = () => [...transferJobs.values()].some(job => job.status === 'running')
    || [...deleteJobs.values()].some(job => job.status === 'running');
  const requestShutdown = (delay = 0) => {
    // Keep the detached server alive until filesystem work has finished, even
    // when the window that started the transfer is closed or replaced.
    if (!onWindowsClosed || shutdownRequested || hasRunningTransfer()) return;
    shutdownRequested = true;
    const timer = setTimeout(() => {
      // A chooser or replacement window may register while shutdown is queued.
      // Recheck at the last moment so a new page cannot lose its server.
      if (windowSessions.size || hasRunningTransfer()) {
        shutdownRequested = false;
        maybeScheduleIdleShutdown();
        return;
      }
      onWindowsClosed();
    }, delay);
    timer.unref?.();
  };
  const maybeScheduleIdleShutdown = () => {
    if (!hasHadWindow || windowSessions.size || idleShutdownTimer) return;
    idleShutdownTimer = setTimeout(() => {
      idleShutdownTimer = null;
      if (windowSessions.size === 0) requestShutdown();
    }, 3000);
    idleShutdownTimer.unref?.();
  };
  const sessionSweep = setInterval(() => {
    // Renderer heartbeats can pause while Chromium renders very large folder
    // listings. Do not mistake a temporarily blocked renderer for a closed
    // window and stop the shared API server underneath an in-flight request.
    const staleBefore = Date.now() - WINDOW_SESSION_STALE_MS;
    for (const [id, session] of windowSessions) {
      if (session.lastSeen < staleBefore) closeWindowSession(id);
    }
    maybeScheduleIdleShutdown();
  }, 2000);
  sessionSweep.unref?.();

  router.get('/api/health', () => ({
    status: 200,
    body: { ok: true, name: config.name, version: config.version, buildId, pid: process.pid },
  }));

  router.post('/api/window/ping', ({ body }) => {
    if (typeof body?.id !== 'string' || !body.id || body.id.length > 100) {
      throw new ValidationError('A window session id is required');
    }
    if (body?.ownerId != null &&
        (typeof body.ownerId !== 'string' || !body.ownerId || body.ownerId.length > 100)) {
      throw new ValidationError('A valid owner window session id is required');
    }
    if (idleShutdownTimer) clearTimeout(idleShutdownTimer);
    idleShutdownTimer = null;
    hasHadWindow = true;
    const role = body.role === 'main' ? 'main' : 'auxiliary';
    const ownerId = role === 'auxiliary' ? body.ownerId ?? null : null;
    const parentAlive = role !== 'auxiliary' || !ownerId || !closedWindowSessions.has(ownerId);
    if (!parentAlive || closedWindowSessions.has(body.id))
      return { status: 200, body: { ok: true, parentAlive: false } };
    windowSessions.set(body.id, { lastSeen: Date.now(), role, ownerId });
    return { status: 200, body: { ok: true, parentAlive } };
  });

  router.post('/api/window/close', ({ body }) => {
    if (typeof body?.id === 'string') {
      closeWindowSession(body.id);
    }
    maybeScheduleIdleShutdown();
    return { status: 200, body: { ok: true } };
  });

  router.get('/api/config', () => ({
    status: 200,
    body: { ...publicConfig(config), home: os.homedir(), downloads: path.join(os.homedir(), 'Downloads') },
  }));

  router.get('/api/routes', () => ({
    status: 200,
    body: { routes: router.list() },
  }));

  router.get('/api/disks', async () => ({ status: 200, body: await listDisks() }));
  router.post('/api/disks/action', async ({ body }) => ({
    status: 200,
    body: await performDiskAction(body),
  }));

  router.get('/api/chooser/pending', ({ query }) => ({
    status: 200,
    body: { requests: listChooserRequests({ includeSeparate: query.get('includeSeparate') === 'true' }) },
  }));
  router.get('/api/chooser/claim-window', () => ({ status: 200, body: { id: claimChooserWindow() } }));
  router.get('/api/chooser/window-claimed', ({ query }) => ({
    status: 200,
    body: { claimed: chooserWindowWasClaimed(query.get('id') ?? '') },
  }));
  router.post('/api/chooser/request', ({ body }) => {
    const request = createChooserRequest(body);
    if (request.separateWindow) assignChooserWindow(request.id);
    return { status: 200, body: { id: request.id } };
  });
  router.get('/api/chooser/wait', async ({ query }) => {
    const id = requireQueryPath(query, 'id');
    const result = await waitForChooserResult({ id, result: chooserResult(id) });
    return { status: 200, body: result };
  });
  router.post('/api/chooser/complete', ({ body }) => {
    if (typeof body.id !== 'string' || typeof body.cancelled !== 'boolean') {
      throw new ValidationError('A chooser request id and cancelled flag are required');
    }
    const paths = Array.isArray(body.paths) && body.paths.every((path) => typeof path === 'string' && path.startsWith('/'))
      ? body.paths : [];
    if (!body.cancelled && paths.length === 0) throw new ValidationError('Select at least one file');
    if (!completeChooserRequest(body.id, { cancelled: body.cancelled, paths, name: typeof body.name === 'string' ? body.name : '' })) {
      throw new NotFoundError('The file chooser request has expired');
    }
    return { status: 200, body: { ok: true } };
  });

  // --- filesystem -------------------------------------------------------------

  router.get('/api/fs/list', async ({ query }) => {
    const dirPath = requireQueryPath(query);
    const result = await listDirectory(dirPath);
    return { status: 200, body: result };
  });

  router.get('/api/fs/search', async ({ query }) => {
    const dirPath = requireQueryPath(query);
    const term = query.get('q') ?? '';
    if (term.length > 256) throw new ValidationError('Search text is too long');
    return { status: 200, body: await searchDirectory(dirPath, term) };
  });

  router.get('/api/fs/stat', async ({ query }) => {
    const filePath = requireQueryPath(query);
    const entry = await statEntry(filePath);
    return { status: 200, body: entry };
  });

  router.get('/api/fs/dir-size', async ({ query }) => {
    const dirPath = requireQueryPath(query);
    return { status: 200, body: await measureDirectorySize(dirPath) };
  });

  // stream ไฟล์ — image เสิร์ฟตรง (ยกเว้น RAW .nef ที่แปลงเป็นภาพเต็มความละเอียด), video/audio แปลงเป็น h264/mp3 ก่อนถ้า codec ไม่รองรับใน TMA
  router.get('/api/fs/content', async ({ query, req, res }) => {
    const filePath = requireQueryPath(query);
    const entry = await statEntry(filePath);
    let servePath = filePath;
    if (entry.kind === 'video' || entry.kind === 'audio') {
      const src = await getPlayableSource(filePath, entry.kind, config.paths.cacheDir, logger);
      servePath = src.path;
    } else if (entry.kind === 'image' && isRawImage(filePath)) {
      servePath = await getHighResImageSource(filePath, config.paths.cacheDir);
    }
    await serveFile(req, res, servePath);
    // serveFile เขียน response เองแล้ว — return undefined = server ไม่ส่ง JSON ทับ
  });

  // Keep the preview pane full-resolution; the one-megapixel cap applies only
  // to grid-icon thumbnails.
  router.get('/api/fs/image-preview', async ({ query, req, res }) => {
    const filePath = requireQueryPath(query);
    const entry = await statEntry(filePath);
    if (entry.kind !== 'image') throw new ValidationError('This file is not an image');
    const servePath = isRawImage(filePath)
      ? await getHighResImageSource(filePath, config.paths.cacheDir)
      : filePath;
    await serveFile(req, res, servePath);
  });

  // HEAD สำหรับเช็크 size/content-type ก่อนเปิด
  router.get('/api/fs/size', async ({ query }) => {
    const filePath = requireQueryPath(query);
    const entry = await statEntry(filePath);
    return { status: 200, body: { path: entry.path, size: entry.size, kind: entry.kind, name: entry.name } };
  });

  router.get('/api/fs/text', async ({ query }) => {
    const filePath = requireQueryPath(query);
    const result = await readTextFile(filePath);
    return { status: 200, body: result };
  });

  router.post('/api/fs/text/save', async ({ body }) => {
    const result = await writeTextTarget(body?.path, body?.text);
    return { status: 200, body: result };
  });

  // TMA ปิด media pipeline — video stream เป็น raw RGB24 ให้ canvas เล่นเอง
  router.get('/api/fs/video/stream', async ({ query, res }) => {
    const filePath = requireQueryPath(query);
    const opts = {
      width: Number(query.get('w')) || undefined,
      fps: Number(query.get('fps')) || undefined,
      start: Number(query.get('start')) || 0,
      duration: Number(query.get('duration')) || undefined,
    };
    await streamVideoFrames(filePath, opts, res);
  });

  // Grid thumbnails: image sources are capped at one megapixel, and videos
  // use a small first-frame JPEG.
  router.get('/api/fs/thumb', async ({ query, req, res }) => {
    const filePath = requireQueryPath(query);
    const entry = await statEntry(filePath);
    if (entry.kind === 'image') {
      const thumbnailPath = await getImageThumbnailSource(filePath, config.paths.cacheDir);
      await serveFile(req, res, thumbnailPath);
      return;
    }
    if (entry.kind !== 'video') throw new ValidationError('This file has no thumbnail');
    const { spawn } = await import('node:child_process');
    await new Promise((resolve) => {
      const proc = spawn('ffmpeg', [
        '-hide_banner', '-loglevel', 'error',
        '-ss', '0.5',
        '-i', filePath,
        '-frames:v', '1',
        '-vf', 'scale=320:-2',
        '-f', 'mjpeg',
        'pipe:1',
      ], { stdio: ['ignore', 'pipe', 'ignore'] });
      res.setHeader('Content-Type', 'image/jpeg');
      res.setHeader('Cache-Control', 'public, max-age=3600');
      proc.stdout.pipe(res);
      proc.on('error', () => { if (!res.writableEnded) res.end(); resolve(); });
      proc.on('exit', () => { if (!res.writableEnded) res.end(); resolve(); });
      res.on('close', resolve);
    });
  });

  // audio stream เป็น raw PCM s16le ให้ Web Audio API เล่นเอง
  router.get('/api/fs/audio/stream', async ({ query, res }) => {
    const filePath = requireQueryPath(query);
    const opts = {
      rate: Number(query.get('rate')) || undefined,
      channels: Number(query.get('channels')) || undefined,
      start: Number(query.get('start')) || 0,
      duration: Number(query.get('duration')) || undefined,
    };
    await streamAudioPcm(filePath, opts, res);
  });

  // เล่นเสียงด้วย ffplay ฝั่ง server (TMA ไม่มี Web Audio output) — รองรับหลาย track พร้อมกัน
  router.post('/api/fs/audio/play', async ({ body }) => {
    const filePath = body?.path;
    if (typeof filePath !== 'string' || filePath.trim() === '') {
      throw new ValidationError('body.path is required');
    }
    const windowId = body?.windowId ?? null;
    if (windowId !== null && (typeof windowId !== 'string' || !windowId || windowId.length > 100))
      throw new ValidationError('A valid audio window id is required');
    if (windowId && closedWindowSessions.has(windowId))
      throw new ValidationError('The audio window has already closed');
    const start = Number(body?.start) || 0;
    const id = typeof body?.id === 'string' && body.id ? body.id : null;
    return { status: 200, body: playAudio(filePath, { start, id, windowId }) };
  });

  router.post('/api/fs/audio/stop', async ({ body }) => {
    const id = typeof body?.id === 'string' && body.id ? body.id : null;
    return { status: 200, body: stopAudio(id) };
  });

  router.get('/api/fs/audio/status', async ({ query }) => {
    const id = query.get('id');
    return { status: 200, body: audioStatus(id || null) };
  });

  router.post('/api/fs/delete', async ({ body }) => {
    const result = removeTarget(body?.path);
    return { status: 200, body: await result };
  });

  router.post('/api/fs/delete-jobs', ({ body }) => {
    if (!Array.isArray(body?.paths) || body.paths.length < 1 || body.paths.length > 1000 ||
        body.paths.some((value) => typeof value !== 'string' || !value.trim())) {
      throw new ValidationError('Select between 1 and 1,000 files or folders to delete');
    }
    const id = randomUUID();
    const job = {
      id, status:'running', phase:'scan', progress:null, completed:0, total:null,
      current:'', deleted:0, errors:[], error:null,
    };
    deleteJobs.set(id, job);
    void removeTargetsWithProgress(body.paths, (progress) => {
      job.phase = progress.phase;
      job.completed = progress.completed;
      job.total = progress.total;
      job.current = progress.current;
      job.progress = progress.percent === null ? null : Math.max(job.progress ?? 0, Math.min(99, progress.percent));
    }).then((result) => {
      job.status = 'complete';
      job.progress = 100;
      job.deleted = result.deleted;
      job.total = result.total;
      const timer = setTimeout(() => deleteJobs.delete(id), 5 * 60 * 1000);
      timer.unref?.();
      maybeScheduleIdleShutdown();
    }).catch((error) => {
      job.status = 'error';
      job.error = error?.message || 'Could not delete selected files';
      job.deleted = error?.details?.deleted ?? job.completed;
      job.total = error?.details?.total ?? job.total;
      job.errors = error?.details?.errors ?? [{ path:job.current || '', error:job.error }];
      const timer = setTimeout(() => deleteJobs.delete(id), 5 * 60 * 1000);
      timer.unref?.();
      maybeScheduleIdleShutdown();
    });
    return { status:202, body:{ id } };
  });

  router.get('/api/fs/delete-jobs/:id', ({ params }) => {
    const job = deleteJobs.get(params.id);
    if (!job) throw new NotFoundError('Delete job not found or expired');
    return { status:200, body:job };
  });

  router.post('/api/fs/mkdir', async ({ body }) => {
    const result = await createDirectory(body?.parent, body?.name);
    return { status: 200, body: result };
  });

  router.post('/api/fs/touch', async ({ body }) => {
    const result = await createEmptyFile(body?.parent, body?.name);
    return { status: 200, body: result };
  });

  router.post('/api/fs/extract', ({ body }) => {
    const id = randomUUID();
    const job = { id, progress: 0, status: 'running', result: null, error: null };
    extractionJobs.set(id, job);
    void extractArchive(body.archive, body.destination, (progress) => {
      job.progress = Math.max(job.progress, Math.min(100, progress));
    }).then((result) => {
      job.status = 'complete';
      job.progress = 100;
      job.result = result;
      pruneExtractionJob(id);
    }).catch((error) => {
      job.status = 'error';
      job.error = error?.message || 'Could not extract archive';
      pruneExtractionJob(id);
    });
    return { status: 202, body: { id } };
  });

  router.get('/api/fs/extract/:id', ({ params }) => {
    const job = extractionJobs.get(params.id);
    if (!job) throw new NotFoundError('Extraction job not found or expired');
    return { status: 200, body: { id: job.id, progress: job.progress, status: job.status, result: job.result, error: job.error } };
  });

  router.get('/api/fs/archive-formats', async () => ({
    status: 200,
    body: { formats: await getArchiveFormats() },
  }));

  router.post('/api/fs/archive', ({ body }) => {
    const id = randomUUID();
    const job = { id, progress: 0, status: 'running', result: null, error: null };
    archiveJobs.set(id, job);
    void createArchive(body?.sources, body?.destination, body?.name, body?.format, (progress) => {
      job.progress = Math.max(job.progress, Math.min(100, progress));
    }).then((result) => {
      job.status = 'complete';
      job.progress = 100;
      job.result = result;
      pruneArchiveJob(id);
    }).catch((error) => {
      job.status = 'error';
      job.error = error?.message || 'Could not create archive';
      pruneArchiveJob(id);
    });
    return { status: 202, body: { id } };
  });

  router.get('/api/fs/archive/:id', ({ params }) => {
    const job = archiveJobs.get(params.id);
    if (!job) throw new NotFoundError('Archive job not found or expired');
    return { status: 200, body: job };
  });

  router.post('/api/fs/transfer', ({ body }) => {
    const id = randomUUID();
    const job = { id, progress: 0, status: 'running', result: null, error: null };
    transferJobs.set(id, job);
    const sources = Array.isArray(body?.sources) ? body.sources : [body?.from];
    void transferTargets(sources, body?.toDir, body?.mode, body?.conflict, (progress) => {
      job.progress = Math.max(job.progress, Math.min(100, progress));
    }).then((result) => {
      if (result.conflict) {
        job.status = 'conflict';
        job.conflict = result.conflict;
      } else if (result.conflicts) {
        job.status = 'conflict';
        job.conflicts = result.conflicts;
        job.conflict = result.conflicts[0];
      } else {
        job.status = 'complete';
        job.progress = 100;
        job.result = result;
      }
      const timer = setTimeout(() => transferJobs.delete(id), 5 * 60 * 1000);
      timer.unref?.();
      maybeScheduleIdleShutdown();
    }).catch((error) => {
      job.status = 'error';
      job.error = error?.message || 'Could not copy or move files';
      const timer = setTimeout(() => transferJobs.delete(id), 5 * 60 * 1000);
      timer.unref?.();
      maybeScheduleIdleShutdown();
    });
    return { status: 202, body: { id } };
  });

  router.get('/api/fs/transfer/:id', ({ params }) => {
    const job = transferJobs.get(params.id);
    if (!job) throw new NotFoundError('Transfer job not found or expired');
    return { status: 200, body: job };
  });

  router.post('/api/fs/rename', async ({ body }) => {
    const result = await renameTarget(body?.from, body?.to);
    return { status: 200, body: result };
  });

  router.post('/api/fs/copy', async ({ body }) => {
    const result = await copyTarget(body?.from, body?.to);
    return { status: 200, body: result };
  });

  // เปิด TMT ในโฟลเดอร์ที่ระบุ
  router.post('/api/fs/terminal', async ({ body }) => {
    const dirPath = body?.path;
    if (typeof dirPath !== 'string' || dirPath.trim() === '') {
      throw new ValidationError('body.path is required');
    }
    const abs = path.resolve(dirPath);
    const dirStat = await (await import('node:fs/promises')).stat(abs).catch(() => null);
    if (!dirStat?.isDirectory()) {
      throw new ValidationError(`Not a directory: ${abs}`, { details: { path: abs } });
    }
    const launcher = await findTmtLauncher(config);
    if (!launcher) throw new ValidationError('TMT is not installed or its launcher is not executable.');
    try {
      await spawnDetachedApp(launcher, ['--working-directory', abs]);
    } catch (error) {
      if (error?.code === 'ENOENT') throw new ValidationError('TMT could not be started; check its installation.');
      throw error;
    }
    return { status: 200, body: { opened: true, path: abs } };
  });

  router.post('/api/fs/run', async ({ body }) => {
    if (typeof body?.path !== 'string' || !body.path.trim()) throw new ValidationError('body.path is required');
    const filePath = path.resolve(body.path.trim());
    const stat = await fsp.lstat(filePath).catch(() => null);
    if (!stat?.isFile() || stat.isSymbolicLink()) throw new ValidationError('Only regular files can be run');
    const isScript = filePath.toLowerCase().endsWith('.sh');
    if (!isScript && !(stat.mode & 0o111)) throw new ValidationError('File does not have execute permission');

    const launcher = await findTmtLauncher(config);
    if (!launcher) throw new ValidationError('TMT is not installed or its launcher is not executable.');
    const quote = (value) => "'" + value.replaceAll("'", "'\\''") + "'";
    const command = isScript && !(stat.mode & 0o111)
      ? `bash -- ${quote(filePath)}` : quote(filePath);
    await spawnDetachedApp(launcher, [
      '--working-directory', path.dirname(filePath), '--command', command,
    ]);
    return { status: 200, body: { opened: true, path: filePath, terminal: true } };
  });

  return router;
}
