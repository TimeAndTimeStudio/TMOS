import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

test('preview aperture matches native grid bounds and closes on clipped/hidden preview', () => {
  const source = fs.readFileSync('App/TMS/web/js/app.js', 'utf8');
  const start = source.indexOf("let nativePreviewBounds = '';");
  const end = source.indexOf('async function refreshDisplays()', start);
  assert.ok(start > 0 && end > start);
  const properties = new Map(), classes = new Map();
  let rect = { left: 10.2, top: 20.3, width: 640.4, height: 360.2, right: 650.6, bottom: 380.5 };
  const document = { title: '', body: {
    classList: { toggle: (name, enabled) => classes.set(name, enabled) },
    style: { setProperty: (name, value) => properties.set(name, value) },
  } };
  const state = { capture: { active: true } };
  const context = vm.createContext({ document, state, androidScene: null,
    innerWidth: 1000, innerHeight: 700,
    el: { sceneSelect: { value: 'screen' }, previewFrame: {
      classList: { contains: () => true }, getBoundingClientRect: () => rect,
    } },
  });
  vm.runInContext(source.slice(start, end), context);
  const update = () => vm.runInContext('updateNativePreviewBounds()', context);
  update();
  assert.equal(document.title, 'TMS_PREVIEW:10,20,640,360');
  assert.equal(classes.get('native-preview-active'), true);
  assert.equal(properties.get('--preview-right'), '650px');
  assert.equal(properties.get('--preview-bottom'), '380px');
  rect = { ...rect, top: -1 };
  update();
  assert.equal(document.title, 'TMS_PREVIEW:0,0,0,0');
  assert.equal(classes.get('native-preview-active'), false);
  state.capture.active = false;
  update();
  assert.equal(classes.get('native-preview-active'), false);
});
