// Owner: Time And Time Studio
// Date: 2026-10-16 11:00 +0700

import { readFileSync } from 'node:fs';
import { createHash } from 'node:crypto';
import { createReadStream } from 'node:fs';
import fsp from 'node:fs/promises';
import { ValidationError, NotFoundError } from '../core/errors.js';
import {
  publicConfig,
  readStreamSettings,
  redactRtmpUrl,
  writeStreamSettings,
  qualityPreset,
} from '../core/config.js';
import { createRouter } from './router.js';

// Freeze at module load so a running process cannot claim a newly copied API.
const apiRevision = createHash('sha256').update(readFileSync(new URL('./routes.js', import.meta.url))).digest('hex');
const startedAt = Date.now();

const START_BODY_KEYS = new Set([
  'rtmp',
  'quality',
  'micVolume',
  'micGate',
  'nearVoice',
  'noiseSuppression',
  'audio',
  'desktopVolume',
  'micEnabled',
  'micDevice',
  'source',
]);
const CONFIG_BODY_KEYS = new Set(['rtmp', 'quality', 'micVolume', 'micGate', 'nearVoice', 'noiseSuppression']);
const RECORDING_BODY_KEYS = new Set([
  'audio',
  'desktopVolume',
  'micEnabled',
  'micDevice',
  'micVolume',
  'micGate',
  'noiseSuppression',
]);

function assertKnownKeys(body, allowed, what) {
  if (body === null || typeof body !== 'object' || Array.isArray(body)) {
    throw new ValidationError(`${what} body must be a JSON object`);
  }
  const unknown = Object.keys(body).filter((key) => !allowed.has(key));
  if (unknown.length > 0) {
    throw new ValidationError(`Unknown field: ${unknown[0]}`, {
      code: 'FIELD_UNKNOWN',
      details: { unknown, allowed: [...allowed] },
    });
  }
}

async function sendRecordingFile(req, res, file) {
  let stat;
  try { stat = await fsp.stat(file); }
  catch { throw new NotFoundError('Recording not found'); }
  if (!stat.isFile()) throw new NotFoundError('Recording not found');

  const size = stat.size;
  const headers = {
    'Content-Type': 'video/mp4',
    'Accept-Ranges': 'bytes',
    'Cache-Control': 'no-store',
  };
  let start = 0;
  let end = size - 1;
  let status = 200;

  const rawRange = req.headers.range;
  if (typeof rawRange === 'string' && rawRange.trim() !== '') {
    const match = /^bytes=(\d*)-(\d*)$/.exec(rawRange.trim());
    if (!match || (match[1] === '' && match[2] === '')) {
      res.writeHead(416, { ...headers, 'Content-Range': `bytes */${size}` });
      res.end();
      return;
    }
    if (match[1] === '') {
      const suffix = Number(match[2]);
      start = Math.max(0, size - suffix);
    } else {
      start = Number(match[1]);
    }
    if (match[2] !== '') end = Math.min(size - 1, Number(match[2]));
    if (!Number.isSafeInteger(start) || !Number.isSafeInteger(end) || start < 0 || start > end || start >= size) {
      res.writeHead(416, { ...headers, 'Content-Range': `bytes */${size}` });
      res.end();
      return;
    }
    status = 206;
    headers['Content-Range'] = `bytes ${start}-${end}/${size}`;
  }

  headers['Content-Length'] = end - start + 1;
  res.writeHead(status, headers);
  if (req.method === 'HEAD') {
    res.end();
    return;
  }
  await new Promise((resolve, reject) => {
    const stream = createReadStream(file, { start, end });
    stream.on('error', reject);
    stream.on('close', resolve);
    res.on('close', () => { stream.destroy(); resolve(); });
    stream.on('end', resolve);
    stream.pipe(res);
  });
}

