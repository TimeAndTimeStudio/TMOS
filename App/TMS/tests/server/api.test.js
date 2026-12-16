// Owner: Time And Time Studio
// Date: 2026-10-16 11:00 +0700

import test, { after, before } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import { loadConfig, readStreamSettings } from '../../src/core/config.js';
import { createLogger } from '../../src/core/logger.js';
import { createApiRouter } from '../../src/server/routes.js';
import { createTmsServer } from '../../src/server/server.js';
import { createStreamManager } from '../../src/stream/session.js';
import { fakeSpawn } from '../helpers/fake-ffmpeg.js';
import { createOverlayManager } from '../../src/overlay/renderer.js';
import { EventEmitter } from 'node:events';

let server;
let port;
let dataDir;
let config;
let spawnControl;
let overlay;
const kmsDisplay = { id: '000000010000002a', connector: 'DP-1', width: 1920, height: 1080, refreshMilliHz: 60000 };

function request(pathname, { method = 'GET', body } = {}) {
  return new Promise((resolve, reject) => {
    const payload = body === undefined ? null : JSON.stringify(body);
    const req = http.request(
      {
        host: '127.0.0.1',
        port,
        path: pathname,
        method,
        headers: payload === null ? {} : { 'Content-Type': 'application/json' },
      },
      (res) => {
        const chunks = [];
        res.on('data', (chunk) => chunks.push(chunk));
        res.on('end', () => {
          const text = Buffer.concat(chunks).toString('utf8');
          let json = null;
          try {
            json = JSON.parse(text);
          } catch {
            json = null;
          }
          resolve({ status: res.statusCode, headers: res.headers, text, json });
        });
      },
    );
    req.on('error', reject);
    if (payload !== null) req.write(payload);
    req.end();
  });
}

before(async () => {
  dataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'tms-api-'));
  config = loadConfig({ env: { TMS_DATA_DIR: dataDir, TMS_PORT: '0', TMS_LOG_LEVEL: 'silent' } });
  const logger = createLogger({ level: 'silent' });

  spawnControl = fakeSpawn();
  const stream = createStreamManager({
    ffmpegPath: 'ffmpeg',
    encoder: 'h264_vaapi',
    readSettings: () => readStreamSettings(config),
    logger,
    spawnFn: spawnControl.spawnFn,
    videoSources: {
      desktop: {
        startPublisher: async () => ({ child: new EventEmitter(), stop: async () => {} }),
      },
      phone: {
        startPublisher: async () => ({ child: new EventEmitter(), stop: async () => {} }),
      },
    },
  });
  const phone = {
    status: () => ({ state: 'off' }),
    devices: async () => [],
    start: async () => ({ state: 'connecting' }),
    stop: () => ({ state: 'off' }),
    update: async () => ({ version: '5.0.1', updated: false }),
    configure: () => ({ state: 'off' }),
  };

  overlay = createOverlayManager({dataDir,browserPath:null});
  const router = createApiRouter({
    phone,
    overlay,
    desktop: {
      status: () => ({ state: 'ready', hasFrame: true }),
      listDisplays: async () => ({ backend: 'drm-kms', displays: [kmsDisplay] }),
      start: async ({ displayId }) => ({ state: 'starting', displayId }),
      stop: async () => ({ state: 'off' }),
    },
    config,
    logger,
    stream,
    ffmpeg: { path: 'ffmpeg', version: 'ffmpeg version 8.1.3', encoder: 'h264_vaapi' },
  });
  server = createTmsServer({ config, logger, router });

  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', resolve);
  });
  port = server.address().port;
});

after(async () => {
  overlay.stop();
  await new Promise((resolve) => server.close(resolve));
  fs.rmSync(dataDir, { recursive: true, force: true });
});

test('desktop capture selects a broker-listed display and exposes KMS status, with no raw video endpoint', async () => {
  const displays = await request('/api/desktop/displays');
  assert.equal(displays.status, 200);
  assert.deepEqual(displays.json.displays, [kmsDisplay]);
  const started = await request('/api/desktop/start', { method: 'POST', body: { displayId: kmsDisplay.id } });
  assert.equal(started.status, 200);
  assert.equal(started.json.displayId, kmsDisplay.id);
  assert.equal((await request('/api/desktop/video')).status, 404);
});

test('GET /api/health reports the platform, ffmpeg and stream state', async () => {
  const res = await request('/api/health');
  assert.equal(res.status, 200);
  assert.equal(res.json.ok, true);
  assert.equal(res.json.name, 'TMS');
  assert.equal(res.json.platform.os, 'linux');
  assert.equal(res.json.platform.session, 'wayland');
  assert.equal(res.json.ffmpeg.encoder, 'h264_vaapi');
  assert.match(res.json.ffmpeg.version, /^ffmpeg version/);
  assert.equal(res.json.stream.state, 'idle');
  assert.ok(Number.isInteger(res.json.uptimeMs));
});

