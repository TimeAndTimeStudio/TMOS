import { spawn, execFile } from 'node:child_process';
import { promisify } from 'node:util';
import path from 'node:path';
import { PROJECT_ROOT } from '../core/config.js';
import { listKmsDisplays } from '../kms/displays.js';
import { mediaRuntimeEnv } from '../media/runtime-env.js';

const execFileAsync = promisify(execFile);
const PREVIEW_WIDTH = 1920;
const PREVIEW_HEIGHT = 1080;

// All screen frames now enter through the DRM/KMS media engine. Preview frames
// go directly from its compositor DMA-BUF to TMA; the RTMP path pipes the
// engine's H.264 Matroska stream into FFmpeg's copy-video publisher.
export function createDesktopCapture({
  logger = null,
  spawnFn = spawn,
  execFileFn = execFileAsync,
  kmsClient = path.join(PROJECT_ROOT, 'tools', 'tms-kms-client'),
  mediaEngine = path.join(PROJECT_ROOT, 'tools', 'tms-kms-media'),
  runtimeDir = process.env.XDG_RUNTIME_DIR,
  uid = process.getuid?.(),
  env: parentEnv = process.env,
} = {}) {
  let child = null;
  let state = 'off';
  let error = null;
  let generation = 0;
  let requestedFps = 60;
  let displayId = null;
  let mode = null;
  let lastReport = null;
  let stderrTail = '';
  let frameWaiter = null;

  function status() {
    const hasFrame = Number(lastReport?.captured) > 0 && ['ready', 'streaming'].includes(state);
    return {
      state,
      error,
      backend: 'drm-kms',
      displayId,
      requestedFps,
      width: PREVIEW_WIDTH,
      height: PREVIEW_HEIGHT,
      hasFrame,
      screenSampleFps: Number(lastReport?.screenSampleFps ?? lastReport?.captureFps) || 0,
      // Compatibility alias for clients built against the earlier status API.
      captureFps: Number(lastReport?.screenSampleFps ?? lastReport?.captureFps) || 0,
      compositedFps: Number(lastReport?.compositedFps) || 0,
      encodedFps: Number(lastReport?.encodedFps) || 0,
      capturedFrames: Number(lastReport?.captured) || 0,
      encodedFrames: Number(lastReport?.encoded) || 0,
      previewFps: Number(lastReport?.previewFps) || 0,
      previewPresented: Number(lastReport?.previewPresented) || 0,
      droppedFrames: Number(lastReport?.dropped) || 0,
      previewConnected: lastReport?.previewConnected === true,
      capturePaused: lastReport?.capturePaused === true,
      previewDropped: Number(lastReport?.previewDropped) || 0,
      mode,
    };
  }

  function stopProcess(current) {
    if (!current || current.exitCode !== null || current.signalCode !== null) return Promise.resolve();
    return new Promise((resolve) => {
      const timeout = setTimeout(() => {
        if (current.exitCode === null && current.signalCode === null) current.kill('SIGKILL');
      }, 2000);
      current.once('close', () => { clearTimeout(timeout); resolve(); });
      current.kill('SIGTERM');
    });
  }

  async function stopCurrent() {
    const previous = child;
    child = null;
    if (frameWaiter) {
      const pending = frameWaiter; frameWaiter = null;
      clearTimeout(pending.timer);
      pending.reject(new Error('DRM/KMS capture was restarted before a frame arrived'));
    }
    generation += 1;
    await stopProcess(previous);
  }

  function waitForFrame(timeoutMs = 20000) {
    if (status().hasFrame) return Promise.resolve(status());
    return new Promise((resolve, reject) => {
      const pending = { generation, resolve, reject, timer: null };
      pending.timer = setTimeout(() => {
        if (frameWaiter === pending) frameWaiter = null;
        reject(new Error(`DRM/KMS media engine did not deliver a frame within ${timeoutMs / 1000} seconds`));
      }, timeoutMs);
      frameWaiter = pending;
    });
  }

  function startProcess(kind, fps, destination = null, onStatus = null) {
    const own = ++generation;
    mode = kind;
    state = 'starting';
    error = null;
    stderrTail = '';
    lastReport = null;
    let current;
    try {
      // This executable links directly to the TMOS FFmpeg shared libraries.
      // Do not inherit a user's loader overrides into the native media path.
      const env = mediaRuntimeEnv({ env: parentEnv, runtimeDir, uid });
      current = spawnFn(mediaEngine, [kind === 'stream' ? '--run' : '--preview', displayId, String(fps)], {
        stdio: ['ignore', 'pipe', 'pipe', 'pipe'],
        env,
      });
    } catch (cause) {
      state = 'error';
      error = cause.message;
      throw cause;
    }
    child = current;

    // Preview-only mode writes no video bytes to stdout. Always drain it so an
    // unexpected diagnostic cannot fill the pipe and stall KMS capture.
    if (destination) {
      current.stdout.pipe(destination, { end: false });
    } else {
      current.stdout.resume();
    }

    let statusPending = '';
    current.stdio?.[3]?.setEncoding('utf8');
    current.stdio?.[3]?.on('data', (chunk) => {
      if (own !== generation) return;
      statusPending += chunk;
      if (statusPending.length > 16384) statusPending = statusPending.slice(-8192);
      let newline;
      while ((newline = statusPending.indexOf('\n')) >= 0) {
        const line = statusPending.slice(0, newline);
        statusPending = statusPending.slice(newline + 1);
        try {
          const report = JSON.parse(line);
          if (report?.type !== 'media') continue;
          lastReport = report;
          onStatus?.(report);
          if (report.state === 'failed') {
            error = stderrTail.trim() || 'DRM/KMS media engine reported a failure';
            state = 'error';
          } else if (report.state === 'running') {
            state = Number(report.captured) > 0 ? (kind === 'stream' ? 'streaming' : 'ready') : 'starting';
          }
          if (frameWaiter?.generation === own) {
            if (report.state === 'failed') {
              const pending = frameWaiter; frameWaiter = null; clearTimeout(pending.timer);
              pending.reject(new Error(error));
            } else if (report.state === 'running' && Number(report.captured) > 0) {
              const pending = frameWaiter; frameWaiter = null; clearTimeout(pending.timer); pending.resolve(status());
            }
          }
        } catch {
          logger?.warn('invalid DRM/KMS media status event');
        }
      }
    });
    current.stderr?.setEncoding('utf8');
    current.stderr?.on('data', (chunk) => {
      if (own !== generation) return;
      stderrTail = (stderrTail + chunk).slice(-4000);
      logger?.debug('DRM/KMS media engine', { message: chunk.trim().slice(-400) });
    });
    current.once('error', (cause) => {
      if (own !== generation) return;
      error = cause.message;
      state = 'error';
      child = null;
      if (frameWaiter?.generation === own) {
        const pending = frameWaiter; frameWaiter = null; clearTimeout(pending.timer); pending.reject(cause);
      }
      logger?.error('DRM/KMS media engine failed to start', { message: error });
    });
    current.once('close', (code, signal) => {
      if (destination && !destination.destroyed) destination.end();
      if (own !== generation) return;
      child = null;
      if (state !== 'off' && state !== 'stopping') {
        error = stderrTail.trim() || `DRM/KMS media engine exited (${code ?? signal ?? 'unknown'})`;
        state = 'error';
        logger?.error('DRM/KMS media engine stopped unexpectedly', { code, signal, message: error });
      }
      if (frameWaiter?.generation === own) {
        const pending = frameWaiter; frameWaiter = null; clearTimeout(pending.timer);
        pending.reject(new Error(error || `DRM/KMS media engine exited (${code ?? signal ?? 'unknown'})`));
      }
    });
    return current;
  }

  async function start({ displayId: selectedDisplay, fps = 60 } = {}) {
    if (typeof selectedDisplay !== 'string' || !/^[0-9a-f]{16}$/.test(selectedDisplay)) {
      throw new TypeError('A DRM/KMS display ID from the display list is required');
    }
    if (![30, 60].includes(fps)) throw new TypeError('Screen capture FPS must be 30 or 60');
    const startGeneration = generation + 1;
    await stopCurrent();
    if (generation !== startGeneration) return status();
    displayId = selectedDisplay;
    requestedFps = fps;
    if (!path.isAbsolute(mediaEngine)) throw new Error('DRM/KMS media engine path must be absolute');
    startProcess('preview', fps);
    return status();
  }

  async function stop() {
    state = 'stopping';
    const stopGeneration = generation + 1;
    await stopCurrent();
    if (generation !== stopGeneration) return status();
    state = 'off';
    mode = null;
    error = null;
    lastReport = null;
    return status();
  }

  async function startPublisher({ fps, destination, onStatus }) {
    if (!displayId || !destination || destination.destroyed) {
      throw new Error('Select and start a DRM/KMS display before streaming');
    }
    if (![30, 60].includes(fps)) throw new TypeError('Stream FPS must be 30 or 60');
    const startGeneration = generation + 1;
    await stopCurrent();
    if (generation !== startGeneration) throw new Error('DRM/KMS publisher start was superseded');
    requestedFps = fps;
    let ready;
    let resolveReady;
    let rejectReady;
    ready = new Promise((resolve, reject) => { resolveReady = resolve; rejectReady = reject; });
    const current = startProcess('stream', fps, destination, (report) => {
      onStatus?.(report);
      if (report.state === 'failed') rejectReady(new Error(stderrTail.trim() || 'DRM/KMS media engine failed'));
      else if (report.state === 'running' && Number(report.captured) > 0) resolveReady();
    });
    const readyTimeout = setTimeout(() => rejectReady(new Error('DRM/KMS media engine did not deliver a frame within 20 seconds')), 20000);
    const processFailure = new Promise((_, reject) => {
      current.once('error', (cause) => reject(cause));
      current.once('close', (code, signal) => {
        if (Number(lastReport?.captured) > 0) return;
        reject(new Error(stderrTail.trim() || `DRM/KMS media engine exited before capture was ready (${code ?? signal ?? 'unknown'})`));
      });
    });
    try { await Promise.race([ready, processFailure]); }
    catch (cause) {
      clearTimeout(readyTimeout);
      await stopCurrent();
      state = 'error'; error = cause.message;
      throw cause;
    }
    clearTimeout(readyTimeout);
    return {
      child: current,
      stop: async ({ resumePreview = true } = {}) => {
        if (child !== current) return;
        state = 'stopping';
        const stoppedGeneration = generation + 1;
        await stopCurrent();
        if (generation !== stoppedGeneration) return;
        if (resumePreview && displayId) startProcess('preview', requestedFps);
        else { state = 'off'; mode = null; }
      },
    };
  }

  return {
    start,
    stop,
    status,
    startPublisher,
    listDisplays: () => listKmsDisplays({ client: kmsClient, run: execFileFn }),
    async setTargetFps(fps) {
      if (![30, 60].includes(fps)) throw new TypeError('Screen capture FPS must be 30 or 60');
      if (mode === 'stream' && ['starting', 'streaming'].includes(state))
        throw new Error('Stop streaming before changing screen capture FPS');
      requestedFps = fps;
      if (displayId && state === 'ready') {
        const startGeneration = generation + 1;
        await stopCurrent();
        if (generation !== startGeneration) return status();
        startProcess('preview', fps);
        await waitForFrame();
      }
      return status();
    },
    frame: () => null,
    subscribe() { return () => {}; },
  };
}
