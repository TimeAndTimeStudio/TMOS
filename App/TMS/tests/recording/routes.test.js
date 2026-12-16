import test from 'node:test';
import assert from 'node:assert/strict';
import { createApiRouter } from '../../src/server/routes.js';

function routerWith({ recording, streamBusy = false } = {}) {
  const calls = [];
  const fakeRecording = recording ?? {
    status: () => ({ state: 'idle' }),
    busy: () => false,
    async start(options) { calls.push(options); return { state: 'recording', ...options }; },
    async stop() { return { state: 'ready', file: 'TMS-test.mp4' }; },
    async list() { return []; },
    file: (id) => ({ file: `/tmp/${id}.mp4` }),
    async remove(id) { return { deleted: true, id }; },
  };
  const router = createApiRouter({
    config: {},
    logger: { debug() {}, error() {}, warn() {}, info() {} },
    stream: { status: () => ({ state: streamBusy ? 'live' : 'idle' }), busy: () => streamBusy },
    desktop: {
      status: () => ({ state: 'ready', displayId: 'a'.repeat(16), hasFrame: true }),
      async start() { return { state: 'ready' }; },
      async stop() { return { state: 'off' }; },
    },
    recording: fakeRecording,
  });
  return { router, calls, recording: fakeRecording };
}

test('recording start maps only known options and refuses while streaming', async () => {
  const { router, calls } = routerWith();
  const start = router.match('POST', '/api/recording/start').handler;
  const result = await start({
    body: {
      audio: false,
      desktopVolume: 0.5,
      micEnabled: true,
      micDevice: 'mic-1',
      micVolume: 2,
      micGate: 10,
      noiseSuppression: false,
    },
  });
  assert.equal(result.status, 201);
  assert.deepEqual(calls[0], {
    audio: false,
    desktopVolume: 0.5,
    micEnabled: true,
    micDevice: 'mic-1',
    micVolume: 2,
    micGate: 10,
    noiseSuppression: false,
  });

  await assert.rejects(start({ body: { unknown: true } }), /Unknown field/);
  await assert.rejects(start({ body: { audio: 'yes' } }), /audio must be true or false/);
  await assert.rejects(start({ body: { desktopVolume: 3 } }), /desktopVolume/);

  const busy = routerWith({ streamBusy: true });
  await assert.rejects(
    busy.router.match('POST', '/api/recording/start').handler({ body: {} }),
    /Stop the RTMP stream/,
  );
});

test('recording stop, list, file and delete routes are wired', async () => {
  const { router } = routerWith();
  assert.equal((await router.match('POST', '/api/recording/stop').handler({ body: {} })).state, 'ready');
  assert.deepEqual(await router.match('GET', '/api/recordings').handler({ body: {} }), { recordings: [] });
  assert.deepEqual(
    await router.match('DELETE', '/api/recordings/TMS-1').handler({ params: { id: 'TMS-1' } }),
    { deleted: true, id: 'TMS-1' },
  );
  const file = router.match('GET', '/api/recordings/TMS-1/file');
  assert.ok(file);
  assert.equal(file.params.id, 'TMS-1');
});

test('capture and stream routes are blocked while recording is active', async () => {
  const calls = [];
  const recording = {
    status: () => ({ state: 'recording' }),
    busy: () => true,
    async start() { calls.push('start'); return {}; },
    async stop() { return {}; },
    async list() { return []; },
    file: () => ({ file: '/tmp/x.mp4' }),
    async remove() { return {}; },
  };
  const { router } = routerWith({ recording });
  await assert.rejects(
    router.match('POST', '/api/desktop/start').handler({ body: { displayId: 'a'.repeat(16) } }),
    /Stop the screen recording/,
  );
  await assert.rejects(
    router.match('POST', '/api/desktop/stop').handler({ body: {} }),
    /Stop the screen recording/,
  );
});