test('desktop capture rejects a stale display ID from the UI', async () => {
  const response = await request('/api/desktop/start', { method: 'POST', body: { displayId: '000000010000002b' } });
  assert.equal(response.status, 409);
  assert.match(response.json.error.message, /no longer available/);
});

test('GET /api/config returns presets and the saved settings', async () => {
  const res = await request('/api/config');
  assert.equal(res.status, 200);
  assert.equal(res.json.host, '127.0.0.1');
  assert.deepEqual(Object.keys(res.json.qualityPresets), ['1080p30', '1080p60']);
  assert.equal(res.json.stream.rtmpUrl, null);
  assert.equal(res.json.stream.quality, '1080p30');
  assert.equal(res.json.stream.micVolume, 1.5);
  assert.equal(res.json.stream.micGate, 0);
  assert.equal(res.json.stream.noiseSuppression, true);
});

test('PATCH /api/config saves only known RTMP settings', async () => {
  const ok = await request('/api/config', {
    method: 'PATCH',
    body: {
      rtmp: 'rtmp://example.com/live/KEY',
      quality: '1080p30',
      micVolume: 0.5,
      micGate: 40,
      noiseSuppression: false,
    },
  });
  assert.equal(ok.status, 200);
  assert.equal(ok.json.stream.rtmpUrl, 'rtmp://example.com/live/KEY');
  assert.equal(ok.json.stream.quality, '1080p30');
  assert.equal(ok.json.stream.micVolume, 0.5);
  assert.equal(ok.json.stream.micGate, 40);
  assert.equal(ok.json.stream.noiseSuppression, false);

  const reread = await request('/api/config');
  assert.equal(reread.json.stream.rtmpUrl, 'rtmp://example.com/live/KEY');

  const unknown = await request('/api/config', { method: 'PATCH', body: { output: 'srt://x' } });
  assert.equal(unknown.status, 400);
  assert.equal(unknown.json.error.code, 'FIELD_UNKNOWN');

  const wrongScheme = await request('/api/config', { method: 'PATCH', body: { rtmp: 'rtsp://host/app' } });
  assert.equal(wrongScheme.status, 400);
  assert.equal(wrongScheme.json.error.code, 'RTMP_ONLY');

  const stillSaved = await request('/api/config');
  assert.equal(stillSaved.json.stream.rtmpUrl, 'rtmp://example.com/live/KEY');

  const sixty = await request('/api/config', { method: 'PATCH', body: { quality: '1080p60' } });
  assert.equal(sixty.status, 200);
  assert.equal(sixty.json.stream.quality, '1080p60');
  assert.equal((await request('/api/config')).json.stream.quality, '1080p60');
});

test('stream start/stop walks through the lifecycle and refuses nonsense', async () => {
  const started = await request('/api/stream/start', {
    method: 'POST',
    body: { rtmp: 'rtmp://example.com/live/KEY', quality: '1080p30', audio: true },
  });
  assert.equal(started.status, 201);
  assert.equal(started.json.state, 'starting');
  assert.equal(started.json.quality, '1080p30');
  assert.ok(started.json.id);
  assert.equal(spawnControl.spawned.length, 1);
  assert.equal(spawnControl.spawned[0].args.at(-1), 'rtmp://example.com/live/KEY');

  const status = await request('/api/stream');
  assert.equal(status.json.state, 'starting');
  assert.equal(status.json.target, 'rtmp://example.com/live/****');

  const again = await request('/api/stream/start', { method: 'POST', body: {} });
  assert.equal(again.status, 409);
  assert.equal(again.json.error.code, 'STREAM_ALREADY_RUNNING');

  const stopped = await request('/api/stream/stop', { method: 'POST' });
  assert.equal(stopped.status, 200);
  assert.equal(stopped.json.state, 'idle');
  assert.equal(spawnControl.spawned[0].child.killedWith, 'SIGTERM');

  const stoppedTwice = await request('/api/stream/stop', { method: 'POST' });
  assert.equal(stoppedTwice.status, 409);
  assert.equal(stoppedTwice.json.error.code, 'STREAM_NOT_RUNNING');
});

test('start refuses a bad URL or quality before spawning anything', async () => {
  const before = spawnControl.spawned.length;

  const badScheme = await request('/api/stream/start', {
    method: 'POST',
    body: { rtmp: 'http://example.com/live/KEY' },
  });
  assert.equal(badScheme.status, 400);
  assert.equal(badScheme.json.error.code, 'RTMP_ONLY');

  const badQuality = await request('/api/stream/start', {
    method: 'POST',
    body: { rtmp: 'rtmp://example.com/live/KEY', quality: '4k120' },
  });
  assert.equal(badQuality.status, 400);
  assert.equal(badQuality.json.error.code, 'QUALITY_UNKNOWN');

  const unknownField = await request('/api/stream/start', {
    method: 'POST',
    body: { protocol: 'rtmp' },
  });
  assert.equal(unknownField.status, 400);
  assert.equal(unknownField.json.error.code, 'FIELD_UNKNOWN');

  assert.equal(spawnControl.spawned.length, before, 'nothing was spawned');

  // a rejected start must not have overwritten the saved settings
  const saved = await request('/api/config');
  assert.equal(saved.json.stream.rtmpUrl, 'rtmp://example.com/live/KEY');
  assert.equal(saved.json.stream.quality, '1080p30');
});

