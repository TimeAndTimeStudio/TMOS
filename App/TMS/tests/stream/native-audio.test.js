import test from 'node:test';
import assert from 'node:assert/strict';
import { EventEmitter } from 'node:events';
import { PassThrough } from 'node:stream';
import { createNativeAudioCapture } from '../../src/audio/native-capture.js';
import { audioLevelPercent } from '../../web/js/audio-meter.js';

function fixture(t) {
  t.mock.timers.enable({ apis: ['setInterval'] });
  const children = new Map();
  const audio = createNativeAudioCapture({
    execFn: async (_command, args) => ({ stdout: args.includes('json') ? JSON.stringify([
      { name: 'speaker.monitor', properties: { 'device.class': 'monitor' } },
      { name: 'microphone', monitor_of_sink: 4294967295, properties: { 'device.class': 'sound' } },
    ]) : args[0] === 'get-default-sink' ? 'speaker\n' : 'microphone\n' }),
    spawnFn: (_command, args) => {
      const child = new EventEmitter();
      child.stdout = new PassThrough(); child.stderr = new PassThrough();
      child.kill = () => { child.emit('exit', null, 'SIGTERM'); return true; };
      children.set(args.find(arg => arg.startsWith('--device=')).slice(9), child);
      return child;
    },
  });
  const feed = (source, amplitude) => {
    const bytes = Buffer.alloc(1920);
    for (let i = 0; i < 960; i++) bytes.writeInt16LE(Math.round(amplitude * 32767), i * 2);
    children.get(source).stdout.write(bytes);
  };
  t.after(() => audio.stop());
  return { audio, feed };
}

test('PipeWire source metadata separates output monitors from microphone inputs', async t => {
  const { audio } = fixture(t);
  const sources = await audio.listSources();
  assert.equal(sources[0].monitor, true);
  assert.equal(sources[1].monitor, false);
});

test('preview meters show output and microphone gain without an encoder pipe', async t => {
  const { audio, feed } = fixture(t);
  await audio.start({ mic: { enabled: true, micVolume: 1, noiseSuppression: false } });
  feed('microphone', 0.02); feed('speaker.monitor', 0.1);
  t.mock.timers.tick(20);
  const before = audio.status();
  assert.ok(before.desktopLevel > 0.09);
  assert.ok(before.micLevel > 0.019);
  audio.configure({ micVolume: 4 });
  for (let i = 0; i < 8; i++) { feed('microphone', 0.02); t.mock.timers.tick(20); }
  const after = audio.status();
  assert.ok(after.micLevel > before.micLevel * 3.8);
  assert.ok(Math.abs(after.micInputLevel - 0.02) < 0.001);
  assert.ok(audioLevelPercent(after.micLevel) > audioLevelPercent(before.micLevel) + 19);
});

test('encoder backpressure does not freeze audio meters', async t => {
  const { audio, feed } = fixture(t);
  let writes = 0;
  const audioPipe = { writable: true, destroyed: false, writableLength: 300000, write() { writes++; } };
  await audio.start({ audioPipe });
  feed('speaker.monitor', 0.1); t.mock.timers.tick(20);
  assert.ok(audio.status().desktopLevel > 0.09);
  assert.equal(writes, 0);
  audioPipe.writableLength = 0;
  feed('speaker.monitor', 0.1); t.mock.timers.tick(20);
  assert.equal(writes, 1);
});

test('audio meter uses a dB scale for quiet signals and silence', () => {
  assert.equal(audioLevelPercent(0), 0);
  assert.ok(audioLevelPercent(0.01) > 33);
  assert.equal(audioLevelPercent(1), 100);
  assert.equal(audioLevelPercent(NaN), 0);
});
