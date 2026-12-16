import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

test('lazy native overlay creation follows current capture state and cannot reopen a closed page', async () => {
  const source = fs.readFileSync('App/TMS/web/js/app.js', 'utf8');
  const start = source.indexOf('let webOverlay = null;');
  const end = source.indexOf('function setState(', start);
  assert.ok(start > 0 && end > start);
  const code = source.slice(start, end).replace("import('./web-overlay.js')", 'loadOverlayModule()');
  for (const scenario of ['start', 'cancel', 'pagehide']) {
    let resolve, constructed = 0, started = 0;
    const state = { capture: { active: false, starting: true } };
    const module = new Promise(done => { resolve = done; });
    const context = vm.createContext({ state, androidScene: { captureActive: false },
      preset: () => ({ width: 1920, height: 1080 }), notice() {},
      loadOverlayModule: () => module });
    vm.runInContext(code, context);
    const result = vm.runInContext('ensureWebOverlay()', context);
    if (scenario === 'cancel') state.capture.starting = false;
    if (scenario === 'pagehide') vm.runInContext('overlayPageClosing = true', context);
    resolve({ WebOverlay: class {
      constructor() { constructed++; }
      startNativeCapture() { started++; }
    } });
    if (scenario === 'pagehide') {
      await assert.rejects(result, /closing/);
      assert.equal(constructed, 0);
    } else {
      await result;
      assert.equal(constructed, 1);
      assert.equal(started, scenario === 'start' ? 1 : 0);
    }
  }
});
