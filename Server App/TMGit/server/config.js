// TMGit — configuration (config.json + env-driven, frozen export).
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const CONFIG_FILE = path.join(ROOT, "config.json");

const MB = 1024 * 1024;
const GB = 1024 * MB;

function loadFileConfig() {
  try {
    const raw = fs.readFileSync(CONFIG_FILE, "utf8");
    const parsed = JSON.parse(raw);
    return parsed && typeof parsed === "object" ? parsed : {};
  } catch {
    return {};
  }
}

const fileCfg = loadFileConfig();

function intSetting(envName, fileKey, fallback) {
  const rawEnv = process.env[envName];
  if (rawEnv !== undefined && rawEnv !== "") {
    const n = Number(rawEnv);
    if (Number.isFinite(n) && n > 0) return Math.floor(n);
  }
  const rawFile = fileCfg[fileKey];
  if (rawFile !== undefined && rawFile !== "") {
    const n = Number(rawFile);
    if (Number.isFinite(n) && n > 0) return Math.floor(n);
  }
  return fallback;
}

function strSetting(envName, fileKey, fallback) {
  const rawEnv = process.env[envName];
  if (rawEnv !== undefined && rawEnv !== "") return rawEnv;
  const rawFile = fileCfg[fileKey];
  if (typeof rawFile === "string" && rawFile.trim() !== "") return rawFile.trim();
  return fallback;
}

function resolveDataDir(rawPath) {
  if (rawPath === "~") return os.homedir();
  if (rawPath.startsWith("~/") || rawPath.startsWith("~\\")) {
    return path.resolve(os.homedir(), rawPath.slice(2));
  }
  return path.resolve(ROOT, rawPath);
}

const resolvedDataDir = resolveDataDir(strSetting("DATA_DIR", "dataDir", "./data"));
const resolvedTmpDir = process.env.TMP_DIR
  ? resolveDataDir(process.env.TMP_DIR)
  : process.env.DATA_DIR
    ? path.join(resolvedDataDir, "tmp")
    : resolveDataDir(typeof fileCfg.tmpDir === "string" && fileCfg.tmpDir.trim() ? fileCfg.tmpDir.trim() : "./data/tmp");

const config = {
  root: ROOT,
  configFile: CONFIG_FILE,
  port: intSetting("PORT", "port", 8000),
  host: strSetting("HOST", "host", "127.0.0.1"),
  dataDir: resolvedDataDir,
  tmpDir: resolvedTmpDir,
  gitBin: strSetting("GIT_BIN", "gitBin", "git"),
  maxFileBytes: intSetting("MAX_FILE_MB", "maxFileMB", 100) * MB,
  maxTotalBytes: intSetting("MAX_TOTAL_MB", "maxTotalMB", 500) * MB,
  maxReleaseAssetBytes: intSetting("MAX_RELEASE_ASSET_GB", "maxReleaseAssetGB", 10) * GB,
  maxFiles: intSetting("MAX_FILES", "maxFiles", 5000),
  maxMessageLength: 1000,
  gitTimeoutMs: intSetting("GIT_TIMEOUT_MS", "gitTimeoutMs", 15 * 60 * 1000),
  allowedHosts: strSetting("ALLOWED_HOSTS", "allowedHosts", "")
    .split(",")
    .map((s) => s.trim())
    .filter(Boolean),
  repoNamePattern: "^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$",
  defaultCommitUser: { name: "TMGit", email: "tmgit@localhost" },
};

export async function setDataDir(rawPath, { persist = true } = {}) {
  if (typeof rawPath !== "string") throw new Error("INVALID_PATH");
  const trimmed = rawPath.trim();
  if (!trimmed || trimmed.includes("\0")) throw new Error("INVALID_PATH");

  const nextDataDir = resolveDataDir(trimmed);
  const nextReposDir = path.join(nextDataDir, "repos");
  const nextTmpDir = path.join(nextDataDir, "tmp");

  await fs.promises.mkdir(nextReposDir, { recursive: true });
  await fs.promises.mkdir(nextTmpDir, { recursive: true });
  await fs.promises.access(nextReposDir, fs.constants.R_OK | fs.constants.W_OK);

  config.dataDir = nextDataDir;
  config.tmpDir = nextTmpDir;

  if (persist && process.env.TMGIT_NO_SAVE_CONFIG !== "1") {
    const current = loadFileConfig();
    current.dataDir = nextDataDir;
    current.tmpDir = nextTmpDir;
    const tmpCfg = `${CONFIG_FILE}.${process.pid}.tmp`;
    await fs.promises.writeFile(tmpCfg, `${JSON.stringify(current, null, 2)}\n`, "utf8");
    await fs.promises.rename(tmpCfg, CONFIG_FILE);
  }

  return {
    dataDir: config.dataDir,
    reposRoot: nextReposDir,
    tmpDir: config.tmpDir,
  };
}

export default config;
