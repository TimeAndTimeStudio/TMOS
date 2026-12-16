// Owner: Time And Time Studio
// Date: 2026-10-16 11:00 +0700

import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { ConfigError, ValidationError } from './errors.js';

const MODULE_DIR = path.dirname(fileURLToPath(import.meta.url));
export const PROJECT_ROOT = path.resolve(MODULE_DIR, '..', '..');

const LOG_LEVELS = new Set(['debug', 'info', 'warn', 'error', 'silent']);

const DEFAULTS = {
  host: '127.0.0.1',
  port: 8654,
  logLevel: 'warn',
};

const DEFAULT_DATA_DIR = path.join(os.homedir(), '.tms-stream');
const DEFAULT_QUALITY = '1080p60';

// Output presets — one source of truth for the canvas size the browser draws
// at, the ffmpeg encode rate and the bitrate handed to the RTMP target.
export const QUALITY_PRESETS = Object.freeze({
  '1080p60': Object.freeze({ width: 1920, height: 1080, fps: 60, bitrateKbps: 4500 }),
});

export const QUALITY_NAMES = Object.freeze(Object.keys(QUALITY_PRESETS));

// RTMP only — every other output protocol (RTSP, SRT, HLS, HTTP-FLV, UDP) is
// out of scope on purpose, so a typo'd scheme is rejected before ffmpeg runs.
const RTMP_SCHEMES = new Set(['rtmp:', 'rtmps:']);

