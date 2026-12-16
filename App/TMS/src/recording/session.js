// Owner: Time And Time Studio
// Date: 2026-11-18
//
// One local screen recording at a time. Video comes from the existing DRM/KMS
// media engine (H.264 Matroska), audio from the native PipeWire capture, and
// FFmpeg only copies the video bitstream into Matroska before a final MP4
// remux. No second video encode is performed.

import crypto from 'node:crypto';
import fsp from 'node:fs/promises';
import path from 'node:path';
import { execFile, spawn } from 'node:child_process';
import { promisify } from 'node:util';
import { NotFoundError, StreamError, ValidationError } from '../core/errors.js';
import { tmosFfmpegEnv } from '../stream/ffmpeg.js';
import {
  RECORDING_FPS,
  RECORDING_HEIGHT,
  RECORDING_WIDTH,
  buildRecorderArgs,
  probeRecording,
  remuxRecording,
  transcodeRecording,
} from './media.js';

const execFileAsync = promisify(execFile);
const ACTIVE_STATES = new Set(['starting', 'recording', 'finalizing']);
const SAFE_ID = /^[A-Za-z0-9][A-Za-z0-9._-]{0,180}$/;

function clockStamp(date) {
  const pad = (value) => String(value).padStart(2, '0');
  return [
    date.getFullYear(), pad(date.getMonth() + 1), pad(date.getDate()),
  ].join('-') + '_' + [
    pad(date.getHours()), pad(date.getMinutes()), pad(date.getSeconds()),
  ].join('-');
}

function clamp(value, min, max) {
  const number = Number(value);
  if (!Number.isFinite(number)) return min;
  return Math.max(min, Math.min(max, number));
}

function waitForClose(child, timeoutMs = 20_000) {
  if (!child || child.exitCode !== null || child.signalCode !== null) return Promise.resolve();
  return new Promise((resolve) => {
    let settled = false;
    const finish = () => {
      if (settled) return;
      settled = true;
      clearTimeout(timer);
      resolve();
    };
    child.once('close', finish);
    child.once('error', finish);
    const timer = setTimeout(() => {
      try { child.kill('SIGTERM'); } catch { /* already gone */ }
      setTimeout(() => {
        if (child.exitCode === null && child.signalCode === null) {
          try { child.kill('SIGKILL'); } catch { /* already gone */ }
        }
        finish();
      }, 2000).unref?.();
    }, timeoutMs);
    timer.unref?.();
  });
}

