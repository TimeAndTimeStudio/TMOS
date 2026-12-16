// Owner: Time And Time Studio
// Date: 2026-10-15 15:40 +0700

import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { ConfigError } from './errors.js';

const MODULE_DIR = path.dirname(fileURLToPath(import.meta.url));
export const PROJECT_ROOT = path.resolve(MODULE_DIR, '..', '..');

const LOG_LEVELS = new Set(['debug', 'info', 'warn', 'error', 'silent']);

const DEFAULTS = {
  host: '127.0.0.1',
  port: 8655,
  logLevel: 'warn',
  term: 'xterm-256color',
};

export const DEFAULT_DATA_DIR = path.join(os.homedir(), '.tmt');

// ./build.sh bakes the PTY helper here (also inside every dist/ bundle); when
// it is absent — e.g. a fresh checkout — the probe builds one on demand into
// the data directory instead.
const BUNDLE_PTY_BIN = path.join(PROJECT_ROOT, 'bin', 'pty_helper');

function isPlainObject(value) {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

let cachedVersion = null;

function readVersion() {
  if (cachedVersion) return cachedVersion;
  try {
    cachedVersion = fs.readFileSync(path.join(PROJECT_ROOT, 'APP_VERSION'), 'utf8').trim() || '0.0.0';
  } catch {
    cachedVersion = '0.0.0';
  }
  return cachedVersion;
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

function normalizeShell(value) {
  if (value === undefined || value === null || value === '') return null;
  if (typeof value !== 'string' || value.trim() === '') {
    throw new ConfigError('shell must be a non-empty path or command');
  }
  return value.trim();
}

// Only a real PTY is supported: TMOS always runs TMT through a PTY, and the
// former pipe fallback (client-side line editing) was removed.
const BACKENDS = new Set(['auto', 'pty']);

function normalizeBackend(value) {
  const backend = typeof value === 'string' ? value.trim().toLowerCase() : value;
  if (!BACKENDS.has(backend)) {
    throw new ConfigError(`backend must be one of: ${[...BACKENDS].join(', ')} (got ${JSON.stringify(value)})`);
  }
  return backend;
}

function hasEnv(env, key) {
  return env[key] !== undefined && env[key] !== null;
}

export function loadConfig({ env = process.env } = {}) {
  const dataDir = hasEnv(env, 'TMT_DATA_DIR') && env.TMT_DATA_DIR.trim() !== ''
    ? path.resolve(env.TMT_DATA_DIR.trim())
    : DEFAULT_DATA_DIR;
  const configFile = path.join(dataDir, 'config.json');
  const file = readConfigFile(configFile);

  const host = normalizeHost(env.TMT_HOST ?? file.host ?? DEFAULTS.host);
  const port = normalizePort(env.TMT_PORT ?? file.port ?? DEFAULTS.port);
  const level = normalizeLevel(env.TMT_LOG_LEVEL ?? file.log ?? DEFAULTS.logLevel);
  const shell = normalizeShell(env.TMT_SHELL ?? file.shell);

  const config = {
    name: 'TMT',
    fullName: 'TMT — Time Mini Terminal',
    version: readVersion(),
    projectRoot: PROJECT_ROOT,
    paths: {
      dataDir,
      configFile,
      logsDir: path.join(dataDir, 'logs'),
      webDir: path.join(PROJECT_ROOT, 'web'),
      ptyHelperSource: path.join(PROJECT_ROOT, 'src', 'terminal', 'pty_helper.c'),
      ptyHelperBin: fs.existsSync(BUNDLE_PTY_BIN)
        ? BUNDLE_PTY_BIN
        : path.join(dataDir, 'bin', 'pty_helper'),
    },
    server: {
      host,
      port,
      hostFromEnv: hasEnv(env, 'TMT_HOST'),
      portFromEnv: hasEnv(env, 'TMT_PORT'),
    },
    log: {
      level,
      file: path.join(dataDir, 'logs', 'tmt.log'),
      fromEnv: hasEnv(env, 'TMT_LOG_LEVEL'),
    },
    terminal: {
      shell,
      backend: normalizeBackend(env.TMT_BACKEND ?? file.backend ?? 'auto'),
      term: typeof env.TMT_TERM === 'string' && env.TMT_TERM.trim() !== ''
        ? env.TMT_TERM.trim()
        : DEFAULTS.term,
      maxSessions: 8,
      idleTimeoutMs: 30 * 60 * 1000,
    },
  };

  return Object.freeze(config);
}

export function publicConfig(config) {
  return {
    name: config.name,
    fullName: config.fullName,
    version: config.version,
    host: config.server.host,
    port: config.server.port,
    paths: {
      dataDir: config.paths.dataDir,
      logsDir: config.paths.logsDir,
      webDir: config.paths.webDir,
    },
    log: config.log.level,
    shell: config.terminal.shell,
    backend: config.terminal.backend,
    term: config.terminal.term,
  };
}
