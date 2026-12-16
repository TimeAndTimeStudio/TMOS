// TMGit — the ONLY module that runs Git.
// child_process.spawn with argument arrays, never a shell, never string concatenation.
import { spawn } from "node:child_process";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import config from "./config.js";
import { AppError } from "./errors.js";

const RECORD_SEP = "\x1e";
const FIELD_SEP = "\x1f";
export const LOG_FORMAT = [
  "%H",
  "%h",
  "%an",
  "%aI",
  "%P",
  "%s",
  "%(trailers:key=Reverted-To,valueonly,separator=%x2C)",
].join("%x1f") + "%x1e";

export class GitError extends Error {
  constructor(message, { exitCode, stderr, args, timedOut = false } = {}) {
    super(message);
    this.name = "GitError";
    this.exitCode = exitCode;
    this.stderr = stderr;
    this.args = args;
    this.timedOut = timedOut;
  }
}

/** Controlled environment for every Git invocation (SPEC §7.2). */
function gitEnv() {
  const env = { ...process.env };
  delete env.GIT_CONFIG_NOSYSTEM;
  delete env.GIT_CONFIG_GLOBAL;
  env.GIT_TERMINAL_PROMPT = "0";
  env.GIT_LITERAL_PATHSPECS = "1";
  env.LC_ALL = "C";
  return env;
}

/** Null device path (/dev/null) so repository hooks can never run and no folder is created. */
export function hooksPath() {
  return os.devNull;
}

/** Identity + hook disabling flags for commit-producing commands. */
function identityArgs() {
  const { name, email } = config.defaultCommitUser;
  return [
    "-c",
    `user.name=${name}`,
    "-c",
    `user.email=${email}`,
    "-c",
    `core.hooksPath=${hooksPath()}`,
  ];
}

/**
 * Run `git <args…>` in `cwd`.
 * @param {string} cwd repository directory
 * @param {string[]} args argument array (never a single string)
 * @param {{input?: string|Buffer, timeout?: number, allowExitCodes?: number[]}} [opts]
 * @returns {Promise<{stdout: string, stderr: string, exitCode: number}>}
 */
export function runGit(cwd, args, opts = {}) {
  const timeout = opts.timeout ?? config.gitTimeoutMs;
  const bin = config.gitBin;
  return new Promise((resolve, reject) => {
    let child;
    try {
      child = spawn(bin, args, {
        cwd,
        env: gitEnv(),
        stdio: ["pipe", "pipe", "pipe"],
        windowsHide: true,
      });
    } catch (err) {
      reject(new GitError(`failed to spawn ${bin}`, { args, stderr: String(err) }));
      return;
    }

    const raw = Boolean(opts.raw);
    const outChunks = [];
    let stdout = "";
    let stdoutBytes = 0;
    let stderr = "";
    let settled = false;
    let timedOut = false;

    const timer = setTimeout(() => {
      timedOut = true;
      child.kill("SIGKILL");
    }, timeout);

    if (!raw) child.stdout.setEncoding("utf8");
    child.stderr.setEncoding("utf8");
    child.stdout.on("data", (d) => {
      if (raw) {
        outChunks.push(d);
        stdoutBytes += d.length;
      } else {
        stdout += d;
        stdoutBytes = stdout.length;
      }
      if (stdoutBytes > 64 * 1024 * 1024) child.kill("SIGKILL");
    });
    child.stderr.on("data", (d) => {
      stderr += d;
      if (stderr.length > 8 * 1024 * 1024) child.kill("SIGKILL");
    });

    child.on("error", (err) => {
      if (settled) return;
      settled = true;
      clearTimeout(timer);
      reject(new GitError(`could not run ${bin}: ${err.message}`, { args, stderr: err.message }));
    });

    child.on("close", (code, signal) => {
      if (settled) return;
      settled = true;
      clearTimeout(timer);
      const exitCode = code === null ? (signal ? 128 : 1) : code;
      const result = { stdout: raw ? Buffer.concat(outChunks) : stdout, stderr, exitCode, timedOut };
      if (timedOut) {
        reject(new GitError("git timed out", { ...result, args, timedOut: true }));
        return;
      }
      const allowed = opts.allowExitCodes ?? [];
      if (exitCode !== 0 && !allowed.includes(exitCode)) {
        reject(new GitError("git exited with an error", { ...result, args }));
        return;
      }
      resolve(result);
    });

    if (opts.input !== undefined && opts.input !== null) {
      child.stdin.on("error", () => {}); // EPIPE when Git exits early
      child.stdin.end(opts.input);
    } else {
      child.stdin.end();
    }
  });
}

