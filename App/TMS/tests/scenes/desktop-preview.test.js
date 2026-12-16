import test from 'node:test';
import assert from 'node:assert/strict';
import { EventEmitter } from 'node:events';
import { PassThrough } from 'node:stream';
import { createApiRouter } from '../../src/server/routes.js';
import { createDesktopCapture } from '../../src/scenes/desktop-capture.js';

function mediaChild() {
  const child = new EventEmitter();
  child.stdout = new PassThrough();
  child.stderr = new PassThrough();
  child.stdio = [null, child.stdout, child.stderr, new PassThrough()];
  child.exitCode = null;
  child.signalCode = null;
  child.kill = (signal) => {
    if (signal === 'SIGKILL') child.signalCode = signal;
    else child.exitCode = 0;
    queueMicrotask(() => child.emit('close', child.exitCode, child.signalCode));
    return true;
  };
  return child;
}

test('desktop capture launches only the DRM/KMS media engine and reports captured frames', async (t) => {
  const child = mediaChild();
  let invocation;
  const capture = createDesktopCapture({
    mediaEngine: '/bundle/tools/tms-kms-media',
    runtimeDir: '/run/user/1000',
    uid: 1000,
    env: { ...process.env, LD_LIBRARY_PATH: '/untrusted/lib', LD_PRELOAD: '/untrusted/preload.so', LD_AUDIT: '/untrusted/audit.so', LD_ORIGIN_PATH: '/untrusted/origin' },
    spawnFn: (...args) => { invocation = args; return child; },
  });
  t.after(() => capture.stop());

  await capture.start({ displayId: '000000010000002a', fps: 60 });
  assert.equal(invocation[0], '/bundle/tools/tms-kms-media');
  assert.deepEqual(invocation[1], ['--preview', '000000010000002a', '60']);
  assert.equal(invocation[2].env.TMS_KMS_PREVIEW_SOCKET,
    '/run/user/1000/tms-kms-preview-1000.sock');
  assert.equal(invocation[2].env.TMS_KMS_OVERLAY_SOCKET,
    '/run/user/1000/tms-kms-overlay-1000.sock');
  assert.equal(invocation[2].env.LD_LIBRARY_PATH, '/usr/lib64:/usr/lib');
  assert.equal(Object.hasOwn(invocation[2].env, 'LD_PRELOAD'), false);
  assert.equal(Object.hasOwn(invocation[2].env, 'LD_AUDIT'), false);
  assert.equal(Object.hasOwn(invocation[2].env, 'LD_ORIGIN_PATH'), false);
  child.stdio[3].write('{"type":"media","state":"running","captured":1,"screenSampleFps":58,"compositedFps":30,"previewConnected":true}\n');
  assert.equal(capture.status().backend, 'drm-kms');
  assert.equal(capture.status().hasFrame, true);
  assert.equal(capture.status().captureFps, 58);
  assert.equal(capture.status().screenSampleFps, 58);
  assert.equal(capture.status().compositedFps, 30);
  assert.equal(capture.status().previewConnected, true);
});

test('KMS publisher waits for its first frame and resumes preview only after stop', async (t) => {
  const children = [];
  const capture = createDesktopCapture({
    mediaEngine: '/bundle/tools/tms-kms-media',
    spawnFn: (_file, args) => { const child = mediaChild(); child.args = args; children.push(child); return child; },
  });
  t.after(() => capture.stop());
  await capture.start({ displayId: '000000010000002a', fps: 30 });
  children[0].stdio[3].write('{"type":"media","state":"running","captured":1,"captureFps":30}\n');

  const destination = new PassThrough();
  const starting = capture.startPublisher({ fps: 30, destination });
  await new Promise(resolve => setImmediate(resolve));
  assert.equal(children.length, 2);
  assert.deepEqual(children[1].args, ['--run', '000000010000002a', '30']);
  children[1].stdio[3].write('{"type":"media","state":"running","captured":1,"captureFps":30,"encoded":1,"encodedFps":30}\n');
  const publisher = await starting;
  assert.equal(publisher.child, children[1]);
  await assert.rejects(capture.setTargetFps(60), /Stop streaming/);
  await publisher.stop({ resumePreview: true });
  assert.equal(destination.writableEnded, true);
  assert.equal(children.length, 3, 'preview resumes after the streaming capture exits');
  assert.deepEqual(children[2].args, ['--preview', '000000010000002a', '30']);
  await publisher.stop({ resumePreview: true });
  assert.equal(children.length, 3, 'a stopped publisher cannot launch a second preview');
});

test('changing the shared FPS waits for the replacement preview frame', async (t) => {
  const children = [];
  const capture = createDesktopCapture({
    mediaEngine: '/bundle/tools/tms-kms-media',
    spawnFn: (_file, args) => { const child = mediaChild(); child.args = args; children.push(child); return child; },
  });
  t.after(() => capture.stop());
  await capture.start({ displayId: '000000010000002a', fps: 30 });
  children[0].stdio[3].write('{"type":"media","state":"running","captured":1,"captureFps":30}\n');
  const changing = capture.setTargetFps(60);
  await new Promise(resolve => setImmediate(resolve));
  assert.equal(children.length, 2);
  children[1].stdio[3].write('{"type":"media","state":"running","captured":1,"captureFps":60}\n');
  const result = await changing;
  assert.equal(result.requestedFps, 60);
  assert.equal(result.state, 'ready');
  assert.equal(result.captureFps, 60);
});

test('screen start requires an active DRM/KMS display returned by the broker', async () => {
  let started = false;
  const display = { id: '000000010000002a', connector: 'DP-1', width: 1920, height: 1080, refreshMilliHz: 60000 };
  const desktop = {
    listDisplays: async () => ({ backend: 'drm-kms', displays: [display] }),
    start: async ({ displayId }) => { started = true; return { state: 'starting', displayId }; },
    status: () => ({ state: 'off', hasFrame: false }),
  };
  const router = createApiRouter({ stream: {}, desktop, config: {} });
  const handler = router.match('POST', '/api/desktop/start').handler;
  await assert.rejects(handler({ body: { displayId: '000000010000002b' } }), /no longer available/);
  assert.equal(started, false);
  assert.deepEqual(await handler({ body: { displayId: display.id } }), { state: 'starting', displayId: display.id });
  assert.equal(started, true);
  assert.equal(router.match('GET', '/api/desktop/video'), null, 'there is no raw-RGBA/Portal video route');
});

test('concurrent screen starts launch only the newest request', async t => {
  const children = [];
  const capture = createDesktopCapture({ spawnFn: (_file, args) => {
    const child = mediaChild(); child.args = args; children.push(child); return child;
  } });
  t.after(() => capture.stop());
  await Promise.all([
    capture.start({ displayId: '000000010000002a', fps: 30 }),
    capture.start({ displayId: '000000010000002b', fps: 60 }),
  ]);
  assert.equal(children.length, 1);
  assert.deepEqual(children[0].args, ['--preview', '000000010000002b', '60']);
});

test('a failed status with previously captured frames cannot mark publisher startup ready', async t => {
  const children = [];
  const capture = createDesktopCapture({ spawnFn: () => {
    const child = mediaChild(); children.push(child); return child;
  } });
  t.after(() => capture.stop());
  await capture.start({ displayId: '000000010000002a' });
  const starting = capture.startPublisher({ fps: 30, destination: new PassThrough() });
  const rejected = assert.rejects(starting, /media engine failed/);
  await new Promise(resolve => setImmediate(resolve));
  children[1].stdio[3].write('{"type":"media","state":"failed","captured":1}\n');
  await rejected;
  assert.equal(capture.status().state, 'error');
});
