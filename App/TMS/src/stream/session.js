// Owner: Time And Time Studio
// Date: 2026-10-16 11:00 +0700
//
// One stream at a time. The DRM/KMS media producer writes a Matroska H.264
// stream to FFmpeg stdin; the native audio service writes PCM on fd 3. FFmpeg
// copies video and encodes AAC to RTMP. Preview is independent of publishing.

import crypto from 'node:crypto';
import { spawn } from 'node:child_process';
import { StreamError, ValidationError } from '../core/errors.js';
import { normalizeQuality, normalizeRtmpUrl, qualityPreset, redactRtmpUrl } from '../core/config.js';
import { buildFfmpegPublisherArgs, tmosFfmpegEnv } from './ffmpeg.js';

const NO_VIDEO_TIMEOUT_MS = 10_000;
const KILL_GRACE_MS = 1500;
const STDERR_TAIL_LINES = 25;

export function createStreamManager({
  ffmpegPath,
  encoder,
  readSettings,
  logger,
  nativeAudio = null,
  videoSources = null,
  spawnFn = spawn,
}) {
  if (!ffmpegPath) throw new TypeError('createStreamManager: ffmpegPath is required');
  if (!encoder) throw new TypeError('createStreamManager: encoder is required');
  if (!videoSources || typeof videoSources !== 'object') {
    throw new TypeError('createStreamManager: DRM/KMS video sources are required');
  }

  let session = null;

  function clearTimers() {
    if (session?.timer) {
      clearInterval(session.timer);
      session.timer = null;
    }
    if (session?.killTimer) {
      clearTimeout(session.killTimer);
      session.killTimer = null;
    }
  }

  function pushStderr(line) {
    if (!session) return;
    session.stderr.push(line);
    if (session.stderr.length > STDERR_TAIL_LINES) session.stderr.shift();
  }

  function finishToIdle(reason) {
    if (!session) return;
    clearTimers();
    nativeAudio?.stop().catch((error) => logger?.warn('native audio stop failed', { message: error.message }));
    session = null;
  }

  function fail(code, message) {
    if (!session) return;
    const tail = session.stderr.slice(-6).join('\n');
    logger?.error('stream failed', { code, message, stderr: tail || undefined });
    clearTimers();
    session.state = 'error';
    session.error = { code, message, detail: tail || undefined };
    killChild();
  }

  function killChild({ resumePreview = true, stopCapture = true } = {}) {
    if (!session?.child) return;
    const child = session.child;
    session.child = null;
    let captureStop = Promise.resolve();
    if (stopCapture && session.capture) {
      const capture = session.capture;
      session.capture = null;
      captureStop = Promise.resolve(capture.stop({ resumePreview })).catch((error) => {
        logger?.warn('DRM/KMS capture stop failed', { message: error.message });
      });
      session.captureStopPromise = captureStop;
    }
    nativeAudio?.stop().catch((error) => logger?.warn('native audio stop failed', { message: error.message }));
    try {
      child.stdio?.[3]?.end();
    } catch {
      /* ignore */
    }
    const stopPublisher = async () => {
      // The KMS process writes a Matroska trailer on SIGTERM. Let it finish
      // before EOF reaches the FFmpeg publisher, or the publisher may reject
      // a truncated input.
      await captureStop;
      try { child.stdin?.end(); } catch { /* ignore */ }
      try { child.kill('SIGTERM'); } catch { /* already gone */ }
      const timer = setTimeout(() => {
        try {
          if (child.exitCode === null && child.signalCode === null) child.kill('SIGKILL');
        } catch { /* ignore */ }
      }, KILL_GRACE_MS);
      timer.unref?.();
    };
    void stopPublisher();
  }

  function onChildExit(code, signal) {
    if (!session) return;
    if (session.state === 'error') return; // fail() already owns teardown
    const wasStopping = session.state === 'stopping';
    const tail = session.stderr.slice(-6).join('\n');
    if (wasStopping) {
      logger?.info('ffmpeg exited', { code, signal });
      finishToIdle('stopped');
      return;
    }
    logger?.error('ffmpeg exited unexpectedly', { code, signal, stderr: tail || undefined });
    fail(
      'FFMPEG_EXITED',
      signal
        ? `ffmpeg was terminated by ${signal}`
        : `ffmpeg exited with code ${code} — the RTMP target probably refused the connection`,
    );
  }

  function tick() {
    if (!session || (session.state !== 'starting' && session.state !== 'live')) return;
    const now = Date.now();

    const deltaMs = now - session.sampleAt;
    if (deltaMs >= 1000) {
      session.stats.submittedFps = Math.round(((session.stats.videoFrames - session.sampleFrames) * 1000) / deltaMs);
      session.stats.encodedFps = Math.round(((session.stats.encodedFrames - session.sampleEncodedFrames) * 1000) / deltaMs);
      session.stats.videoKbps = Math.round(
        ((session.stats.encodedVideoBytes - session.sampleBytes) * 8) / deltaMs,
      );
      session.sampleAt = now;
      session.sampleFrames = session.stats.videoFrames;
      session.sampleEncodedFrames = session.stats.encodedFrames;
      session.sampleBytes = session.stats.encodedVideoBytes;
    }

    if (session.stats.videoFrames === 0) {
      if (now - session.startedAt > NO_VIDEO_TIMEOUT_MS) {
        fail('NO_SCREEN_FRAMES', 'no source frames arrived at the live worker — check capture selection');
      }
      return;
    }

    // The native DRM/KMS media producer owns video pacing. PipeWire audio may
    // be silent or reconnecting without stopping the video publisher.
  }

  function status() {
    if (!session) return { state: 'idle', id: null, error: null, stats: null };
    const now = Date.now();
    return {
      state: session.state,
      id: session.id,
      startedAt: new Date(session.startedAt).toISOString(),
      uptimeMs: now - session.startedAt,
      target: session.target,
      quality: session.quality,
      width: session.width,
      height: session.height,
      fps: session.fps,
      bitrateKbps: session.bitrateKbps,
      audio: session.audio,
      encoder: session.encoder,
      error: session.error,
      stats: {
        videoFrames: session.stats.videoFrames,
        audioChunks: session.stats.audioChunks,
        videoBytes: session.stats.videoBytes,
        encodedVideoBytes: session.stats.encodedVideoBytes,
        audioBytes: session.stats.audioBytes,
        droppedFrames: session.stats.droppedFrames,
        fps: session.stats.encodedFps,
        encodedFps: session.stats.encodedFps,
        submittedFps: session.stats.submittedFps,
        encodedFrames: session.stats.encodedFrames,
        videoKbps: session.stats.videoKbps,
        lastFrameAt: session.lastVideoAt ? new Date(session.lastVideoAt).toISOString() : null,
      },
      stderrTail: session.stderr.slice(-6),
    };
  }

  const manager = {
    status,

    async startAudioMonitor() {
      if (!nativeAudio) throw new StreamError('Audio server is unavailable', { code: 'AUDIO_NOT_ACTIVE' });
      if (session) return nativeAudio.status();
      if (nativeAudio.status().active) return nativeAudio.status();
      const settings = typeof readSettings === 'function' ? readSettings() : {};
      return nativeAudio.start({ volume: Number(settings.desktopVolume ?? 1), mic: { ...settings, enabled: false } });
    },

    async stopAudioMonitor() {
      if (!session) await nativeAudio?.stop();
      return nativeAudio?.status() ?? { active: false, microphone: false };
    },

    busy() {
      return session !== null && session.state !== 'error';
    },

    async start({ rtmpUrl, quality, source = 'screen', audio = true, desktopVolume = 1, micEnabled = false, micDevice = '' } = {}) {
      if (session && session.state !== 'error') {
        throw new StreamError('A stream is already running', {
          code: 'STREAM_ALREADY_RUNNING',
          details: { state: session.state, id: session.id },
        });
      }

      const settings = typeof readSettings === 'function' ? readSettings() : {};
      const url = normalizeRtmpUrl(rtmpUrl ?? settings.rtmpUrl);
      if (!url) {
        throw new ValidationError('No RTMP URL set — paste your rtmp:// server URL first', {
          code: 'RTMP_URL_MISSING',
        });
      }
      const qualityName = normalizeQuality(quality ?? settings.quality);
      if (!['screen', 'android'].includes(source)) throw new ValidationError('Source must be screen or android');
      const preset = qualityPreset(qualityName);
      const withAudio = audio !== false;
      const withDenoise = withAudio && settings.noiseSuppression !== false;

      // Drop a previous errored session before replacing it.
      if (session) {
        clearTimers();
        session = null;
      }

      const mediaPublisher = source === 'screen'
        ? videoSources?.desktop?.startPublisher
        : videoSources?.phone?.startPublisher;
      const nativePublisher = typeof mediaPublisher === 'function';
      if (!nativePublisher) {
        throw new StreamError(`The ${source} DRM/KMS media pipeline is unavailable; software/JPEG fallback is disabled`, {
          code: 'MEDIA_CAPTURE_UNAVAILABLE', status: 503,
        });
      }
      const args = buildFfmpegPublisherArgs({ rtmpUrl: url, audio: withAudio });

      const id = crypto.randomBytes(8).toString('hex');
      logger?.info('starting ffmpeg', {
        id,
        target: redactRtmpUrl(url),
        quality: qualityName,
        encoder: 'h264_vaapi via DRM/KMS media engine',
        audio: withAudio,
        noiseSuppression: withDenoise,
      });

      let child;
      try {
        child = spawnFn(ffmpegPath, args, {
          stdio: ['pipe', 'ignore', 'pipe', 'pipe'],
          env: tmosFfmpegEnv(),
        });
      } catch (err) {
        throw new StreamError(`Cannot start ffmpeg: ${err.message}`, {
          code: 'FFMPEG_SPAWN_FAILED',
          status: 503,
          cause: err,
        });
      }

      session = {
        id,
        state: 'starting',
        startedAt: Date.now(),
        liveAt: null,
        target: redactRtmpUrl(url),
        quality: qualityName,
        width: preset.width,
        height: preset.height,
        fps: preset.fps,
        bitrateKbps: preset.bitrateKbps,
        audio: withAudio,
        encoder: 'h264_vaapi via DRM/KMS media engine',
        child,
        capture: null,
        captureStopPromise: null,
        stderr: [],
        error: null,
        timer: null,
        source,
        killTimer: null,
        sampleAt: Date.now(),
        sampleFrames: 0,
        sampleEncodedFrames: 0,
        sampleBytes: 0,
        stats: {
          videoFrames: 0,
          encodedFrames: 0,
          audioChunks: 0,
          videoBytes: 0,
          encodedVideoBytes: 0,
          audioBytes: 0,
          droppedFrames: 0,
          submittedFps: 0,
          encodedFps: 0,
          videoKbps: 0,
        },
        lastVideoAt: 0,
        lastAudioAt: 0,
      };

      if (nativePublisher) {
        try {
          session.capture = await mediaPublisher.call(source === 'screen' ? videoSources.desktop : videoSources.phone, {
            fps: preset.fps,
            destination: child.stdin,
            onStatus: (report) => {
              if (session?.id !== id || !report) return;
              session.stats.videoFrames = Number(report.captured) || 0;
              session.stats.encodedFrames = Number(report.encoded) || 0;
              session.stats.submittedFps =
                Number(report.compositedFps ?? report.captureFps) || 0;
              session.stats.encodedFps = Number(report.encodedFps) || 0;
              session.stats.droppedFrames = Number(report.dropped) || 0;
              if (session.stats.videoFrames > 0 && session.state === 'starting') {
                session.state = 'live';
                session.liveAt = Date.now();
                logger?.info('DRM/KMS H.264 video reached publisher', { source, target: session.target, quality: session.quality });
              }
            },
          });
          session.capture.child.once('close', (code, signal) => {
            if (session?.id !== id || ['stopping', 'error'].includes(session.state)) return;
            fail('MEDIA_CAPTURE_EXITED', `DRM/KMS media engine stopped (${code ?? signal ?? 'unknown'})`);
          });
        } catch (error) {
          killChild({ resumePreview: true });
          clearTimers();
          session = null;
          throw new StreamError(`Could not start the ${source} DRM/KMS media pipeline: ${error.message}`, {
            code: 'MEDIA_CAPTURE_FAILED', status: 503, cause: error,
          });
        }
      }

      child.once('error', (err) => {
        if (!session || session.id !== id) return;
        fail('FFMPEG_SPAWN_FAILED', `cannot run ffmpeg: ${err.message}`);
      });
      const inputFailed = () => {
        if (session?.id === id && session.state !== 'stopping' && session.state !== 'error') fail('FFMPEG_INPUT_CLOSED', 'the encoder closed its input — check the RTMP connection');
      };
      child.stdin?.on('error', inputFailed);
      child.stdio?.[3]?.on('error', inputFailed);
      let encoderStderrPending = '';
      function encoderLine(line) {
        const text = line.trim();
        const packet = /^TMS_VIDEO_BYTES=(\d+)$/.exec(text);
        if (packet) {
          const bytes = Number(packet[1]);
          if (Number.isSafeInteger(bytes) && bytes >= 0) {
            session.stats.encodedVideoBytes += bytes;
            session.stats.encodedFrames += 1;
          }
        } else if (text) pushStderr(text);
      }
      child.once('close', (code, signal) => {
        if (session?.id !== id) return;
        if (encoderStderrPending) encoderLine(encoderStderrPending);
        onChildExit(code, signal);
      });
      child.stderr?.on('data', (chunk) => {
        if (session?.id !== id) return;
        encoderStderrPending += String(chunk);
        let end;
        while ((end = encoderStderrPending.indexOf('\n')) !== -1) {
          encoderLine(encoderStderrPending.slice(0, end));
          encoderStderrPending = encoderStderrPending.slice(end + 1);
        }
        if (encoderStderrPending.length > 8192) { pushStderr(encoderStderrPending.slice(-8192)); encoderStderrPending = ''; }
      });

      session.timer = setInterval(tick, 1000);
      if (typeof session.timer.unref === 'function') session.timer.unref();
      if (withAudio && nativeAudio) {
        try {
          await nativeAudio.start({
            audioPipe: child.stdio?.[3],
            onAudioFrame: (bytes) => {
              if (session?.id !== id) return;
              session.stats.audioChunks += 1;
              session.stats.audioBytes += bytes;
              session.lastAudioAt = Date.now();
            },
            volume: desktopVolume,
            mic: { ...settings, enabled: Boolean(micEnabled), device: micDevice },
          });
        } catch (error) {
          logger?.error('native audio capture failed', { message: error.message });
          killChild();
          clearTimers();
          session = null;
          throw new StreamError(`Could not start system audio capture: ${error.message}`, {
            code: 'AUDIO_CAPTURE_FAILED', status: 503, cause: error,
          });
        }
      }

      return manager.status();
    },

    setMicrophone(enabled, device = '', options = {}) {
      if (!nativeAudio || (!session && !nativeAudio.status().active) || (session && !session.audio)) throw new StreamError('Audio server is not active', { code: 'AUDIO_NOT_ACTIVE' });
      return nativeAudio.setMicrophone(enabled, device, { ...(typeof readSettings === 'function' ? readSettings() : {}), ...options });
    },

    audioStatus() { return nativeAudio?.status() ?? { active: false, microphone: false }; },
    audioSources() { return nativeAudio?.listMicrophoneSources() ?? Promise.resolve({ sources: [], defaultSource: '' }); },
    configureAudio(options) { nativeAudio?.configure(options); },

    async stop(reason = 'requested') {
      if (!session) {
        throw new StreamError('No stream is running', { code: 'STREAM_NOT_RUNNING' });
      }
      if (session.state === 'stopping') return manager.status();

      logger?.info('stopping stream', { id: session.id, reason });
      session.state = 'stopping';
      clearTimers();
      killChild();

      // onChildExit moves us to idle; poll briefly, then force it. The poll
      // is not unref'd — it must keep the event loop alive until stop()
      // settles, even when nothing else is pending (a bare test, say).
      await new Promise((resolve) => {
        const deadline = Date.now() + KILL_GRACE_MS + 200;
        const poll = setInterval(() => {
          if (!session || session.state !== 'stopping' || Date.now() > deadline) {
            clearInterval(poll);
            resolve();
          }
        }, 20);
      });

      if (session && session.state === 'stopping') {
        await session.captureStopPromise;
        finishToIdle(reason);
      }
      return manager.status();
    },

    // On process shutdown, stop the producer first so its Matroska trailer is
    // delivered to the publisher before the HTTP server closes.
    async shutdown() {
      if (!session) {
        await nativeAudio?.stop();
        return;
      }
      clearTimers();
      session.state = 'stopping';
      killChild({ resumePreview: false });
      const deadline = Date.now() + 5000;
      await new Promise((resolve) => {
        const poll = setInterval(() => {
          if (!session || Date.now() >= deadline) {
            clearInterval(poll);
            resolve();
          }
        }, 20);
      });
      await session?.captureStopPromise;
      if (session) finishToIdle('shutdown');
      await nativeAudio?.stop();
    },
  };

  return manager;
}