/** Map known Git failures onto API error codes; everything else is GIT_FAILED. */
export function gitErrorToAppError(err) {
  if (err instanceof AppError) return err;
  if (err instanceof GitError) {
    const text = `${err.stderr || ""}`;
    if (/index\.lock|Unable to create.*\.lock/i.test(text)) {
      return new AppError("REPO_BUSY");
    }
    if (err.timedOut) return new AppError("GIT_FAILED");
    return new AppError("GIT_FAILED");
  }
  return new AppError("GIT_FAILED");
}

async function git(cwd, args, opts) {
  try {
    return await runGit(cwd, args, opts);
  } catch (err) {
    throw gitErrorToAppError(err);
  }
}

/** `git --version` → "2.43.0" or null when Git is missing. */
export async function version() {
  try {
    const { stdout } = await runGit(process.cwd(), ["--version"], { timeout: 10000 });
    const m = stdout.match(/git version\s+(\d+)\.(\d+)\.(\d+)/);
    if (!m) return null;
    return { text: stdout.trim().replace(/^git version\s*/, ""), parts: [ +m[1], +m[2], +m[3] ] };
  } catch {
    return null;
  }
}

export async function assertGitAvailable() {
  const v = await version();
  if (!v) {
    throw Object.assign(new Error("Git is not installed or not on PATH."), { code: "GIT_MISSING" });
  }
  const [major, minor] = v.parts;
  if (major < 2 || (major === 2 && minor < 30)) {
    throw Object.assign(
      new Error(`Git ${v.text} is too old; version 2.30 or newer is required.`),
      { code: "GIT_TOO_OLD" },
    );
  }
  return v;
}

// ── repository operations ──────────────────────────────────────────────

export async function initRepo(dir) {
  await git(dir, ["init", "--initial-branch=main"]);
  await git(dir, ["config", "core.autocrlf", "false"]);
  await fs.promises.rm(path.join(dir, ".git", "hooks"), { recursive: true, force: true }).catch(() => {});
}

export async function commitEmpty(dir, message = "Initial commit") {
  await git(dir, [...identityArgs(), "commit", "--allow-empty", "--no-verify", "-F", "-"], {
    input: message,
  });
}

export async function revParse(dir, rev = "HEAD") {
  // exit 1 / 128 simply means "does not resolve" (unknown sha, unborn HEAD).
  const { stdout } = await git(dir, ["rev-parse", "--verify", "--quiet", `${rev}^{commit}`], {
    allowExitCodes: [0, 1, 128],
  });
  const sha = stdout.trim();
  return /^[0-9a-f]{40}$/.test(sha) ? sha : null;
}

export async function countCommits(dir) {
  const { stdout, exitCode } = await git(dir, ["rev-list", "--count", "HEAD"], {
    allowExitCodes: [0, 1, 128],
  });
  if (exitCode !== 0) return 0;
  const n = Number(stdout.trim());
  return Number.isFinite(n) ? n : 0;
}

