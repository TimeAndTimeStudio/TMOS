// TMGit — repository service: names, listing, creation, per-repository lock.
import fs from "node:fs/promises";
import path from "node:path";
import config from "./config.js";
import { AppError } from "./errors.js";
import {
  initRepo,
  commitEmpty,
  countCommits,
  lastCommit,
  revParse,
  asAppError,
} from "./git.js";

const REPO_NAME_RE = new RegExp(config.repoNamePattern);
const WINDOWS_RESERVED = new Set([
  "con", "prn", "aux", "nul",
  "com1", "com2", "com3", "com4", "com5", "com6", "com7", "com8", "com9",
  "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9",
]);

export function reposRoot() {
  return path.join(config.dataDir, "repos");
}

/** SPEC §9.1 — throws INVALID_REPO_NAME. */
export function validateName(name) {
  if (typeof name !== "string") throw new AppError("INVALID_REPO_NAME");
  const value = name.trim();
  if (!REPO_NAME_RE.test(value)) throw new AppError("INVALID_REPO_NAME");
  if (value.endsWith(".") || value.toLowerCase().endsWith(".git")) {
    throw new AppError("INVALID_REPO_NAME");
  }
  if (WINDOWS_RESERVED.has(value.toLowerCase())) throw new AppError("INVALID_REPO_NAME");
  if (/[^\x20-\x7e]/.test(value)) throw new AppError("INVALID_REPO_NAME");
  return value;
}

/** Absolute path of a repository, verified to stay inside data/repos. */
export function resolveRepoPath(name) {
  const value = validateName(name);
  const root = reposRoot();
  const target = path.resolve(root, value);
  const rel = path.relative(root, target);
  if (rel === "" || rel.startsWith("..") || path.isAbsolute(rel)) {
    throw new AppError("INVALID_REPO_NAME");
  }
  return target;
}

async function isRepoDir(dir) {
  try {
    const st = await fs.stat(path.join(dir, ".git"));
    return st.isDirectory();
  } catch {
    return false;
  }
}

async function mapLimit(items, limit, fn) {
  const results = new Array(items.length);
  let next = 0;
  async function worker() {
    while (next < items.length) {
      const i = next++;
      results[i] = await fn(items[i], i);
    }
  }
  const workers = Array.from({ length: Math.min(limit, items.length) }, worker);
  await Promise.all(workers);
  return results;
}

function summarize(name, count, last) {
  return {
    name,
    commitCount: count,
    lastCommit: last
      ? {
          hash: last.hash,
          shortHash: last.shortHash,
          subject: last.subject,
          date: last.date,
        }
      : null,
  };
}

/** Every directory under data/repos that contains .git, newest activity first. */
export async function listRepos() {
  let entries;
  try {
    entries = await fs.readdir(reposRoot(), { withFileTypes: true });
  } catch (err) {
    if (err.code === "ENOENT") return [];
    throw err;
  }
  const dirs = [];
  for (const e of entries) {
    if (!e.isDirectory()) continue;
    const dir = path.join(reposRoot(), e.name);
    if (await isRepoDir(dir)) dirs.push({ name: e.name, dir });
  }
  const rows = await mapLimit(dirs, 8, async ({ name, dir }) => {
    try {
      const count = await countCommits(dir);
      const last = await lastCommit(dir);
      return summarize(name, count, last);
    } catch {
      return summarize(name, 0, null);
    }
  });
  rows.sort((a, b) => {
    const da = a.lastCommit ? Date.parse(a.lastCommit.date) : 0;
    const db = b.lastCommit ? Date.parse(b.lastCommit.date) : 0;
    return db - da;
  });
  return rows;
}

async function existsCaseInsensitive(name) {
  const root = reposRoot();
  let entries;
  try {
    entries = await fs.readdir(root);
  } catch {
    return false;
  }
  const lower = name.toLowerCase();
  return entries.some((e) => e.toLowerCase() === lower);
}

/** Summary of one repository, or REPO_NOT_FOUND. */
export async function getRepo(name) {
  const dir = resolveRepoPath(name);
  if (!(await isRepoDir(dir))) throw new AppError("REPO_NOT_FOUND");
  const [count, last, head] = await Promise.all([
    countCommits(dir).catch(() => 0),
    lastCommit(dir).catch(() => null),
    revParse(dir, "HEAD").catch(() => null),
  ]);
  return {
    repo: {
      name: path.basename(dir),
      commitCount: count,
      head,
      lastCommit: last
        ? {
            hash: last.hash,
            shortHash: last.shortHash,
            subject: last.subject,
            date: last.date,
          }
        : null,
    },
  };
}

/**
 * SPEC §9.2 — mkdir (non-recursive, atomic duplicate detection) → git init →
 * config → empty initial commit. Any failure removes only what we created.
 */
export async function createRepo(name) {
  const dir = resolveRepoPath(name);
  await fs.mkdir(reposRoot(), { recursive: true }); // ensure the root exists
  if (await existsCaseInsensitive(path.basename(dir))) throw new AppError("REPO_EXISTS");
  try {
    await fs.mkdir(dir); // non-recursive: EEXIST means duplicate
  } catch (err) {
    if (err.code === "EEXIST") throw new AppError("REPO_EXISTS");
    throw err;
  }
  let created = true;
  try {
    await initRepo(dir);
    await commitEmpty(dir, "Initial commit");
    created = false;
    const [count, last, head] = await Promise.all([
      countCommits(dir),
      lastCommit(dir),
      revParse(dir, "HEAD"),
    ]);
    return {
      repo: {
        name: path.basename(dir),
        commitCount: count,
        head,
        lastCommit: last
          ? { hash: last.hash, shortHash: last.shortHash, subject: last.subject, date: last.date }
          : null,
      },
    };
  } catch (err) {
    if (created) {
      await fs.rm(dir, { recursive: true, force: true }).catch(() => {});
    }
    throw asAppError(err);
  }
}

/** Delete a repository directory (including .git and release assets) under its lock. */
export async function deleteRepo(name) {
  const dir = resolveRepoPath(name);
  return withRepoLock(name, async () => {
    if (!(await isRepoDir(dir))) throw new AppError("REPO_NOT_FOUND");
    await fs.rm(dir, { recursive: true, force: true });
    return { deleted: path.basename(dir) };
  });
}

// ── per-repository serialization ───────────────────────────────────────
const locks = new Map();

/** Chains mutating operations for one repository so they run one at a time. */
export async function withRepoLock(name, fn) {
  const key = String(name).toLowerCase();
  const previous = locks.get(key) ?? Promise.resolve();
  const run = previous.catch(() => {}).then(fn);
  const tail = run.catch(() => {});
  locks.set(key, tail);
  try {
    return await run;
  } finally {
    if (locks.get(key) === tail) locks.delete(key);
  }
}