test('Android stream requires a live native capture before FFmpeg is started', async () => {
  const before = spawnControl.spawned.length;
  const response = await request('/api/stream/start', {
    method: 'POST', body: { source: 'android', rtmp: 'rtmp://example.com/live/KEY' },
  });
  assert.equal(response.status, 400);
  assert.equal(response.json.error.code, 'ANDROID_CAPTURE_REQUIRED');
  assert.equal(spawnControl.spawned.length, before);
});

test('route coverage: 404 for unknown paths, 405 with Allow elsewhere', async () => {
  const missing = await request('/api/nope');
  assert.equal(missing.status, 404);
  assert.equal(missing.json.error.code, 'NOT_FOUND');

  const wrongMethod = await request('/api/health', { method: 'POST', body: {} });
  assert.equal(wrongMethod.status, 405);
  assert.equal(wrongMethod.headers.allow, 'GET');

  const updater = await request('/api/android/update', { method: 'POST', body: {} });
  assert.equal(updater.status, 200);
  assert.deepEqual(updater.json, { version: '5.0.1', updated: false });

  const badJson = await new Promise((resolve, reject) => {
    const req = http.request(
      { host: '127.0.0.1', port, path: '/api/config', method: 'PATCH', headers: { 'Content-Type': 'application/json' } },
      (res) => {
        const chunks = [];
        res.on('data', (chunk) => chunks.push(chunk));
        res.on('end', () => resolve({ status: res.statusCode, text: Buffer.concat(chunks).toString() }));
      },
    );
    req.on('error', reject);
    req.write('{oops');
    req.end();
  });
  assert.equal(badJson.status, 400);
  assert.match(badJson.text, /not valid JSON/);
});

test('the UI is served with fresh asset stamps and the security headers', async () => {
  const page = await request('/');
  assert.equal(page.status, 200);
  assert.match(page.headers['content-type'], /text\/html/);
  assert.match(page.headers['content-security-policy'], /default-src 'self'/);
  assert.match(page.headers['content-security-policy'], /connect-src 'self'/);
  assert.doesNotMatch(page.headers['content-security-policy'], /wss?:\/\//);
  assert.match(page.headers['cache-control'], /no-cache/);
  assert.match(page.text, /TMS — Time Mini Stream/);
  assert.match(page.text, /\/js\/app\.js\?v=\d+/);

  const script = await request('/js/app.js');
  assert.equal(script.status, 200);
  assert.match(script.headers['content-security-policy'], /script-src 'self';/);
  assert.ok(!script.headers['content-security-policy'].includes("'unsafe-eval'"));
  const voice = await request('/js/voice-denoiser.js');
  assert.equal(voice.status, 200);
  assert.ok(!voice.text.includes('import '));
  const removed = await request('/js/vendor/rnnoise/rnnoise-sync.js');
  assert.equal(removed.status, 404);
  assert.ok(!script.headers['content-security-policy'].includes('wasm-unsafe-eval'));
  assert.ok(!page.text.includes('<footer'));
  assert.match(script.headers['content-type'], /javascript/);

  const favicon = await request('/favicon.svg');
  assert.equal(favicon.status, 200);
  assert.match(favicon.headers['content-type'], /svg/);

  // Traversal must die inside resolveWithin, even when the path is
  // percent-encoded on the wire.
  const escape = await request('/..%2f..%2fetc/passwd');
  assert.equal(escape.status, 400);
  assert.equal(escape.json.error.code, 'PATH_ESCAPE');

  const nullByte = await request('/%00');
  assert.equal(nullByte.status, 400);
});

test('only the internal overlay capture page may frame remote web content', async () => {
  const overlayPage = await request('/overlay-capture.html');
  assert.equal(overlayPage.status, 200);
  assert.match(overlayPage.headers['content-security-policy'], /frame-src http: https:/);
  const appPage = await request('/');
  assert.equal(appPage.status, 200);
  assert.match(appPage.headers['content-security-policy'], /frame-src 'self'/);
  assert.doesNotMatch(appPage.headers['content-security-policy'], /frame-src http: https:/);
});


test('overlay API validates settings and no longer serves PNG frames', async () => {
  const initial=await request('/api/overlay');assert.equal(initial.status,200);assert.equal(initial.json.state,'off');
  const invalid=await request('/api/overlay',{method:'POST',body:{enabled:true,url:'file:///etc/passwd'}});assert.equal(invalid.status,400);
  const set=await request('/api/overlay',{method:'POST',body:{enabled:false,url:'https://example.com/widget',x:12,opacity:75}});assert.equal(set.status,200);assert.equal(set.json.x,12);
  const image=await request('/api/overlay/frame');assert.equal(image.status,405);
});
