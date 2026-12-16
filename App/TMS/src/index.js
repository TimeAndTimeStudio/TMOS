#!/usr/bin/env node
// Owner: Time And Time Studio
// Date: 2026-10-16 11:00 +0700

import process from 'node:process';
import os from 'node:os';
import path from 'node:path';
import { readFile } from 'node:fs/promises';
import { loadConfig, readStreamSettings, qualityPreset, PROJECT_ROOT } from './core/config.js';
import { createLogger } from './core/logger.js';
import { ensureDir } from './core/filesystem.js';
import { assertLinuxPlatform, assertWaylandSession } from './core/platform.js';
import { createApiRouter } from './server/routes.js';
import { createTmsServer } from './server/server.js';
import { createStreamManager } from './stream/session.js';
import { createNativeAudioCapture } from './audio/native-capture.js';
import { findFfmpeg, isVaapiDevice, listVaapiDevices, vaapiDriverForDevice, pickEncoder, probeDecoders, probeEncoders, probeVaapiDecoder, probeVaapiEncoder } from './stream/ffmpeg.js';
import { createOverlayManager } from './overlay/renderer.js';
import { createPhoneManager } from './scenes/scrcpy.js';
import { createDesktopCapture } from './scenes/desktop-capture.js';
import { createRecordingManager } from './recording/session.js';
import { createTtsEngine } from './tts/engine.js';
import { createTikTokGateway } from './tts/gateway.js';

const SHUTDOWN_TIMEOUT_MS = 5000;
const KNOWN_FLAGS = new Set(['-h', '--help', '-v', '--version']);

async function packageVersion() {
  try {
    const raw = await readFile(new URL('../APP_VERSION', import.meta.url), 'utf8');
    return raw.trim() || '0.0.0';
  } catch {
    return '0.0.0';
  }
}

async function printHelp() {
  const version = await packageVersion();
  process.stdout.write(
    [
      `tms ${version} — TMS, Time Mini Stream`,
      '',
      'Usage:',
      '  tms                Start the stream server (the TMS window opens on it)',
      '  tms --help, -h     Show this help',
      '  tms --version, -v  Print the installed version',
      '',
      'Environment:',
      '  TMS_HOST        Bind host (default 127.0.0.1)',
      '  TMS_PORT        Bind port (default 8654)',
      '  TMS_LOG_LEVEL   debug | info | warn | error | silent (default warn)',
      '  TMS_DATA_DIR    Data directory (default ~/.tms-stream)',
      '  TMS_RECORDINGS_DIR  MP4 recording directory (default ~/Videos/TMS)',
      '  TMS_VAAPI_DEVICE DRM render node for a supported AMD or Intel H.264 GPU (auto-detected by default)',
      '',
      'Requirements: Linux, a Wayland session, Node.js >= 18.17, TMOS FFmpeg with',
      'h264_vaapi and a working supported VA-API render node. RTMP is the only output protocol.',
      '',
    ].join('\n')
  );
}

function fail(message, detail) {
  process.stderr.write(`TMS failed to start: ${message}\n`);
  if (detail) process.stderr.write(`${detail}\n`);
  process.exit(1);
}

