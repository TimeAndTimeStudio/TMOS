// Owner: Time And Time Studio
// Date: 2026-10-11 19:30 +0700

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
  port: 8651,
  logLevel: 'warn',
};

const DEFAULT_DATA_DIR = path.join(os.homedir(), '.tmf');
// pointer อยู่นอก data dir เอง — ย้าย data dir แล้วไฟล์นี้ยังชี้ตามไปด้วย (อ่านตอน start รอบถัดไป)
export const DATA_DIR_POINTER_FILE = path.join(os.homedir(), '.tmf.json');

// อ่าน data dir ที่ตั้งไว้จาก UI — { dataDir, from } หรือ null
// from = กด MOVE แล้วยังไม่ restart → ย้ายข้อมูลจริงตอน start รอบถัดไป
export function readDataDirPointerEntry(pointerFile = DATA_DIR_POINTER_FILE) {
  try {
    const raw = JSON.parse(fs.readFileSync(pointerFile, 'utf8'));
    if (!isPlainObject(raw)) return null;
    if (typeof raw.dataDir !== 'string' || raw.dataDir.trim() === '') return null;
    const dataDir = path.resolve(raw.dataDir.trim());
    const from =
      typeof raw.from === 'string' && raw.from.trim() !== '' ? path.resolve(raw.from.trim()) : null;
    return { dataDir, from };
  } catch {
    return null;
  }
}

// อ่าน data dir จาก pointer — คืน null เมื่อไม่มี/ไฟล์เสีย (อ่านแบบ fail-safe เสมอ)
export function readDataDirPointer(pointerFile = DATA_DIR_POINTER_FILE) {
  return readDataDirPointerEntry(pointerFile)?.dataDir ?? null;
}

export function writeDataDirPointer(toDir, { from = null, pointerFile = DATA_DIR_POINTER_FILE } = {}) {
  const payload = { dataDir: toDir };
  if (from !== null && from !== toDir) payload.from = from;
  fs.writeFileSync(pointerFile, `${JSON.stringify(payload, null, 2)}\n`, { mode: 0o600 });
}

function copyOrMoveSync(src, dst) {
  try {
    fs.renameSync(src, dst);
  } catch (err) {
    if (err?.code !== 'EXDEV') throw err;
    fs.cpSync(src, dst, { recursive: true });
    fs.rmSync(src, { recursive: true, force: true });
  }
}

// ย้ายทุกอย่างใน data dir เดิมไปที่ใหม่ (rename เดียวกันไดรฟ์ / copy+ลบ ข้ามไดรฟ์)
// แล้วเขียน pointer ให้เหลือแค่ dataDir — เขียน pointer ไม่ได้ต้องย้อนรอยย้ายกลับ กันข้อมูลอยู่สองที่
export function applyDataDirMoveSync(fromDir, toDir, { pointerFile = DATA_DIR_POINTER_FILE } = {}) {
  if (fs.existsSync(toDir) && fs.readdirSync(toDir).length > 0) {
    throw new Error(`target folder is not empty: ${toDir}`);
  }
  fs.mkdirSync(toDir, { recursive: true });
  const entries = fs.readdirSync(fromDir, { withFileTypes: true });
  const moved = [];
  try {
    for (const entry of entries) {
      const src = path.join(fromDir, entry.name);
      const dst = path.join(toDir, entry.name);
      copyOrMoveSync(src, dst);
      moved.push({ src, dst });
    }
    writeDataDirPointer(toDir, { pointerFile });
  } catch (err) {
    for (const entry of moved.reverse()) {
      try {
        copyOrMoveSync(entry.dst, entry.src);
      } catch {
        /* rollback ล้มเหลว — ข้อมูลยังอยู่ครบฝั่ง destination ไม่หาย */
      }
    }
    throw err;
  }
}

function hasDataDirEnv(env) {
  return typeof env.TMF_DATA_DIR === 'string' && env.TMF_DATA_DIR.trim() !== '';
}

// precedence: TMF_DATA_DIR (env) > pointer (มี from = ย้ายข้อมูลตอน start นี้) > default ~/.tmf
function resolveDataDir(env) {
  if (hasDataDirEnv(env)) return path.resolve(env.TMF_DATA_DIR.trim());
  const entry = readDataDirPointerEntry();
  if (entry === null) return DEFAULT_DATA_DIR;
  if (entry.from !== null && entry.from !== entry.dataDir) {
    try {
      applyDataDirMoveSync(entry.from, entry.dataDir);
      return entry.dataDir;
    } catch {
      // ย้ายไม่ได้ตอน start → เขียน pointer กลับที่เดิม (best-effort) แล้วใช้ข้อมูลชุดเดิม
      try {
        writeDataDirPointer(entry.from);
      } catch {
        /* pointer เขียนไม่ได้ → start รอบถัดไปลองย้ายใหม่ */
      }
      return entry.from;
    }
  }
  return entry.dataDir;
}

let cachedVersion = null;

function isPlainObject(value) {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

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

export function loadConfig({ env = process.env } = {}) {
  const dataDir = resolveDataDir(env);
  const configFile = path.join(dataDir, 'config.json');
  const file = readConfigFile(configFile);

  const host = normalizeHost(env.TMF_HOST ?? file.host ?? DEFAULTS.host);
  const port = normalizePort(env.TMF_PORT ?? file.port ?? DEFAULTS.port);
  const level = normalizeLevel(env.TMF_LOG_LEVEL ?? file.log ?? DEFAULTS.logLevel);

  const config = {
    name: 'TMF',
    version: readVersion(),
    projectRoot: PROJECT_ROOT,
    dataDir,
    dataDirFromEnv: hasDataDirEnv(env),
    paths: {
      dataDir,
      configFile,
      logsDir: path.join(dataDir, 'logs'),
      cacheDir: path.join(dataDir, 'cache'),
      webDir: path.join(PROJECT_ROOT, 'web'),
    },
    server: {
      host,
      port,
      hostFromEnv: env.TMF_HOST !== undefined && env.TMF_HOST !== null,
      portFromEnv: env.TMF_PORT !== undefined && env.TMF_PORT !== null,
    },
    log: {
      level,
      file: path.join(dataDir, 'logs', 'tmf.log'),
      fromEnv: env.TMF_LOG_LEVEL !== undefined && env.TMF_LOG_LEVEL !== null,
    },
  };

  return Object.freeze(config);
}

export function publicConfig(config) {
  // pointer ชี้ที่อื่นอยู่ = เปลี่ยน data dir แล้วยังไม่ได้ restart → โชว์ banner จนกว่าจะ restart
  // แต่ TMF_DATA_DIR env เหนือกว่า pointer เสมอ → env คุมอยู่ก็ไม่มีอะไรต้องรอ
  const pendingDataDir =
    config.dataDirFromEnv === true ? null : readDataDirPointerEntry()?.dataDir ?? null;
  return {
    name: config.name,
    version: config.version,
    host: config.server.host,
    port: config.server.port,
    paths: {
      dataDir: config.paths.dataDir,
      cacheDir: config.paths.cacheDir,
      logsDir: config.paths.logsDir,
      webDir: config.paths.webDir,
    },
    pendingDataDir: pendingDataDir !== null && pendingDataDir !== config.paths.dataDir ? pendingDataDir : null,
    log: config.log.level,
  };
}
