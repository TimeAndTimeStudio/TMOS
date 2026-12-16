import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

function playerFixture({ holdSeek = false, duration = 120 } = {}) {
  class Element {
    children = []; style = {}; events = {};
    appendChild(el) { this.children.push(el); }
    addEventListener(type, fn) { this.events[type] = fn; }
    setPointerCapture() {} releasePointerCapture() {}
    getBoundingClientRect() { return { left: 0, width: 100 }; }
    fire(type, x = 0) { return this.events[type]?.({ clientX: x, pointerId: 1, preventDefault() {} }); }
  }
  let now = 0, next = 0;
  const frames = new Map(), timers = new Map(), requests = [], releases = [];
  const context = vm.createContext({
    audioWindowId: 'test-window', document: { createElement: () => new Element() },
    crypto: { randomUUID: () => 'test-track' }, console, URLSearchParams,
    performance: { now: () => now },
    requestAnimationFrame(fn) { frames.set(++next, fn); return next; },
    cancelAnimationFrame(id) { frames.delete(id); },
    setTimeout(fn, delay) { timers.set(++next, { fn, at: now + delay }); return next; },
    clearTimeout(id) { timers.delete(id); },
    fetch: async (url, options) => {
      if (options) {
        requests.push({ url, body: JSON.parse(options.body) });
        if (holdSeek && requests.length > 1 && url.endsWith('/play'))
          await new Promise(resolve => releases.push(resolve));
      }
      return { ok: true, json: async () => ({}),
        headers: { get: () => String(duration) }, body: { cancel: async () => {} } };
    },
  });
  const source = fs.readFileSync(new URL('../../web/js/media.js', import.meta.url), 'utf8');
  vm.runInContext(source.replace(/^import .*;$/gm, '').replace(/^export /gm, '') + '\nglobalThis.makePlayer = createAudioPlayer;', context);
  const player = context.makePlayer('/music/test.mp3');
  const controls = player.children[1], track = controls.children[0].children[0];
  const button = controls.children[1].children[0], label = controls.children[1].children[1];
  return { track, button, label, requests, frames, timers,
    releaseSeek() { releases.shift()?.(); },
    tick(ms) {
      now += ms;
      for (const [id, timer] of [...timers]) if (timer.at <= now) { timers.delete(id); timer.fn(); }
      const callbacks = [...frames.values()]; frames.clear(); callbacks.forEach(fn => fn());
    } };
}
const flush = async () => { for (let i = 0; i < 20; i++) await Promise.resolve(); };

test('audio drag updates the time immediately and restarts ticking without toggling play', async () => {
  const p = playerFixture(); await flush();
  await p.button.fire('click'); p.tick(1000);
  assert.equal(p.label.textContent, '0:01 / 2:00');
  p.track.fire('pointerdown', 25);
  assert.equal(p.label.textContent, '0:30 / 2:00');
  assert.equal(p.frames.size, 0);
  await flush();
  assert.equal(p.requests[1].body.start, 30, 'seek begins before pointer release');
  p.tick(3000); p.track.fire('pointermove', 50);
  assert.equal(p.label.textContent, '1:00 / 2:00');
  await flush();
  assert.equal(p.requests.at(-1).body.start, 60, 'moving while held seeks the audio');
  p.track.fire('pointerup', 50); await flush();
  assert.equal(p.requests.at(-1).body.start, 60);
  assert.equal(p.requests.at(-1).body.id, 'test-track');
  p.tick(1000);
  assert.equal(p.label.textContent, '1:01 / 2:00');
  p.tick(1000);
  assert.equal(p.label.textContent, '1:02 / 2:00');
});

test('seeking while paused changes the display but does not start audio', async () => {
  const p = playerFixture(); await flush();
  p.track.fire('pointerdown', 75); p.track.fire('pointerup', 75);
  assert.equal(p.label.textContent, '1:30 / 2:00');
  assert.equal(p.requests.length, 0);
  assert.equal(p.frames.size, 0);
  await p.button.fire('click');
  assert.equal(p.requests[0].body.start, 90);
  p.tick(1000);
  assert.equal(p.label.textContent, '1:31 / 2:00');
});

test('end detection includes the seek offset and replay starts at zero', async () => {
  const p = playerFixture(); await flush();
  await p.button.fire('click');
  p.track.fire('pointerdown', 99); p.track.fire('pointerup', 99);
  p.tick(2000);
  assert.equal(p.label.textContent, '0:00 / 2:00');
  assert.equal(p.frames.size, 0);
  await p.button.fire('click');
  assert.equal(p.requests.at(-1).body.start, 0);
});

test('rapid moves coalesce to the latest target and release commits it immediately', async () => {
  const p = playerFixture(); await flush(); await p.button.fire('click');
  p.track.fire('pointerdown', 10); await flush();
  for (let x = 11; x <= 40; x++) p.track.fire('pointermove', x);
  await flush();
  assert.equal(p.requests.length, 2);
  assert.equal(p.timers.size, 1);
  p.tick(100); await flush();
  assert.equal(p.requests.length, 3);
  assert.equal(p.requests.at(-1).body.start, 48);
  p.track.fire('pointermove', 50); p.track.fire('pointerup', 60); await flush();
  assert.equal(p.requests.at(-1).body.start, 72);
  assert.equal(p.timers.size, 0);
});

test('slow seek responses keep just the newest target; pause cannot be undone by a queued seek', async () => {
  const p = playerFixture({ holdSeek: true }); await flush(); await p.button.fire('click');
  p.track.fire('pointerdown', 10); await flush();
  p.tick(1000);
  p.track.fire('pointermove', 40); p.track.fire('pointerup', 60); await flush();
  assert.equal(p.requests.length, 2, 'only one seek request in flight');
  p.releaseSeek(); await flush();
  assert.equal(p.requests.length, 3);
  assert.equal(p.requests.at(-1).body.start, 72);
  p.track.fire('pointerdown', 80); p.track.fire('pointermove', 90);
  await p.button.fire('click');
  p.track.fire('pointerup', 90);
  p.releaseSeek(); await flush(); p.tick(1000); await flush();
  assert.equal(p.requests.at(-1).url, '/api/fs/audio/stop');
  assert.equal(p.requests.filter(r => r.url.endsWith('/play')).length, 3);
  assert.equal(p.timers.size, 0);
});

test('audio duration rounds fractional seconds without rounding playback position', async () => {
  for (const [duration, expected] of [[179.6, '3:00'], [179.5, '3:00'], [179.4, '2:59']]) {
    const p = playerFixture({ duration }); await flush();
    assert.equal(p.label.textContent, `0:00 / ${expected}`);
    await p.button.fire('click'); p.tick(1600);
    assert.equal(p.label.textContent, `0:01 / ${expected}`);
  }
});