export function createApiRouter({ config, logger, stream, ffmpeg = null, overlay = null, phone = null, desktop = null, recording = null, tts = null, tiktokGateway = null }) {
  if (!stream) throw new TypeError('createApiRouter: stream manager is required');
  const router = createRouter();

  router.get('/api/health', () => ({
    ok: true,
    apiRevision,
    name: config.name,
    version: config.version,
    uptimeMs: Date.now() - startedAt,
    platform: { os: 'linux', session: 'wayland' },
    ffmpeg,
    stream: stream.status(),
    recording: recording?.status() ?? { state: 'unavailable' },
  }));

  router.get('/api/config', () => ({
    ...publicConfig(config),
    stream: readStreamSettings(config),
  }));

  router.patch('/api/config', async ({ body }) => {
    assertKnownKeys(body, CONFIG_BODY_KEYS, 'Settings');
    const before = readStreamSettings(config);
    if ('quality' in body && body.quality !== before.quality && stream.busy?.()) {
      throw new ValidationError('Stop the RTMP stream before changing the global FPS mode');
    }
    const saved = writeStreamSettings(config, body);
    if (saved.quality !== before.quality) {
      const fps = qualityPreset(saved.quality).fps;
      await desktop?.setTargetFps?.(fps);
      overlay?.setFps?.(fps);
      await phone?.setFps?.(fps);
    }
    stream.configureAudio(saved);
    logger?.info('settings saved', {
      rtmp: redactRtmpUrl(saved.rtmpUrl),
      quality: saved.quality,
      micVolume: saved.micVolume,
      micGate: saved.micGate,
      noiseSuppression: saved.noiseSuppression,
    });
    return { ...publicConfig(config), stream: saved };
  });

  router.get('/api/tts', () => ({...tts?.status(), settings: tts?.settings(), gateway: tiktokGateway?.status() ?? {state:'unavailable'}}));
  router.patch('/api/tts', ({ body }) => { if (!tts) throw new ValidationError('TTS is unavailable'); if(['waiting','starting','running'].includes(tiktokGateway?.status().state))throw new ValidationError('Stop TTS before changing gateway credentials'); return tts.configure(body); });
  router.post('/api/tts/start', () => { if (!tts || !tiktokGateway) throw new ValidationError('TTS gateway is unavailable'); if (!['live','starting'].includes(stream.status().state)) throw new ValidationError('Start the stream before starting TTS'); if (!tts.status().configured) throw new ValidationError('Set the Azure Speech key and region first'); return tiktokGateway.start(); });
  router.post('/api/tts/stop', () => { if (!tiktokGateway) throw new ValidationError('TTS gateway is unavailable'); return tiktokGateway.stop(); });
  router.post('/api/tts/test', ({ body }) => { if (!tts) throw new ValidationError('TTS is unavailable'); if (typeof body.text !== 'string' || !body.text.trim() || body.text.length > 1000) throw new ValidationError('Enter text up to 1000 characters'); if (!tts.enqueue(body.text)) throw new ValidationError('TTS queue is full or the text was filtered'); return {queued:true,...tts.status()}; });
  router.post('/api/tts/play-next', async ({ res }) => {
    if (!tts) throw new ValidationError('TTS is unavailable');
    const played = await tts.playNext();
    if (!played) { res.writeHead(204); res.end(); return; }
    return { ok: true, ...tts.status() };
  });
  router.post('/api/tts/complete', ({ body }) => { if (!tts) throw new ValidationError('TTS is unavailable'); if(typeof body.id!=='string'||!tts.finishAudio(body.id,body.success!==false))throw new ValidationError('TTS audio request expired'); return {ok:true,...tts.status()}; });
  router.post('/events', ({ body }) => { if (!tts) throw new ValidationError('TTS is unavailable'); tts.acceptEvent(body); return {received:true}; });

  router.get('/api/android', () => phone?.status() ?? { state: 'off', available: false, control: false });
  router.get('/api/android/devices', async () => ({ devices: phone ? await phone.devices() : [] }));
  router.post('/api/android/start', async ({ body }) => {
    if (!phone) throw new ValidationError('Android scene is unavailable');
    void Promise.resolve(overlay?.start?.()).catch((error) => logger?.warn('overlay failed', { message: error.message }));
    return phone.start(body);
  });
  router.post('/api/android/update', async () => {
    if (!phone) throw new ValidationError('Android scene is unavailable');
    if (['starting', 'live', 'stopping'].includes(stream.status().state)) {
      throw new ValidationError('Stop streaming before updating scrcpy');
    }
    return phone.update();
  });
  router.post('/api/android/stop', () => phone?.stop() ?? { state: 'off' });
  router.patch('/api/android', ({ body }) => {
    if (!phone) throw new ValidationError('Android scene is unavailable');
    return phone.configure(body);
  });
  router.get('/api/desktop', () => desktop?.status() ?? { state: 'unavailable', hasFrame: false });
  router.get('/api/desktop/displays', async () => {
    if (!desktop?.listDisplays) throw new ValidationError('DRM/KMS display discovery is unavailable', { status: 503 });
    return desktop.listDisplays();
  });
  router.post('/api/desktop/start', async ({ body }) => {
    if (!desktop) throw new ValidationError('Server screen capture is unavailable');
    if (stream.busy?.()) throw new ValidationError('Stop the RTMP stream before changing DRM/KMS capture');
    if (recording?.busy?.()) throw new ValidationError('Stop the screen recording before changing DRM/KMS capture', { code: 'RECORDING_ACTIVE', status: 409 });
    assertKnownKeys(body, new Set(['displayId']), 'Screen capture');
    if (typeof body.displayId !== 'string') throw new ValidationError('Choose a DRM/KMS display before starting capture');
    const available = await desktop.listDisplays?.();
    if (!available || !available.displays.some((display) => display.id === body.displayId)) {
      throw new ValidationError('The selected DRM/KMS display is no longer available; refresh the display list', {
        code: 'KMS_DISPLAY_STALE', status: 409,
      });
    }
    const { fps } = qualityPreset(readStreamSettings(config).quality);
    void Promise.resolve(overlay?.start?.()).catch((error) => logger?.warn('overlay failed', { message: error.message }));
    return desktop.start({ displayId: body.displayId, fps });
  });
  router.post('/api/desktop/stop', async () => {
    if (recording?.busy?.()) throw new ValidationError('Stop the screen recording before stopping DRM/KMS capture', { code: 'RECORDING_ACTIVE', status: 409 });
    return desktop?.stop() ?? { state: 'off' };
  });

  router.get('/api/recording', () => recording?.status() ?? { state: 'unavailable' });
  router.post('/api/recording/start', async ({ body }) => {
    if (!recording) throw new ValidationError('Screen recording is unavailable', { code: 'RECORDING_UNAVAILABLE', status: 503 });
    assertKnownKeys(body, RECORDING_BODY_KEYS, 'Recording');
    for (const key of ['audio', 'micEnabled', 'noiseSuppression']) {
      if (key in body && typeof body[key] !== 'boolean') throw new ValidationError(`${key} must be true or false`);
    }
    if ('micDevice' in body && typeof body.micDevice !== 'string') throw new ValidationError('micDevice must be a string');
    const ranges = { desktopVolume: [0, 2], micVolume: [0, 4], micGate: [0, 100] };
    for (const [key, [min, max]] of Object.entries(ranges)) {
      if (!(key in body)) continue;
      if (!Number.isFinite(body[key]) || body[key] < min || body[key] > max) {
        throw new ValidationError(`${key} must be between ${min} and ${max}`);
      }
    }
    if (stream.busy?.()) throw new ValidationError('Stop the RTMP stream before recording the screen', { code: 'STREAM_ACTIVE', status: 409 });
    return { status: 201, body: await recording.start({
      audio: body.audio !== false,
      desktopVolume: body.desktopVolume,
      micEnabled: body.micEnabled === true,
      micDevice: body.micDevice ?? '',
      micVolume: body.micVolume,
      micGate: body.micGate,
      noiseSuppression: body.noiseSuppression,
    }) };
  });
  router.post('/api/recording/stop', async () => {
    if (!recording) throw new ValidationError('Screen recording is unavailable', { code: 'RECORDING_UNAVAILABLE', status: 503 });
    return recording.stop();
  });
  router.get('/api/recordings', async () => {
    if (!recording) throw new ValidationError('Screen recording is unavailable', { code: 'RECORDING_UNAVAILABLE', status: 503 });
    return { recordings: await recording.list() };
  });
  router.get('/api/recordings/:id/file', async ({ req, res, params }) => {
    if (!recording) throw new ValidationError('Screen recording is unavailable', { code: 'RECORDING_UNAVAILABLE', status: 503 });
    const { file } = recording.file(params.id);
    await sendRecordingFile(req, res, file);
  });
  router.delete('/api/recordings/:id', async ({ params }) => {
    if (!recording) throw new ValidationError('Screen recording is unavailable', { code: 'RECORDING_UNAVAILABLE', status: 503 });
    return recording.remove(params.id);
  });

  router.get('/api/overlay', () => overlay?.status() ?? { enabled: false, state: 'off', browserAvailable: false });
  router.post('/api/overlay', async ({ body }) => {
    if (!overlay) throw new ValidationError('Overlay renderer is unavailable');
    if (!body || typeof body !== 'object' || Array.isArray(body)) throw new ValidationError('Overlay must be an object');
    const { id, ...patch } = body;
    if (id !== undefined && (typeof id !== 'string' || !id)) throw new ValidationError('Invalid overlay id');
    return overlay.configure(patch, id);
  });
  router.post('/api/overlay/add', async ({ body }) => {
    if (!overlay) throw new ValidationError('Overlay renderer is unavailable');
    return overlay.add(body);
  });
  router.post('/api/overlay/reorder', ({ body }) => {
    assertKnownKeys(body, new Set(['id', 'direction']), 'Overlay order');
    if (!overlay || typeof body.id !== 'string') throw new ValidationError('Invalid overlay id');
    return overlay.reorder(body.id, body.direction);
  });
  router.delete('/api/overlay/:id', ({ params }) => {
    if (!overlay) throw new ValidationError('Overlay renderer is unavailable');
    return overlay.remove(params.id);
  });

  router.get('/api/stream', () => stream.status());
  router.get('/api/audio/status', () => stream.audioStatus());
  router.get('/api/audio/sources', async () => stream.audioSources());
  router.post('/api/audio/monitor/start', () => {
    if (recording?.busy?.()) throw new ValidationError('Stop the screen recording before starting audio monitoring', { code: 'RECORDING_ACTIVE', status: 409 });
    return stream.startAudioMonitor();
  });
  router.post('/api/audio/monitor/stop', () => {
    if (recording?.busy?.()) throw new ValidationError('Stop the screen recording before stopping audio monitoring', { code: 'RECORDING_ACTIVE', status: 409 });
    return stream.stopAudioMonitor();
  });
  router.post('/api/audio/microphone', async ({ body }) => {
    assertKnownKeys(body, new Set(['enabled', 'device']), 'Microphone');
    if (typeof body.enabled !== 'boolean' || (body.device !== undefined && typeof body.device !== 'string')) throw new ValidationError('Invalid microphone selection');
    return stream.setMicrophone(body.enabled, body.device ?? '');
  });
  router.post('/api/audio/volume', ({ body }) => {
    assertKnownKeys(body, new Set(['volume']), 'Desktop volume');
    if (!Number.isFinite(body.volume) || body.volume < 0 || body.volume > 2) throw new ValidationError('Desktop volume must be between 0 and 2');
    stream.configureAudio({ desktopVolume: body.volume });
    return stream.audioStatus();
  });

  router.post('/api/stream/start', async ({ body }) => {
    assertKnownKeys(body, START_BODY_KEYS, 'Stream start');
    if (recording?.busy?.()) throw new ValidationError('Stop the screen recording before starting the stream', { code: 'RECORDING_ACTIVE', status: 409 });
    if (body.source !== undefined && !['screen', 'android'].includes(body.source)) throw new ValidationError('Source must be screen or android');
    if ((body.source ?? 'screen') === 'screen' && !desktop?.status?.().hasFrame) {
      throw new ValidationError('Start DRM/KMS screen capture before starting a screen stream', { code: 'SCREEN_CAPTURE_REQUIRED' });
    }
    if ((body.source ?? 'screen') === 'android' && !phone?.status?.().hasFrame) {
      throw new ValidationError('Connect Android and wait for its DRM/KMS preview before starting an Android stream', { code: 'ANDROID_CAPTURE_REQUIRED' });
    }

    const patch = {};
    for (const key of ['rtmp', 'quality', 'micVolume', 'micGate', 'nearVoice', 'noiseSuppression']) {
      if (key in body) patch[key] = body[key];
    }
    if (Object.keys(patch).length > 0) writeStreamSettings(config, patch);

    const overrides = {};
    if ('rtmp' in patch) overrides.rtmpUrl = patch.rtmp;
    if ('quality' in patch) overrides.quality = patch.quality;

    const status = await stream.start({
      ...overrides,
      source: body.source ?? 'screen',
      audio: body?.audio !== false,
      desktopVolume: body?.desktopVolume ?? 1,
      micEnabled: body?.micEnabled === true,
      micDevice: body?.micDevice ?? '',
    });
    return { status: 201, body: status };
  });

  router.post('/api/stream/stop', async () => {
    tiktokGateway?.stop();
    const status = await stream.stop('requested');
    return status;
  });

  return router;
}