function parseCommitLine(line) {
  const f = line.split(FIELD_SEP);
  if (f.length < 6) return null;
  return {
    hash: f[0],
    shortHash: f[1],
    author: f[2],
    date: f[3],
    parents: f[4] ? f[4].split(" ").filter(Boolean) : [],
    subject: f[5],
    revertedTo: f[6] ? f[6].split(",").map((s) => s.trim()).filter(Boolean)[0] ?? null : null,
  };
}

function parseLog(stdout) {
  return stdout
    .split(RECORD_SEP)
    .map((r) => r.replace(/^\n+|\n+$/g, ""))
    .filter((r) => r.length > 0)
    .map(parseCommitLine)
    .filter(Boolean);
}

export async function lastCommit(dir) {
  const { stdout } = await git(dir, [
    "log",
    "-n",
    "1",
    `--format=${LOG_FORMAT}`,
    "HEAD",
    "--",
  ]);
  const [commit] = parseLog(stdout);
  return commit ?? null;
}

export async function logPage(dir, limit, skip) {
  const { stdout } = await git(dir, [
    "log",
    "-n",
    String(limit),
    "--skip",
    String(skip),
    `--format=${LOG_FORMAT}`,
    "HEAD",
    "--",
  ]);
  return parseLog(stdout);
}

/** Working tree status as a NUL-separated porcelain string. */
export async function statusPorcelain(dir) {
  const { stdout } = await git(dir, ["status", "--porcelain=v1", "-z"]);
  return stdout;
}

/** Stage the given relative paths from stdin (NUL list, no argv length limit). */
export async function addPaths(dir, paths) {
  await git(dir, ["add", "--force", "--pathspec-from-file=-", "--pathspec-file-nul"], {
    input: paths.join("\0") + "\0",
  });
}

/** true when the index has staged changes. */
export async function hasStagedChanges(dir) {
  const { exitCode } = await git(dir, ["diff", "--cached", "--quiet"], { allowExitCodes: [0, 1] });
  return exitCode === 1;
}

export async function commit(dir, message) {
  await git(dir, [...identityArgs(), "commit", "--no-verify", "-F", "-"], { input: message });
}

export async function resetHard(dir, rev) {
  await git(dir, ["reset", "--hard", rev]);
}

export async function cleanFd(dir) {
  await git(dir, ["clean", "-fd"]);
}

/** Restore a repository that failed mid-operation to its pre-operation state. */
export async function rollbackWorkingTree(dir) {
  await resetHard(dir, "HEAD");
  await cleanFd(dir);
}

export async function isAncestor(dir, sha) {
  const { exitCode } = await git(dir, ["merge-base", "--is-ancestor", sha, "HEAD"], {
    allowExitCodes: [0, 1],
  });
  return exitCode === 0;
}

export async function treeOf(dir, rev) {
  const { stdout } = await git(dir, ["rev-parse", `${rev}^{tree}`]);
  return stdout.trim();
}

export async function commitTree(dir, treeSha, parents, message) {
  const args = [...identityArgs(), "commit-tree", `${treeSha}^{tree}`];
  for (const p of parents) args.push("-p", p);
  args.push("-F", "-");
  const { stdout } = await git(dir, args, { input: message });
  const sha = stdout.trim().split("\n")[0];
  if (!/^[0-9a-f]{40}$/.test(sha)) throw new AppError("GIT_FAILED");
  return sha;
}

/** Commit info for a single revision (newest-first format of §11.1). */
export async function commitInfo(dir, rev) {
  const { stdout } = await git(dir, ["log", "-n", "1", `--format=${LOG_FORMAT}`, rev, "--"]);
  const [commitRow] = parseLog(stdout);
  return commitRow ?? null;
}

const SHA_RE = /^[0-9a-f]{40}$/;

/**
 * SPEC §11.3 — restore the tree of `targetSha` as ONE new commit on top of the
 * current HEAD. History is never rewritten; `OLD` is the rollback anchor.
 * Caller must hold the repository lock.
 */
