import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { createOverlayManager, normalizeOverlay } from '../../src/overlay/renderer.js';

test('overlay validates URL, geometry, flags and unknown fields', () => {
  assert.equal(normalizeOverlay({ url: 'https://example.com/overlay', enabled: true }).width, 640);
  for (const patch of [{url:'file:///etc/passwd'},{url:'javascript:alert(1)'},{url:'https://name:pass@example.com'},{width:0},{height:3000},{opacity:101},{enabled:'yes'},{unknown:true},{enabled:true,url:''}]) assert.throws(()=>normalizeOverlay(patch));
});
test('native overlay stores configuration without spawning browsers or claiming captured frames', async () => {
  const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'tms-native-overlays-'));
  try {
    const overlay = createOverlayManager({ dataDir: directory,
      spawnFn() { assert.fail('Native overlays must not spawn an external browser'); } });
    const state = await overlay.configure({ enabled: true, url: 'https://example.com', x: 40 });
    assert.equal(state.backend, 'native-framesink');
    assert.equal(state.state, 'configured');
    assert.equal(state.fps, null);
    assert.equal(state.sequence, null);
    assert.equal(overlay.frame, undefined);
    assert.equal(createOverlayManager({ dataDir: directory }).status().x, 40);
    overlay.setFps(60);
    assert.equal(overlay.status().requestedFps, 60);
    for (let i = 0; i < 3; i++) await overlay.add({ name: 'Layer ' + i });
    assert.ok(overlay.status().overlays.every(layer => layer.requestedFps === 60));
    await assert.rejects(overlay.add(), /four/);
    const id = overlay.status().overlays[0].id;
    overlay.reorder(id, 'up');
    assert.equal(overlay.status().overlays[1].id, id);
    assert.equal(overlay.status().overlays[1].requestedFps, 60);
    overlay.stop();
    assert.equal(overlay.status().state, 'off');
    await overlay.start();
    assert.equal(overlay.status().overlays.find(layer => layer.id === id).state, 'configured');
  } finally { fs.rmSync(directory, { recursive: true, force: true }); }
});
test('runtime has no PNG transport or CPU compositor fallback', () => {
  const renderer = fs.readFileSync(new URL('../../src/overlay/renderer.js', import.meta.url), 'utf8');
  const browser = fs.readFileSync(new URL('../../web/js/web-overlay.js', import.meta.url), 'utf8');
  const routes = fs.readFileSync(new URL('../../src/server/routes.js', import.meta.url), 'utf8');
  assert.doesNotMatch(renderer, /captureScreenshot|remote-debugging|child_process/);
  assert.doesNotMatch(browser, /api\/overlay\/frame|createImageBitmap|drawImage/);
  assert.doesNotMatch(routes, /api\/overlay\/frame/);
  for (const file of ['stream/live-compositor.js', 'stream/live-compositor-worker.js', 'scenes/frame-converter.js', 'scenes/frame-worker.js', 'scenes/frame-colors.js'])
    assert.equal(fs.existsSync(new URL('../../src/' + file, import.meta.url)), false);
});
