import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { loadConfig, readStreamSettings } from '../../src/core/config.js';
import { createApiRouter } from '../../src/server/routes.js';

test('global FPS setting updates active visual sources and cannot change during RTMP', async () => {
  const dataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'tms-quality-route-'));
  try {
    const config = loadConfig({ env: { TMS_DATA_DIR: dataDir } });
    let live = false;
    const sourceCalls = [];
    const router = createApiRouter({
      config,
      stream: { busy: () => live, configureAudio() {} },
      desktop: { setTargetFps: fps => sourceCalls.push(['screen', fps]) },
      phone: { setFps: async fps => sourceCalls.push(['android', fps]) },
      overlay: { setFps: fps => sourceCalls.push(['overlay', fps]) },
    });
    const handler = router.match('PATCH', '/api/config').handler;

    const changed = await handler({ body: { quality: '1080p60' } });
    assert.equal(changed.stream.quality, '1080p60');
    assert.equal(readStreamSettings(config).quality, '1080p60');
    assert.deepEqual(sourceCalls, [['screen', 60], ['overlay', 60], ['android', 60]]);

    live = true;
    await assert.rejects(handler({ body: { quality: '1080p30' } }), /Stop the RTMP stream/);
    assert.equal(readStreamSettings(config).quality, '1080p60');
  } finally {
    fs.rmSync(dataDir, { recursive: true, force: true });
  }
});