async function main() {
  const args = process.argv.slice(2);
  if (args.includes('-h') || args.includes('--help')) {
    await printHelp();
    return;
  }
  if (args.includes('-v') || args.includes('--version')) {
    process.stdout.write(`${await packageVersion()}\n`);
    return;
  }
  const unknown = args.filter((arg) => !KNOWN_FLAGS.has(arg));
  if (unknown.length > 0) {
    process.stderr.write(`tms: unknown option \`${unknown[0]}\`\nTry \`tms --help\` for usage.\n`);
    process.exitCode = 1;
    return;
  }

  assertLinuxPlatform();
  assertWaylandSession();

  const config = loadConfig();
  await ensureDir(config.paths.logsDir);

  const logger = createLogger({
    level: config.log.level,
    file: config.log.file,
    context: { app: 'tms' },
  });

  logger.info('starting', {
    version: config.version,
    node: process.version,
    dataDir: config.paths.dataDir,
  });

  const ffmpegInfo = await findFfmpeg();
  if (!ffmpegInfo) {
    fail(
      'The TMOS FFmpeg package is missing or its binary does not match the packaged build manifest.',
      '  Install the matching tmos-ffmpeg package from the TMOS repository.',
    );
  }

  const decoders = await probeDecoders(ffmpegInfo.path);
  if (!decoders.has('h264')) {
    fail(
      `ffmpeg at ${ffmpegInfo.path} has no H.264 decoder.`,
      `  checked: ${[...decoders].slice(0, 12).join(', ') || '(none found)'}\n` +
        '  The TMOS FFmpeg package must include the h264 decoder for Android video.',
    );
  }

  const encoders = await probeEncoders(ffmpegInfo.path);
  const encoder = pickEncoder(encoders);
  if (!encoder) {
    fail(
      `ffmpeg at ${ffmpegInfo.path} has no usable H.264 encoder.`,
      `  checked: ${[...encoders].slice(0, 12).join(', ') || '(none found)'}\n` +
        '  TMS requires the h264_vaapi hardware encoder.',
    );
  }
  const nativeMediaEngine = path.join(PROJECT_ROOT, 'tools', 'tms-kms-media');
  const overrideDevice = process.env.TMS_VAAPI_DEVICE?.trim();
  const candidates = overrideDevice ? [overrideDevice] : listVaapiDevices();
  if (candidates.length === 0) {
    fail('No accessible supported VA-API render node was found.', '  Check the AMD/Intel GPU, /sys/class/drm, and read/write access to /dev/dri/renderD*.');
  }
  let vaapiDevice = null;
  const rejectedDevices = [];
  for (const candidate of candidates) {
    if (!isVaapiDevice(candidate)) {
      rejectedDevices.push(`${candidate}: not an accessible supported AMD/Intel render node`);
      continue;
    }
    if (!(await probeVaapiEncoder(ffmpegInfo.path, {
      device: candidate,
      onError: (error) => logger.error('VA-API encoder probe failed', {
        device: candidate,
        exitCode: error?.code ?? null,
        stderr: String(error?.stderr || error?.message || '').slice(-4000),
      }),
    }))) {
      rejectedDevices.push(`${candidate}: H.264 VA-API encoder unavailable`);
      continue;
    }
    if (!(await probeVaapiDecoder(nativeMediaEngine, { device: candidate }))) {
      rejectedDevices.push(`${candidate}: H.264 VA-API decoder unavailable`);
      continue;
    }
    vaapiDevice = candidate;
    break;
  }
  if (!vaapiDevice) {
    fail('No accessible AMD/Intel render node passed the TMOS FFmpeg encode/decode checks.',
      `${rejectedDevices.map((item) => `  ${item}`).join('\n')}\n` +
      '  The selected display is matched to its own GPU render node by the DRM/KMS media engine.');
  }
  const vaapiDriver = vaapiDriverForDevice(vaapiDevice);
  if (!vaapiDriver) fail(`Could not map ${vaapiDevice} to a supported VA-API driver.`);
  process.env.LIBVA_DRIVER_NAME = vaapiDriver;

  const nativeAudio = createNativeAudioCapture({ logger });
  const initialFps = qualityPreset(readStreamSettings(config).quality).fps;
  const desktop = createDesktopCapture({ logger });
  const recordingsDir = process.env.TMS_RECORDINGS_DIR?.trim()
    ? path.resolve(process.env.TMS_RECORDINGS_DIR.trim())
    : path.join(os.homedir(), 'Videos', 'TMS');
  const recording = createRecordingManager({
    recordingsDir,
    desktop,
    nativeAudio,
    ffmpegPath: ffmpegInfo.path,
    vaapiDevice,
    readSettings: () => readStreamSettings(config),
    logger,
  });
  void recording.cleanupStale().catch((error) => logger.warn('stale recording cleanup failed', { message: error.message }));
  const phone = createPhoneManager({
    dataDir: config.dataDir,
    mediaEnginePath: nativeMediaEngine,
    displayProvider: async () => {
      const activeDisplay = desktop.status().displayId;
      if (activeDisplay) return activeDisplay;
      const result = await desktop.listDisplays();
      return result.displays?.[0]?.id ?? null;
    },
    logger,
    initialFps,
  });
  const overlay = createOverlayManager({ dataDir: config.dataDir, initialFps });
  const stream = createStreamManager({
    ffmpegPath: ffmpegInfo.path,
    encoder,
    readSettings: () => readStreamSettings(config),
    logger,
    nativeAudio,
    videoSources: { desktop, phone, overlay },
  });

  const tts = createTtsEngine({ dataDir: config.dataDir, logger });
  const tiktokGateway = createTikTokGateway({ gatewayDir: path.join(PROJECT_ROOT, 'TTS', 'TikTok'), eventsUrl: `http://${config.server.host}:${config.server.port}/events`, credentials: tts.gatewayCredentials, onStarted: () => tts.setActive(true), onStopped: () => tts.setActive(false), logger });
  const router = createApiRouter({
    overlay,
    phone,
    desktop,
    recording,
    tts,
    tiktokGateway,
    config,
    logger,
    stream,
    ffmpeg: { ...ffmpegInfo, encoder },
  });
  const server = createTmsServer({ config, logger, router });

  let shuttingDown = false;
  const shutdown = async (reason, exitCode = 0) => {
    if (shuttingDown) return;
    shuttingDown = true;
    logger.info('shutting down', { reason });

    const timer = setTimeout(() => {
      logger.warn('shutdown timed out, forcing exit');
      process.exit(exitCode || 1);
    }, recording.busy?.() ? 120_000 : SHUTDOWN_TIMEOUT_MS);
    timer.unref();

    // Finalize an active recording before desktop.stop() is allowed to tear
    // down the DRM/KMS capture it depends on.
    await Promise.resolve().then(() => recording.shutdown()).catch((error) => {
      logger.warn('recording shutdown failed', { message: error.message });
    });
    const cleanup = [stream.shutdown, overlay.stop, phone.stop, desktop.stop,
      tiktokGateway.stop, tts.stop].map((stop) =>
      Promise.resolve().then(() => stop()).catch((error) => {
        logger.warn('shutdown cleanup failed', { message: error.message });
      }));
    await Promise.allSettled(cleanup);

    if (typeof server.closeIdleConnections === 'function') server.closeIdleConnections();
    server.close(() => {
      logger.info('stopped');
      process.exit(exitCode);
    });
  };

  server.on('error', (err) => {
    logger.error('server error', { err });
    if (err.code === 'EADDRINUSE') {
      logger.error('port already in use', { host: config.server.host, port: config.server.port });
    }
    process.exitCode = 1;
    shutdown('server-error', 1);
  });

  server.listen(config.server.port, config.server.host, () => {
    const address = server.address();
    const port = typeof address === 'object' && address ? address.port : config.server.port;
    const url = `http://${config.server.host}:${port}`;
    logger.info('server ready', { url, encoder, ffmpeg: ffmpegInfo.version });
    const settings = readStreamSettings(config);
    process.stdout.write(
      [
        '',
        '  TMS — Time Mini Stream',
        `  ${url}`,
        `  encoder: ${encoder}   target: ${settings.rtmpUrl ?? 'no RTMP URL yet'}`,
        '',
      ].join('\n'),
    );
  });

  process.on('SIGINT', () => shutdown('SIGINT'));
  process.on('SIGTERM', () => shutdown('SIGTERM'));
  process.on('uncaughtException', (err) => {
    logger.error('uncaught exception', { err });
    shutdown('uncaughtException', 1);
  });
  process.on('unhandledRejection', (reason) => {
    logger.error('unhandled rejection', {
      err: reason instanceof Error ? reason : new Error(String(reason)),
    });
  });
}

main().catch((err) => {
  const message = err instanceof Error ? err.message : String(err);
  process.stderr.write(`TMS failed to start: ${message}\n`);
  if (err instanceof Error && err.stack) process.stderr.write(`${err.stack}\n`);
  process.exit(1);
});