export async function revertToCommit(dir, targetSha) {
  if (typeof targetSha !== "string" || !SHA_RE.test(targetSha)) {
    throw new AppError("INVALID_COMMIT");
  }
  const exists = await revParse(dir, targetSha);
  if (!exists) throw new AppError("COMMIT_NOT_FOUND");
  if (!(await isAncestor(dir, targetSha))) throw new AppError("COMMIT_NOT_FOUND");

  const [headTree, targetTree] = await Promise.all([
    treeOf(dir, "HEAD"),
    treeOf(dir, targetSha),
  ]);
  if (headTree === targetTree) throw new AppError("ALREADY_AT_VERSION");

  const status = await statusPorcelain(dir);
  if (status.length > 0) throw new AppError("REPO_DIRTY");

  const target = await commitInfo(dir, targetSha);
  if (!target) throw new AppError("COMMIT_NOT_FOUND");

  const oldHead = await revParse(dir, "HEAD");
  if (!oldHead) throw new AppError("REPO_NO_COMMITS");

  const subject = target.subject.length > 72 ? target.subject.slice(0, 72) : target.subject;
  const message = `Revert to ${target.shortHash}: ${subject}\n\nReverted-To: ${target.hash}`;

  let newSha;
  try {
    newSha = await commitTree(dir, targetTree, [oldHead], message);
    await resetHard(dir, newSha);
  } catch (err) {
    // Roll back to the pre-revert HEAD; the branch only ever moved forward.
    try {
      const current = await revParse(dir, "HEAD").catch(() => null);
      if (current !== oldHead) await resetHard(dir, oldHead);
    } catch (rollbackErr) {
      console.error("[revert] rollback failed:", rollbackErr);
      throw new AppError("ROLLBACK_FAILED");
    }
    throw err instanceof AppError ? err : new AppError("GIT_FAILED");
  }

  const created = await commitInfo(dir, newSha);
  return {
    commit: created
      ? {
          hash: created.hash,
          shortHash: created.shortHash,
          subject: created.subject,
          date: created.date,
        }
      : { hash: newSha, shortHash: newSha.slice(0, 7), subject: message.split("\n")[0], date: new Date().toISOString() },
    restoredTo: {
      hash: target.hash,
      shortHash: target.shortHash,
      subject: target.subject,
    },
  };
}

/** Map a Git failure raised inside a service to the documented API error. */
export function asAppError(err) {
  return gitErrorToAppError(err);
}

/**
 * Stream `git cat-file blob <sha>` straight into a writable (the download
 * response) so a large file is never held in memory.
 * @param {string} dir repository directory
 * @param {string} sha 40-hex blob id
 * @param {import('node:stream').Writable} dest
 */
export function streamBlob(dir, sha, dest) {
  if (!/^[0-9a-f]{40}$/.test(sha)) {
    return Promise.reject(new AppError("INVALID_PATH"));
  }
  return new Promise((resolve, reject) => {
    let child;
    try {
      child = spawn(config.gitBin, ["cat-file", "blob", sha], {
        cwd: dir,
        env: gitEnv(),
        stdio: ["ignore", "pipe", "pipe"],
        windowsHide: true,
      });
    } catch (err) {
      reject(new GitError(`failed to spawn ${config.gitBin}`, { stderr: String(err) }));
      return;
    }

    let settled = false;
    let stderr = "";
    const finish = (err) => {
      if (settled) return;
      settled = true;
      clearTimeout(timer);
      dest.removeListener("close", onDestClose);
      if (err) reject(err);
      else resolve();
    };
    const timer = setTimeout(() => {
      child.kill("SIGKILL");
      finish(new GitError("git timed out", { timedOut: true }));
    }, config.gitTimeoutMs);
    const onDestClose = () => {
      // The client hung up: stop Git, nothing left to write.
      child.kill("SIGKILL");
      finish();
    };

    child.stderr.on("data", (d) => {
      stderr += d;
      if (stderr.length > 8 * 1024 * 1024) child.kill("SIGKILL");
    });
    child.on("error", (err) => finish(new GitError(`could not run git: ${err.message}`, { stderr: err.message })));
    child.on("close", (code) => {
      if (code !== 0) {
        finish(new GitError("git exited with an error", { exitCode: code, stderr }));
        return;
      }
      finish();
    });

    dest.once("close", onDestClose);
    child.stdout.on("error", () => {});
    child.stdout.pipe(dest);
  });
}