function isPlainObject(value) {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

function readVersion() {
  try {
    return fs.readFileSync(path.join(PROJECT_ROOT, 'APP_VERSION'), 'utf8').trim() || '0.0.0';
  } catch {
    return '0.0.0';
  }
}

export const VERSION = readVersion();

function readConfigFile(file) {
  let raw;
  try {
    raw = fs.readFileSync(file, 'utf8');
  } catch (err) {
    if (err.code === 'ENOENT') return {};
    throw new ConfigError(`Cannot read config file: ${file}`, { cause: err });
  }

  if (raw.trim() === '') return {};

  let parsed;
  try {
    parsed = JSON.parse(raw);
  } catch (err) {
    throw new ConfigError(`Invalid JSON in config file: ${file}`, { cause: err });
  }

  if (!isPlainObject(parsed)) {
    throw new ConfigError(`Config file must contain a JSON object: ${file}`);
  }
  return parsed;
}

function normalizeHost(value) {
  if (typeof value !== 'string' || value.trim() === '') {
    throw new ConfigError('host must be a non-empty string');
  }
  return value.trim();
}

function normalizePort(value) {
  const port = typeof value === 'string' ? Number(value.trim()) : value;
  if (!Number.isInteger(port) || port < 0 || port > 65535) {
    throw new ConfigError(`port must be an integer between 0 and 65535 (got ${JSON.stringify(value)})`);
  }
  return port;
}

function normalizeLevel(value) {
  const level = typeof value === 'string' ? value.trim().toLowerCase() : value;
  if (!LOG_LEVELS.has(level)) {
    throw new ConfigError(`log must be one of: ${[...LOG_LEVELS].join(', ')} (got ${JSON.stringify(value)})`);
  }
  return level;
}

export function normalizeRtmpUrl(value) {
  if (value === undefined || value === null || value === '') return null;
  if (typeof value !== 'string') {
    throw new ValidationError('rtmp must be a string like rtmp://host/app/streamkey');
  }
  const trimmed = value.trim();
  if (trimmed === '') return null;

  let url;
  try {
    url = new URL(trimmed);
  } catch (err) {
    throw new ValidationError('rtmp must be an RTMP URL like rtmp://host/app/streamkey', {
      code: 'RTMP_URL_INVALID',
      cause: err,
    });
  }
  if (!RTMP_SCHEMES.has(url.protocol)) {
    throw new ValidationError('Only RTMP is supported — use rtmp:// or rtmps://', {
      code: 'RTMP_ONLY',
      details: { scheme: url.protocol },
    });
  }
  if (url.hostname === '') {
    throw new ValidationError('rtmp URL must include a host', { code: 'RTMP_URL_INVALID' });
  }
  if (url.pathname === '' || url.pathname === '/') {
    throw new ValidationError('rtmp URL must include an app and a stream key', {
      code: 'RTMP_URL_INVALID',
    });
  }
  return trimmed;
}

// Log/health-safe form: the stream key (last path segment) never reaches a log
// file or the API — rtmp://host/live2/**** stays, the key is dropped.
export function redactRtmpUrl(value) {
  if (typeof value !== 'string' || value.trim() === '') return null;
  try {
    const url = new URL(value.trim());
    const parts = url.pathname.split('/').filter((part) => part !== '');
    // Two or more segments: the last one is the stream key. One segment is
    // the app alone, so the redacted key is appended instead of replacing it.
    if (parts.length > 1) parts[parts.length - 1] = '****';
    else parts.push('****');
    const search = url.search === '' ? '' : url.search;
    return `${url.protocol}//${url.host}/${parts.join('/')}${search}`;
  } catch {
    return 'rtmp://invalid';
  }
}

export function normalizeQuality(value) {
  if (value === undefined || value === null || value === '') return DEFAULT_QUALITY;
  if (typeof value !== 'string' || !QUALITY_PRESETS[value]) {
    throw new ValidationError(`quality must be one of: ${QUALITY_NAMES.join(', ')}`, {
      code: 'QUALITY_UNKNOWN',
      details: { value: typeof value === 'string' ? value : null, allowed: QUALITY_NAMES },
    });
  }
  return value;
}

// Input gain multiplier for the mic: 1 = unity, 4 = 4x. The default sits at
// 1.5 so a quiet mic lands at a usable level without touching the slider.
export const DEFAULT_MIC_VOLUME = 1.5;
export const MAX_MIC_VOLUME = 4;

export function normalizeMicVolume(value) {
  if (value === undefined || value === null || value === '') return DEFAULT_MIC_VOLUME;
  const volume = typeof value === 'string' ? Number(value.trim()) : value;
  if (
    typeof volume !== 'number' ||
    !Number.isFinite(volume) ||
    volume < 0 ||
    volume > MAX_MIC_VOLUME
  ) {
    throw new ValidationError(`micVolume must be a number between 0 and ${MAX_MIC_VOLUME}`, {
      code: 'MIC_VOLUME_INVALID',
    });
  }
  return volume;
}

// Noise reduction is implemented in the capture DSP before upload.
export function normalizeNoiseSuppression(value) {
  if (value === undefined || value === null) return true;
  if (typeof value !== 'boolean') {
    throw new ValidationError('noiseSuppression must be a boolean', {
      code: 'NOISE_SUPPRESSION_INVALID',
    });
  }
  return value;
}

// Sound gate: a meter-percent threshold (0 = off) below which the page sends
// silence instead of mic audio. Purely client-side — stored here as the
// user's preference, like micVolume.
export function normalizeMicGate(value) {
  if (value === undefined || value === null || value === '') return 0;
  const gate = typeof value === 'string' ? Number(value.trim()) : value;
  if (typeof gate !== 'number' || !Number.isFinite(gate) || gate < 0 || gate > 100) {
    throw new ValidationError('micGate must be a number between 0 and 100', {
      code: 'MIC_GATE_INVALID',
    });
  }
  return gate;
}

export function normalizeNearVoice(value) {
  if (value === undefined || value === null || value === '') return 40;
  if (!Number.isInteger(value) || value < 0 || value > 100) throw new ValidationError('nearVoice must be an integer between 0 and 100', { code: 'NEAR_VOICE_INVALID' });
  return value;
}

export function qualityPreset(name) {
  const quality = normalizeQuality(name);
  return QUALITY_PRESETS[quality];
}

function hasDataDirEnv(env) {
  return typeof env.TMS_DATA_DIR === 'string' && env.TMS_DATA_DIR.trim() !== '';
}

export function loadConfig({ env = process.env } = {}) {
  const dataDir = hasDataDirEnv(env)
    ? path.resolve(env.TMS_DATA_DIR.trim())
    : DEFAULT_DATA_DIR;
  const configFile = path.join(dataDir, 'config.json');
  const file = readConfigFile(configFile);

  const host = normalizeHost(env.TMS_HOST ?? file.host ?? DEFAULTS.host);
  const port = normalizePort(env.TMS_PORT ?? file.port ?? DEFAULTS.port);
  const level = normalizeLevel(env.TMS_LOG_LEVEL ?? file.log ?? DEFAULTS.logLevel);

  const config = {
    name: 'TMS',
    version: VERSION,
    projectRoot: PROJECT_ROOT,
    dataDir,
    dataDirFromEnv: hasDataDirEnv(env),
    paths: {
      dataDir,
      configFile,
      logsDir: path.join(dataDir, 'logs'),
      webDir: path.join(PROJECT_ROOT, 'web'),
    },
    server: {
      host,
      port,
      hostFromEnv: env.TMS_HOST !== undefined && env.TMS_HOST !== null,
      portFromEnv: env.TMS_PORT !== undefined && env.TMS_PORT !== null,
    },
    log: {
      level,
      file: path.join(dataDir, 'logs', 'tms.log'),
      fromEnv: env.TMS_LOG_LEVEL !== undefined && env.TMS_LOG_LEVEL !== null,
    },
    stream: {
      rtmpUrl: normalizeRtmpUrl(file.rtmp),
      quality: normalizeQuality(file.quality),
      micVolume: normalizeMicVolume(file.micVolume),
      micGate: normalizeMicGate(file.micGate),
      nearVoice: normalizeNearVoice(file.nearVoice),
      noiseSuppression: normalizeNoiseSuppression(file.noiseSuppression),
    },
  };

  return Object.freeze(config);
}

// Fresh read of the saved stream settings — the API answers with what is on
// disk right now, not with what the process booted with.
export function readStreamSettings(configOrFile) {
  const file =
    typeof configOrFile === 'string' ? configOrFile : configOrFile.paths?.configFile ?? null;
  const parsed = file ? readConfigFile(file) : {};
  return {
    rtmpUrl: normalizeRtmpUrl(parsed.rtmp),
    quality: normalizeQuality(parsed.quality),
    micVolume: normalizeMicVolume(parsed.micVolume),
    micGate: normalizeMicGate(parsed.micGate),
    nearVoice: normalizeNearVoice(parsed.nearVoice),
    noiseSuppression: normalizeNoiseSuppression(parsed.noiseSuppression),
  };
}

const STREAM_SETTING_KEYS = new Set([
  'rtmp',
  'quality',
  'micVolume',
  'micGate',
  'nearVoice',
  'noiseSuppression',
]);

export function writeStreamSettings(configOrFile, patch) {
  const file =
    typeof configOrFile === 'string' ? configOrFile : configOrFile.paths?.configFile ?? null;
  if (!file) throw new ConfigError('No config file to write stream settings to');
  if (!isPlainObject(patch)) {
    throw new ValidationError('Settings body must be a JSON object');
  }

  const unknown = Object.keys(patch).filter((key) => !STREAM_SETTING_KEYS.has(key));
  if (unknown.length > 0) {
    throw new ValidationError(`Unknown setting: ${unknown[0]}`, {
      code: 'SETTING_UNKNOWN',
      details: { unknown, allowed: [...STREAM_SETTING_KEYS] },
    });
  }

  const current = readConfigFile(file);
  const next = { ...current };
  next.quality = normalizeQuality(current.quality);

  if ('rtmp' in patch) next.rtmp = normalizeRtmpUrl(patch.rtmp);
  if ('quality' in patch) next.quality = normalizeQuality(patch.quality);
  if ('micVolume' in patch) next.micVolume = normalizeMicVolume(patch.micVolume);
  if ('micGate' in patch) next.micGate = normalizeMicGate(patch.micGate);
  if ('nearVoice' in patch) next.nearVoice = normalizeNearVoice(patch.nearVoice);
  if ('noiseSuppression' in patch) {
    next.noiseSuppression = normalizeNoiseSuppression(patch.noiseSuppression);
  }

  const payload = `${JSON.stringify(next, null, 2)}\n`;
  fs.mkdirSync(path.dirname(file), { recursive: true });
  const tmp = `${file}.${process.pid}.tmp`;
  try {
    fs.writeFileSync(tmp, payload, { mode: 0o600 });
    fs.renameSync(tmp, file);
  } catch (err) {
    try {
      fs.rmSync(tmp, { force: true });
    } catch {
      /* best effort — the real failure is rethrown below */
    }
    throw new ConfigError(`Cannot write config file: ${file}`, { cause: err });
  }

  return {
    rtmpUrl: normalizeRtmpUrl(next.rtmp),
    quality: normalizeQuality(next.quality),
    micVolume: normalizeMicVolume(next.micVolume),
    micGate: normalizeMicGate(next.micGate),
    nearVoice: normalizeNearVoice(next.nearVoice),
    noiseSuppression: normalizeNoiseSuppression(next.noiseSuppression),
  };
}

export function publicConfig(config) {
  return {
    name: config.name,
    version: config.version,
    host: config.server.host,
    port: config.server.port,
    paths: {
      dataDir: config.paths.dataDir,
      configFile: config.paths.configFile,
      logsDir: config.paths.logsDir,
      webDir: config.paths.webDir,
    },
    log: config.log.level,
    qualityPresets: QUALITY_PRESETS,
  };
}
