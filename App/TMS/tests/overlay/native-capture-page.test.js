import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

test('native overlay capture carries crop geometry and ignores foreign configuration messages', () => {
  const source = fs.readFileSync('App/TMS/web/js/overlay-capture.js', 'utf8');
  const frame = { src: '' };
  let messageHandler;
  const document = { title: '', getElementById: () => frame, body: { replaceChildren() {} } };
  const location = { origin: 'http://127.0.0.1:8654', search:
    '?url=https%3A%2F%2Fexample.com%2Foverlay&layer=2&x=-100&y=20&width=400&height=200&cl=0.25&cr=0.1&fps=60' };
  vm.runInNewContext(source, { document, location, URL, URLSearchParams,
    window: { addEventListener: (_name, handler) => { messageHandler = handler; } } });
  assert.equal(frame.src, 'https://example.com/overlay');
  assert.equal(document.title, 'TMS_OVERLAY:2,-100,20,400,200,100,60,640,360,2500,0,1000,0');
  const before = document.title;
  messageHandler({ origin: 'https://foreign.example', data: { type: 'tms-overlay-config', cropLeft: 0 } });
  assert.equal(document.title, before);
  messageHandler({ origin: location.origin, data: { type: 'tms-overlay-config',
    cropLeft: 0.1, cropTop: 0.2, cropRight: 0, cropBottom: 0.1 } });
  assert.match(document.title, /,1000,2000,0,1000$/);
});