/**
 * List all tags in the repository, sorted by newest creator date.
 * Returns { name, commitSha, date, subject, message }[]
 */
export async function listTags(dir) {
  const { stdout } = await git(dir, [
    "for-each-ref",
    "--sort=-creatordate",
    `--format=%(refname:short)${FIELD_SEP}%(objectname)${FIELD_SEP}%(*objectname)${FIELD_SEP}%(creatordate:iso-strict)${FIELD_SEP}%(subject)${FIELD_SEP}%(contents)${RECORD_SEP}`,
    "refs/tags",
  ]);
  const tags = [];
  for (const record of stdout.split(RECORD_SEP)) {
    const trimmed = record.replace(/^\n+|\n+$/g, "");
    if (!trimmed) continue;
    const [name, objSha, derefSha, date, subject, contents] = trimmed.split(FIELD_SEP);
    if (!name) continue;
    const commitSha = derefSha || objSha;
    tags.push({
      name,
      commitSha,
      date: date || new Date().toISOString(),
      subject: subject || name,
      message: contents ? contents.trim() : "",
    });
  }
  return tags;
}

export async function createTag(dir, tag, targetSha, message = "") {
  await git(dir, [...identityArgs(), "tag", "-a", tag, targetSha, "-F", "-"], {
    input: message || tag,
  });
}

export async function deleteTag(dir, tag) {
  await git(dir, ["tag", "-d", tag]);
}

/**
 * Stream `git archive --format=<format> --prefix=<prefix>/ <treeIsh>`
 * directly into a writable stream (HTTP response).
 * @param {string} dir
 * @param {string} treeIsh
 * @param {"zip"|"tar.gz"} format
 * @param {string} prefix
 * @param {import('node:stream').Writable} dest
 */
export function streamArchive(dir, treeIsh, format, prefix, dest) {
  return new Promise((resolve, reject) => {
    let child;
    try {
      child = spawn(
        config.gitBin,
        ["archive", `--format=${format}`, `--prefix=${prefix}/`, treeIsh],
        {
          cwd: dir,
          env: gitEnv(),
          stdio: ["ignore", "pipe", "pipe"],
          windowsHide: true,
        },
      );
    } catch (err) {
      reject(new GitError(`failed to spawn ${config.gitBin}`, { stderr: String(err) }));
      return;
    }

    let settled = false;
    let stderr = "";
    const finish = (err) => {
      if (settled) return;
      settled = true;
      clearTimeout(timer);
      dest.removeListener("close", onDestClose);
      if (err) reject(err);
      else resolve();
    };
    const timer = setTimeout(() => {
      child.kill("SIGKILL");
      finish(new GitError("git timed out", { timedOut: true }));
    }, config.gitTimeoutMs);
    const onDestClose = () => {
      child.kill("SIGKILL");
      finish();
    };

    child.stderr.on("data", (d) => {
      stderr += d;
      if (stderr.length > 8 * 1024 * 1024) child.kill("SIGKILL");
    });
    child.on("error", (err) => finish(new GitError(`could not run git: ${err.message}`, { stderr: err.message })));
    child.on("close", (code) => {
      if (code !== 0) {
        finish(new GitError("git exited with an error", { exitCode: code, stderr }));
        return;
      }
      finish();
    });

    dest.once("close", onDestClose);
    child.stdout.on("error", () => {});
    child.stdout.pipe(dest);
  });
}
