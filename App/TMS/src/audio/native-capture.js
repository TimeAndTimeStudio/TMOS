import { execFile, spawn } from 'node:child_process';
import { promisify } from 'node:util';
import { MicProcessor } from '../../web/js/mic-processor.js';

const exec = promisify(execFile);
const RATE = 48_000;
const SAMPLES = 960;
const FRAME_BYTES = SAMPLES * 2;

async function sources(runner) {
  const { stdout } = await runner('pactl', ['-f', 'json', 'list', 'sources'], { timeout: 3000, maxBuffer: 2 * 1024 * 1024 });
  return JSON.parse(stdout).map((s) => ({
    name: String(s.name ?? ''), description: String(s.description ?? s.name ?? ''),
    monitor: s.properties?.['device.class'] === 'monitor' || String(s.name ?? '').endsWith('.monitor') ||
      (s.monitor_of_sink != null && Number(s.monitor_of_sink) >= 0 && Number(s.monitor_of_sink) < 0xffffffff),
  })).filter((s) => s.name);
}

export function createNativeAudioCapture({ logger = null, spawnFn = spawn, execFn = exec } = {}) {
  let pipe = null, onFrame = null, desktop = null, microphone = null, interval = null, processor = null;
  let desktopSource = '', micSource = '', micEnabled = false, desktopVolume = 1, options = {};
  let desktopBytes = Buffer.alloc(0), micBytes = Buffer.alloc(0), micLevel = 0, micInputLevel = 0, desktopLevel = 0;
  const health = { mic: { lastDataAt: 0, retryAt: 0 }, desktop: { lastDataAt: 0, retryAt: 0 } };
  const listSources = () => sources(execFn);
  async function listMicrophoneSources() {
    const [available, defaultSource] = await Promise.all([
      listSources(),
      execFn('pactl', ['get-default-source'], { timeout: 3000 }).then(({ stdout }) => stdout.trim()).catch(() => ''),
    ]);
    return { sources: available.filter((source) => !source.monitor), defaultSource };
  }

  function launch(source, kind) {
    const child = spawnFn('parec', ['--raw', '--format=s16le', `--rate=${RATE}`, '--channels=1', '--latency-msec=20', `--device=${source}`], { stdio: ['ignore', 'pipe', 'pipe'] });
    health[kind].lastDataAt = Date.now();
    child.stdout.on('data', (chunk) => {
      if ((kind === 'mic' ? microphone : desktop) !== child) return;
      health[kind].lastDataAt = Date.now();
      const old = kind === 'mic' ? micBytes : desktopBytes;
      const joined = Buffer.concat([old, chunk]);
      const cap = FRAME_BYTES * 12;
      const data = joined.length > cap ? joined.subarray(joined.length - cap) : joined;
      if (kind === 'mic') micBytes = data; else desktopBytes = data;
    });
    child.stderr.on('data', (data) => logger?.debug('parec', { kind, message: String(data).trim().slice(-300) }));
    const stopped = (code, signal) => {
      if ((kind === 'mic' ? microphone : desktop) !== child) return;
      logger?.warn('parec stopped', { kind, code, signal });
      if (kind === 'mic') { microphone = null; micBytes = Buffer.alloc(0); }
      else { desktop = null; desktopBytes = Buffer.alloc(0); }
      health[kind].retryAt = Date.now() + 1000;
    };
    child.on('error', (error) => { logger?.warn('parec failed', { kind, message: error.message }); stopped(null, null); });
    child.on('exit', stopped);
    return child;
  }

  function recoverSource(kind) {
    if (kind === 'mic' && !micEnabled) return;
    const now = Date.now(), state = health[kind];
    const child = kind === 'mic' ? microphone : desktop;
    if (child && now - state.lastDataAt <= 3000) return;
    if (child) {
      if (kind === 'mic') { microphone = null; micBytes = Buffer.alloc(0); }
      else { desktop = null; desktopBytes = Buffer.alloc(0); }
      child.kill('SIGTERM');
      logger?.warn('audio source stalled; reconnecting', { kind });
    }
    if (now < state.retryAt) return;
    state.retryAt = now + 1000;
    try {
      const replacement = launch(kind === 'mic' ? micSource : desktopSource, kind);
      if (kind === 'mic') microphone = replacement; else desktop = replacement;
    } catch (error) {
      logger?.warn('audio source reconnect failed', { kind, message: error.message });
    }
  }

  function take(kind) {
    const source = kind === 'mic' ? micBytes : desktopBytes;
    const frame = Buffer.alloc(FRAME_BYTES);
    const count = Math.min(FRAME_BYTES, source.length - source.length % 2);
    if (count) source.copy(frame, 0, 0, count);
    if (kind === 'mic') micBytes = source.subarray(count); else desktopBytes = source.subarray(count);
    return frame;
  }

  function mix() {
    if (!interval) return;
    recoverSource('desktop'); recoverSource('mic');
    const mic = take('mic'), desk = take('desktop');
    const floats = new Float32Array(SAMPLES);
    let inputPower = 0, outputPower = 0, desktopPower = 0;
    const output = Buffer.allocUnsafe(FRAME_BYTES);
    for (let i = 0; i < SAMPLES; i += 1) {
      floats[i] = micEnabled ? mic.readInt16LE(i * 2) / 32768 : 0;
      inputPower += floats[i] * floats[i];
    }
    if (micEnabled) processor?.process(floats);
    for (let i = 0; i < SAMPLES; i += 1) {
      outputPower += floats[i] * floats[i];
      const rawSystem = desk.readInt16LE(i * 2) / 32768;
      const system = rawSystem * desktopVolume;
      desktopPower += system * system;
      const value = Math.max(-0.98, Math.min(0.98, floats[i] + system));
      output.writeInt16LE(Math.round(value * (value < 0 ? 32768 : 32767)), i * 2);
    }
    // Bridge 20ms capture blocks to the 50ms UI polling cadence with a fast
    // release, so brief sounds register without leaving a sluggish meter tail.
    micInputLevel = Math.max(Math.sqrt(inputPower / SAMPLES), micInputLevel * 0.8);
    micLevel = Math.max(Math.sqrt(outputPower / SAMPLES), micLevel * 0.8);
    desktopLevel = Math.max(Math.sqrt(desktopPower / SAMPLES), desktopLevel * 0.8);
    // Measure even when FFmpeg is backpressured; encoder readiness must not
    // stop the preview meters or leave stale samples in the capture queues.
    if (pipe && !pipe.destroyed && pipe.writable && pipe.writableLength <= 192_000) {
      pipe.write(output);
      onFrame?.(output.length);
    }
  }

  async function start({ audioPipe, onAudioFrame = null, volume = 1, mic = {} } = {}) {
    await stop();
    const all = await listSources();
    const { stdout: sink } = await execFn('pactl', ['get-default-sink'], { timeout: 3000 });
    const monitor = all.find((s) => s.name === `${sink.trim()}.monitor`) ?? all.find((s) => s.monitor);
    if (!monitor) throw new Error('No PipeWire/PulseAudio output monitor source is available');
    pipe = audioPipe;
    onFrame = onAudioFrame;
    desktopVolume = Math.max(0, Math.min(2, Number(volume) || 0));
    options = mic;
    desktopSource = monitor.name;
    health.desktop.retryAt = health.mic.retryAt = 0;
    desktopBytes = micBytes = Buffer.alloc(0);
    desktop = launch(desktopSource, 'desktop');
    interval = setInterval(mix, 20);
    if (mic.enabled) await setMicrophone(true, mic.device ?? '', mic);
    logger?.info('native audio capture started', { desktopSource });
    return status();
  }

  async function setMicrophone(enabled, device = micSource, config = options) {
    if (microphone) microphone.kill('SIGTERM');
    microphone = null; micEnabled = false; processor?.destroy(); processor = null; micBytes = Buffer.alloc(0); micLevel = micInputLevel = 0;
    if (!enabled) return status();
    const all = await listSources();
    let selected = device || (await execFn('pactl', ['get-default-source'], { timeout: 3000 })).stdout.trim();
    if (!device && !all.some((s) => s.name === selected && !s.monitor)) selected = all.find((s) => !s.monitor)?.name;
    if (!all.some((s) => s.name === selected && !s.monitor)) throw new Error('Selected microphone source is unavailable');
    micSource = selected; options = config;
    processor = new MicProcessor(RATE, { noiseSuppression: config.noiseSuppression !== false, gain: Number(config.micVolume ?? 1.5), nearVoice: Number(config.nearVoice ?? 40) });
    processor.configure({ enabled: Number(config.micGate ?? 0) > 0, threshold: Number(config.micGate ?? 0) / 260 });
    microphone = launch(selected, 'mic'); micEnabled = true;
    return status();
  }

  function configure(config = {}) {
    options = { ...options, ...config };
    if ('desktopVolume' in config) desktopVolume = Math.max(0, Math.min(2, Number(config.desktopVolume) || 0));
    processor?.configure({ gain: Number(options.micVolume ?? 1.5), nearVoice: Number(options.nearVoice ?? 40), enabled: Number(options.micGate ?? 0) > 0, threshold: Number(options.micGate ?? 0) / 260 });
  }

  function status() { return { active: Boolean(interval), desktopSource, desktopVolume, desktopLevel, microphone: micEnabled, micSource, micLevel, micInputLevel, micOpen: processor?.open ?? false }; }
  async function stop() {
    if (interval) clearInterval(interval); interval = null;
    if (microphone) microphone.kill('SIGTERM'); if (desktop) desktop.kill('SIGTERM');
    microphone = desktop = null; micEnabled = false; processor?.destroy(); processor = null; pipe = null;
    desktopBytes = micBytes = Buffer.alloc(0); desktopSource = ''; micLevel = micInputLevel = desktopLevel = 0; onFrame = null;
  }
  return { start, stop, setMicrophone, configure, status, listSources, listMicrophoneSources };
}