export function createRecordingManager({
  recordingsDir,
  desktop,
  nativeAudio,
  ffmpegPath = 'ffmpeg',
  ffprobePath = 'ffprobe',
  readSettings = () => ({}),
  spawnFn = spawn,
  execFileFn = execFileAsync,
  logger = null,
  now = () => Date.now(),
  maxDurationMs = 60 * 60 * 1000,
  minFreeBytes = 2 * 1024 * 1024 * 1024,
  diskCheckMs = 5000,
  remuxFn = remuxRecording,
  transcodeFn = transcodeRecording,
  probeFn = probeRecording,
  vaapiDevice = null,
} = {}) {
  if (typeof recordingsDir !== 'string' || recordingsDir.trim() === '') {
    throw new TypeError('createRecordingManager: recordingsDir is required');
  }
  if (!desktop || typeof desktop.startPublisher !== 'function') {
    throw new TypeError('createRecordingManager: desktop capture is required');
  }
  const baseDir = path.resolve(recordingsDir);
  let session = null;
  let lastResult = null;

  function status() {
    if (!session) {
      return {
        state: lastResult?.state ?? 'idle',
        ...(lastResult ?? {}),
        width: RECORDING_WIDTH,
        height: RECORDING_HEIGHT,
        fps: RECORDING_FPS,
        directory: baseDir,
      };
    }
    const elapsedMs = session.state === 'ready' && lastResult?.durationMs
      ? lastResult.durationMs
      : session.startedAt ? Math.max(0, now() - session.startedAt) : 0;
    return {
      state: session.state,
      id: session.id,
      startedAt: session.startedAt ? new Date(session.startedAt).toISOString() : null,
      elapsedMs,
      width: RECORDING_WIDTH,
      height: RECORDING_HEIGHT,
      fps: RECORDING_FPS,
      audio: session.audio,
      microphone: session.microphone,
      capturedFrames: session.stats.captured,
      encodedFrames: session.stats.encoded,
      droppedFrames: session.stats.dropped,
      bytes: session.bytes,
      durationMs: session.state === 'ready' ? lastResult?.durationMs ?? null : null,
      url: session.state === 'ready' ? lastResult?.url ?? null : null,
      transcoded: session.transcoded === true,
      file: session.finalPath ? path.basename(session.finalPath) : null,
      directory: baseDir,
      error: session.error,
      warning: session.warning ?? null,
      recoveryFile: session.recoveryFile ? path.basename(session.recoveryFile) : null,
    };
  }

  function resetFailedSession() {
    if (session && !ACTIVE_STATES.has(session.state)) {
      session = null;
    }
  }

  async function teardown(current, { resumePreview = true, keepTemp = true } = {}) {
    if (current.stopping) return;
    current.stopping = true;
    if (current.timer) { clearInterval(current.timer); current.timer = null; }
    if (current.capture) {
      try { await current.capture.stop({ resumePreview }); }
      catch (error) { logger?.warn('recording capture stop failed', { message: error.message }); }
      current.capture = null;
    }
    try { await nativeAudio?.stop(); }
    catch (error) { logger?.warn('recording audio stop failed', { message: error.message }); }
    try { current.child?.stdio?.[3]?.end(); } catch { /* ignore */ }
    try { current.child?.stdin?.end(); } catch { /* ignore */ }
    await waitForClose(current.child);
    if (current.tempPath) {
      if (!keepTemp) {
        await fsp.rm(current.tempPath, { force: true }).catch(() => {});
      } else {
        const stat = await fsp.stat(current.tempPath).catch(() => null);
        if (stat?.size > 0) {
          const recovery = path.join(baseDir, `${current.id}.mkv`);
          try {
            await fsp.rename(current.tempPath, recovery);
            current.recoveryFile = recovery;
          } catch { /* keep the hidden temp file instead */ }
        } else {
          await fsp.rm(current.tempPath, { force: true }).catch(() => {});
        }
      }
    }
  }

  function fail(current, cause) {
    if (!current || session !== current || ['failed', 'finalizing', 'ready'].includes(current.state)) return;
    current.state = 'failed';
    current.error = cause?.message || String(cause);
    current.stopping = false;
    logger?.error('screen recording failed', { message: current.error });
    current.cleanupPromise = teardown(current).catch((error) => {
      logger?.warn('recording teardown failed', { message: error.message });
    });
  }

  async function writeSidecar(current, info) {
    const file = path.join(baseDir, `${current.id}.json`);
    await fsp.writeFile(file, `${JSON.stringify({
      id: current.id,
      file: path.basename(current.finalPath),
      createdAt: new Date(current.startedAt || now()).toISOString(),
      width: info.width,
      height: info.height,
      fps: info.fps,
      durationMs: info.durationMs,
      audio: info.audio,
      microphone: current.microphone,
      bytes: current.bytes,
      transcoded: current.transcoded,
    }, null, 2)}\n`, { mode: 0o600 });
  }

  async function finalize(current, reason = 'requested', { resumePreview = true } = {}) {
    if (!current || current.state === 'finalizing' || current.state === 'failed' || current.state === 'ready') {
      return status();
    }
    current.state = 'finalizing';
    if (current.timer) { clearInterval(current.timer); current.timer = null; }
    const elapsed = current.startedAt ? now() - current.startedAt : 0;
    current.startedAt = current.startedAt || now();

    if (current.capture) {
      try { await current.capture.stop({ resumePreview }); }
      catch (error) { logger?.warn('recording capture stop failed', { message: error.message }); }
      current.capture = null;
    }
    try { await nativeAudio?.stop(); }
    catch (error) { logger?.warn('recording audio stop failed', { message: error.message }); }
    try { current.child?.stdio?.[3]?.end(); } catch { /* ignore */ }
    try { current.child?.stdin?.end(); } catch { /* ignore */ }
    await waitForClose(current.child);

    const tempStat = await fsp.stat(current.tempPath).catch(() => null);
    current.bytes = tempStat?.size ?? 0;
    if (!tempStat || tempStat.size === 0) {
      current.state = 'failed';
      current.error = 'The screen recording produced no video data.';
      await fsp.rm(current.tempPath, { force: true }).catch(() => {});
      return status();
    }

    current.finalPath = path.join(baseDir, `${current.id}.mp4`);
    try {
      let info;
      try {
        await remuxFn(ffmpegPath, current.tempPath, current.finalPath, execFileFn);
        info = await probeFn(ffprobePath, current.finalPath, execFileFn, { audio: current.audio });
      } catch (error) {
        // The KMS engine follows the display refresh rate. If the source is not
        // exactly 60/1 (59.94 Hz panels, 30/50 Hz modes), do one VA-API
        // transcode with an fps=60 filter instead of shipping a wrong rate.
        if (error?.code !== 'RECORDING_INVALID' || !vaapiDevice) throw error;
        logger?.warn('recording is not CFR 60; transcoding once with VA-API', {
          message: error.message, device: vaapiDevice,
        });
        await transcodeFn(ffmpegPath, current.tempPath, current.finalPath, vaapiDevice, execFileFn);
        current.transcoded = true;
        info = await probeFn(ffprobePath, current.finalPath, execFileFn, { audio: current.audio });
      }
      const finalStat = await fsp.stat(current.finalPath);
      current.bytes = finalStat.size;
      await fsp.rm(current.tempPath, { force: true });
      await writeSidecar(current, info);
      current.state = 'ready';
      current.error = null;
      current.warning = reason === 'limit'
        ? 'Recording stopped automatically at the 60 minute limit.'
        : reason === 'disk'
          ? 'Recording stopped automatically because free disk space fell below 2 GiB.'
          : reason === 'shutdown'
            ? 'Recording was finalized while TMS was closing.'
            : null;
      lastResult = {
        state: 'ready',
        id: current.id,
        file: path.basename(current.finalPath),
        url: `/api/recordings/${encodeURIComponent(current.id)}/file`,
        startedAt: new Date(current.startedAt).toISOString(),
        elapsedMs: info.durationMs,
        durationMs: info.durationMs,
        width: info.width,
        height: info.height,
        fps: info.fps,
        audio: info.audio,
        microphone: current.microphone,
        bytes: finalStat.size,
        transcoded: current.transcoded,
        warning: current.warning,
        directory: baseDir,
      };
      logger?.info('screen recording ready', {
        file: current.finalPath, durationMs: info.durationMs, audio: info.audio,
      });
      return status();
    } catch (error) {
      await fsp.rm(current.finalPath, { force: true }).catch(() => {});
      const recovery = path.join(baseDir, `${current.id}.mkv`);
      try {
        await fsp.rename(current.tempPath, recovery);
        current.recoveryFile = recovery;
      } catch { /* leave the temporary file in place */ }
      current.state = 'failed';
      current.error = `Recording could not be finalized: ${error.message}`;
      logger?.error('screen recording finalize failed', { message: current.error });
      lastResult = null;
      return status();
    } finally {
      if (elapsed > 0) current.elapsedMs = elapsed;
    }
  }

  async function guard(current) {
    if (session !== current || current.state !== 'recording') return;
    if (now() - current.startedAt >= maxDurationMs) {
      logger?.warn('screen recording reached the duration limit');
      await finalize(current, 'limit');
      return;
    }
    try {
      const stat = await fsp.statfs(baseDir);
      if (stat.bavail * stat.bsize < minFreeBytes) {
        logger?.warn('screen recording stopped: low disk space');
        await finalize(current, 'disk');
        return;
      }
    } catch { /* statfs is best effort */ }
    const stat = await fsp.stat(current.tempPath).catch(() => null);
    if (stat) current.bytes = stat.size;
  }

  async function start(options = {}) {
    if (session && ACTIVE_STATES.has(session.state)) {
      throw new StreamError('A screen recording is already in progress', {
        code: 'RECORDING_ALREADY_RUNNING', status: 409,
      });
    }
    if (session?.cleanupPromise) await session.cleanupPromise.catch(() => {});
    resetFailedSession();
    const capture = desktop.status?.() ?? {};
    if (!capture.displayId) {
      throw new ValidationError('Start DRM/KMS screen capture before recording', {
        code: 'SCREEN_CAPTURE_REQUIRED', status: 409,
      });
    }
    if (!capture.hasFrame) {
      throw new ValidationError('Wait for a DRM/KMS preview frame before recording', {
        code: 'SCREEN_CAPTURE_REQUIRED', status: 409,
      });
    }
    const settings = readSettings() || {};
    const audio = options.audio !== false;
    const microphone = audio && Boolean(options.micEnabled);
    const mic = {
      ...settings,
      enabled: microphone,
      device: typeof options.micDevice === 'string' ? options.micDevice : '',
      micVolume: clamp(options.micVolume ?? settings.micVolume ?? 1.5, 0, 4),
      micGate: clamp(options.micGate ?? settings.micGate ?? 0, 0, 100),
      noiseSuppression: options.noiseSuppression !== undefined
        ? Boolean(options.noiseSuppression)
        : settings.noiseSuppression !== false,
    };
    const desktopVolume = clamp(options.desktopVolume ?? settings.desktopVolume ?? 1, 0, 2);

    await fsp.mkdir(baseDir, { recursive: true, mode: 0o700 });
    const id = `TMS-${clockStamp(new Date(now()))}-${crypto.randomBytes(3).toString('hex')}`;
    const tempPath = path.join(baseDir, `.recording-${id}.mkv`);
    const current = {
      id,
      state: 'starting',
      startedAt: 0,
      audio,
      microphone,
      tempPath,
      finalPath: null,
      recoveryFile: null,
      bytes: 0,
      stats: { captured: 0, encoded: 0, dropped: 0 },
      child: null,
      capture: null,
      timer: null,
      stderr: '',
      error: null,
      warning: null,
      stopping: false,
      transcoded: false,
    };
    session = current;
    lastResult = null;

    try {
      const child = spawnFn(ffmpegPath, buildRecorderArgs(tempPath, { audio }), {
        stdio: ['pipe', 'ignore', 'pipe', 'pipe'],
        env: tmosFfmpegEnv(),
      });
      current.child = child;
      child.stderr?.setEncoding?.('utf8');
      child.stderr?.on?.('data', (chunk) => {
        current.stderr = `${current.stderr}${chunk}`.slice(-4000);
      });
      child.once?.('error', (error) => fail(current, new Error(`FFmpeg recorder could not start: ${error.message}`)));
      child.once?.('close', (code, signal) => {
        if (session !== current || current.stopping || current.state !== 'recording') return;
        fail(current, new Error(
          `The recording encoder stopped (${code ?? signal ?? 'unknown'})${current.stderr.trim() ? `: ${current.stderr.trim().slice(-400)}` : ''}`,
        ));
      });

      if (audio) {
        await nativeAudio.start({
          audioPipe: child.stdio?.[3],
          onAudioFrame: (bytes) => {
            if (session === current) current.audioBytes = (current.audioBytes || 0) + bytes;
          },
          volume: desktopVolume,
          mic,
        });
      }

      current.capture = await desktop.startPublisher({
        fps: RECORDING_FPS,
        destination: child.stdin,
        onStatus: (report) => {
          if (session !== current || !report) return;
          current.stats.captured = Number(report.captured) || 0;
          current.stats.encoded = Number(report.encoded) || 0;
          current.stats.dropped = Number(report.dropped) || 0;
          if (report.state === 'failed' && current.state === 'recording') {
            fail(current, new Error('The DRM/KMS media engine reported a recording failure'));
          }
        },
      });
      current.capture.child?.once?.('close', (code, signal) => {
        if (session !== current || current.stopping || current.state !== 'recording') return;
        fail(current, new Error(`The DRM/KMS media engine stopped (${code ?? signal ?? 'unknown'})`));
      });

      current.startedAt = now();
      current.state = 'recording';
      current.timer = setInterval(() => {
        void guard(current).catch((error) => logger?.warn('recording guard failed', { message: error.message }));
      }, diskCheckMs);
      current.timer.unref?.();
      logger?.info('screen recording started', {
        id: current.id, audio, microphone, directory: baseDir,
      });
      return status();
    } catch (error) {
      current.state = 'failed';
      current.error = `Could not start screen recording: ${error.message}`;
      logger?.error('screen recording start failed', { message: current.error });
      await teardown(current, { resumePreview: true, keepTemp: false });
      if (capture.displayId && typeof desktop.start === 'function') {
        await desktop.start({ displayId: capture.displayId, fps: RECORDING_FPS }).catch((restoreError) => {
          logger?.warn('could not restore DRM/KMS preview after recording failure', { message: restoreError.message });
        });
      }
      throw new StreamError(current.error, {
        code: 'RECORDING_START_FAILED', status: 503, cause: error,
      });
    }
  }

  async function stop() {
    if (!session) {
      throw new StreamError('No screen recording is in progress', {
        code: 'RECORDING_NOT_RUNNING', status: 409,
      });
    }
    if (session.state === 'finalizing') return status();
    if (!['starting', 'recording'].includes(session.state)) {
      throw new StreamError('No screen recording is in progress', {
        code: 'RECORDING_NOT_RUNNING', status: 409,
      });
    }
    if (session.state === 'starting') {
      throw new StreamError('The screen recording is still starting', {
        code: 'RECORDING_STARTING', status: 409,
      });
    }
    return finalize(session, 'requested');
  }

  async function list() {
    let entries;
    try { entries = await fsp.readdir(baseDir, { withFileTypes: true }); }
    catch { return []; }
    const recordings = [];
    for (const entry of entries) {
      if (!entry.isFile() || !/^[A-Za-z0-9][A-Za-z0-9._-]*\.mp4$/.test(entry.name)) continue;
      const id = path.basename(entry.name, '.mp4');
      if (!SAFE_ID.test(id)) continue;
      if (session && ['starting', 'recording', 'finalizing'].includes(session.state) && session.id === id) continue;
      const file = path.join(baseDir, entry.name);
      const stat = await fsp.stat(file).catch(() => null);
      if (!stat?.isFile()) continue;
      let meta = {};
      try { meta = JSON.parse(await fsp.readFile(path.join(baseDir, `${id}.json`), 'utf8')); } catch { /* optional */ }
      recordings.push({
        id,
        name: id,
        file: entry.name,
        url: `/api/recordings/${encodeURIComponent(id)}/file`,
        bytes: stat.size,
        createdAt: meta.createdAt || stat.birthtime.toISOString(),
        durationMs: Number(meta.durationMs) || null,
        width: Number(meta.width) || RECORDING_WIDTH,
        height: Number(meta.height) || RECORDING_HEIGHT,
        fps: Number(meta.fps) || RECORDING_FPS,
        audio: meta.audio !== false,
        microphone: meta.microphone === true,
      });
    }
    return recordings.sort((a, b) => String(b.createdAt).localeCompare(String(a.createdAt)));
  }

  function recordingFile(id) {
    if (typeof id !== 'string' || !SAFE_ID.test(id)) {
      throw new ValidationError('Invalid recording ID', { code: 'INVALID_RECORDING_ID' });
    }
    const file = path.join(baseDir, `${id}.mp4`);
    return { file, sidecar: path.join(baseDir, `${id}.json`) };
  }

  async function remove(id) {
    if (session?.id === id && ACTIVE_STATES.has(session.state)) {
      throw new StreamError('Stop the active recording before deleting it', {
        code: 'RECORDING_ACTIVE', status: 409,
      });
    }
    const { file, sidecar } = recordingFile(id);
    const stat = await fsp.stat(file).catch(() => null);
    if (!stat?.isFile()) throw new NotFoundError('Recording not found');
    await Promise.all([fsp.rm(file, { force: true }), fsp.rm(sidecar, { force: true })]);
    return { deleted: true, id };
  }

  async function cleanupStale(maxAgeMs = 24 * 60 * 60 * 1000) {
    let entries;
    try { entries = await fsp.readdir(baseDir, { withFileTypes: true }); }
    catch { return; }
    const cutoff = now() - maxAgeMs;
    for (const entry of entries) {
      if (!entry.isFile() || !entry.name.startsWith('.recording-')) continue;
      const file = path.join(baseDir, entry.name);
      const stat = await fsp.stat(file).catch(() => null);
      if (stat && stat.mtimeMs < cutoff) await fsp.rm(file, { force: true }).catch(() => {});
    }
  }

  async function shutdown() {
    const current = session;
    if (!current) {
      await nativeAudio?.stop().catch(() => {});
      return;
    }
    if (current.state === 'recording' || current.state === 'starting') {
      current.stopping = false;
      await finalize(current, 'shutdown', { resumePreview: false }).catch((error) => {
        logger?.warn('recording shutdown finalize failed', { message: error.message });
      });
      if (current.state !== 'ready') {
        current.stopping = false;
        await teardown(current, { resumePreview: false });
      }
    } else {
      if (current.state === 'finalizing') {
        const deadline = now() + 25_000;
        while (current.state === 'finalizing' && now() < deadline) {
          await new Promise((resolve) => setTimeout(resolve, 100));
        }
      }
      if (current.cleanupPromise) await current.cleanupPromise.catch(() => {});
      await waitForClose(current.child).catch(() => {});
      await nativeAudio?.stop().catch(() => {});
    }
  }

  return {
    start,
    stop,
    status,
    list,
    file: recordingFile,
    remove,
    cleanupStale,
    shutdown,
    busy: () => Boolean(session && ACTIVE_STATES.has(session.state)),
  };
}
