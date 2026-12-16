// TMGit — upload service: streaming multipart → staging → validate → apply → commit.
import fs from "node:fs";
import fsp from "node:fs/promises";
import path from "node:path";
import { randomUUID } from "node:crypto";
import config from "./config.js";
import { AppError } from "./errors.js";
import { MultipartParser, multipartBoundary } from "./multipart.js";
import {
  revParse,
  statusPorcelain,
  addPaths,
  hasStagedChanges,
  commit,
  lastCommit,
  rollbackWorkingTree,
} from "./git.js";
import { resolveRepoPath, withRepoLock } from "./repos.js";

const MAX_PATH_LENGTH = 1024;
const MAX_SEGMENT_LENGTH = 255;
const CONTROL_RE = /[\u0000-\u001f\u007f]/;
const WINDOWS_RESERVED_SEGMENTS = new Set([
  "con", "prn", "aux", "nul",
  "com1", "com2", "com3", "com4", "com5", "com6", "com7", "com8", "com9",
  "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9",
]);

export function stagingRoot() {
  return config.tmpDir;
}

/** SPEC §10.3 — throws INVALID_PATH. */
export function validateUploadPath(raw) {
  const invalid = (why) => {
    throw new AppError("INVALID_PATH", `Invalid file path: ${raw} (${why})`);
  };
  if (typeof raw !== "string" || raw.length === 0) invalid("empty");
  if (raw.length > MAX_PATH_LENGTH) invalid("too long");
  if (CONTROL_RE.test(raw)) invalid("control character");
  if (raw.includes("\\")) invalid("backslash not allowed");
  if (raw.startsWith("/")) invalid("absolute paths are not allowed");
  if (/^[A-Za-z]:/.test(raw)) invalid("drive paths are not allowed");
  const segments = raw.split("/");
  for (const seg of segments) {
    if (seg === "") invalid("empty segment");
    if (seg === "." || seg === "..") invalid("'.' segment");
    if (seg.length > MAX_SEGMENT_LENGTH) invalid("segment too long");
    if (seg.toLowerCase() === ".git") invalid("'.git' segment");
    if (process.platform === "win32") {
      if (/[ .]$/.test(seg)) invalid("trailing space or dot");
      if (seg.includes(":")) invalid("':' not allowed");
      if (WINDOWS_RESERVED_SEGMENTS.has(seg.split(".")[0].toLowerCase())) {
        invalid("reserved name");
      }
    }
  }
  return raw;
}

function normalizeMessage(raw, fileCount) {
  if (raw === undefined || raw === null) return `Upload: ${fileCount} ${fileCount === 1 ? "file" : "files"}`;
  if (typeof raw !== "string") throw new AppError("INVALID_REQUEST");
  if (raw.includes("\u0000")) throw new AppError("MESSAGE_TOO_LONG");
  const value = raw.replace(/\r\n/g, "\n").trim();
  if (value.length > config.maxMessageLength) throw new AppError("MESSAGE_TOO_LONG");
  if (value.length === 0) return `Upload: ${fileCount} ${fileCount === 1 ? "file" : "files"}`;
  return value;
}

/**
 * Stream the request body into data/tmp/<uuid>/<index>.
 * Nothing is written to the repository here — staging only.
 * @returns {Promise<{stagingDir: string, files: {index:number,path:string}[], message: string|undefined}>}
 */
function receive(req) {
  return new Promise((resolve, reject) => {
    const contentType = String(req.headers["content-type"] || "");
    const boundary = multipartBoundary(contentType);
    if (boundary.kind === "not-multipart") {
      reject(new AppError("UNSUPPORTED_MEDIA_TYPE"));
      return;
    }
    if (boundary.kind === "bad-boundary") {
      reject(new AppError("INVALID_REQUEST"));
      return;
    }
    const declared = Number(req.headers["content-length"]);
    if (Number.isFinite(declared) && declared > config.maxTotalBytes + 1024 * 1024) {
      reject(new AppError("UPLOAD_TOO_LARGE"));
      return;
    }

    const stagingDir = path.join(stagingRoot(), randomUUID());
    const limits = {
      files: config.maxFiles,
      fields: config.maxFiles + 2,
      parts: 2 * config.maxFiles + 2,
    };

    let prepared = false;
    let finished = false;
    let activeSink = null;
    let pendingPath = null;
    let message;
    let messageSeen = false;
    let index = 0;
    let totalBytes = 0;
    let sawFile = false;
    let fatal = null;

    const files = [];
    const seen = new Set();
    const writes = [];

    const settleWrites = () =>
      Promise.race([
        Promise.allSettled(writes),
        new Promise((r) => setTimeout(r, 2000)),
      ]);

    async function cleanup() {
      if (prepared) await fsp.rm(stagingDir, { recursive: true, force: true }).catch(() => {});
    }

    const abortActiveSink = () => {
      if (!activeSink) return;
      const sink = activeSink;
      activeSink = null;
      try {
        sink.stream.destroy();
      } catch {
        /* already gone */
      }
    };

    const detach = () => {
      req.removeListener("data", onData);
      req.removeListener("end", onEnd);
      req.removeListener("error", onEarlyError);
      req.removeListener("aborted", onAbort);
      req.removeListener("close", onClose);
      if (parser) parser.stop();
      req.resume(); // discard anything still incoming
    };

    const fail = (err) => {
      if (finished) return;
      finished = true;
      detach();
      abortActiveSink();
      settleWrites()
        .then(cleanup)
        .then(() => reject(err));
    };

    const onAbort = () => {
      fail(Object.assign(new Error("aborted"), { aborted: true }));
    };

    // A client hang-up is not our failure — it only means "clean up".
    const onEarlyError = () => {
      if (!finished && !req.readableEnded) onAbort();
    };
    const onClose = () => {
      if (!finished && !req.readableEnded) onAbort();
    };

    async function finishFile(sink) {
      await new Promise((res, rej) => {
        let settled = false;
        const ok = () => {
          if (!settled) {
            settled = true;
            res();
          }
        };
        const bad = (err) => {
          if (!settled) {
            settled = true;
            rej(err);
          }
        };
        sink.stream.once("error", bad);
        sink.stream.once("close", ok);
        try {
          sink.stream.end((err) => (err ? bad(err) : ok()));
        } catch (err) {
          bad(err);
        }
      });
      if (fatal) throw fatal;
      if (sink.truncated) {
        throw new AppError(
          "FILE_TOO_LARGE",
          `File too large (limit ${Math.round(config.maxFileBytes / 1048576)} MB): ${sink.rel}`,
        );
      }
      const st = await fsp.stat(sink.target).catch(() => null);
      if (!st) throw new AppError("INVALID_REQUEST");
      files.push({ index: sink.index, path: sink.rel, size: st.size });
    }

    const track = (promise) => {
      writes.push(promise);
      promise.catch((err) => fail(err));
    };

    const parser = new MultipartParser(boundary.boundary, limits, {
      onError: (err) => fail(err),
      onField: (name, value) => {
        if (fatal) return;
        if (name === "message") {
          if (messageSeen) {
            fail(new AppError("INVALID_REQUEST"));
            return;
          }
          messageSeen = true;
          message = value;
          return;
        }
        if (name === "path") {
          if (pendingPath !== null) {
            fail(new AppError("INVALID_REQUEST"));
            return;
          }
          try {
            pendingPath = validateUploadPath(value);
          } catch (err) {
            fail(err);
            return;
          }
          if (seen.has(pendingPath)) {
            fail(new AppError("DUPLICATE_PATH", `The same path appears twice: ${pendingPath}`));
            return;
          }
          return;
        }
        fail(new AppError("INVALID_REQUEST"));
      },
      onFileStart: () => {
        if (fatal) return null;
        sawFile = true;
        if (pendingPath === null) {
          fail(new AppError("INVALID_REQUEST"));
          return null;
        }
        const rel = pendingPath;
        pendingPath = null;
        const myIndex = index++;
        seen.add(rel);
        const target = path.join(stagingDir, String(myIndex));
        const stream = fs.createWriteStream(target, { flags: "wx" });
        const sink = { rel, target, stream, index: myIndex, bytes: 0, truncated: false, paused: false };
        stream.on("error", (err) => {
          if (finished) return;
          fail(err && err.code === "EEXIST" ? new AppError("INVALID_REQUEST") : new AppError("INTERNAL"));
        });
        activeSink = sink;
        return sink;
      },
      onFileData: (sink, chunk) => {
        totalBytes += chunk.length;
        if (totalBytes > config.maxTotalBytes && !fatal) {
          fatal = new AppError("UPLOAD_TOO_LARGE");
        }
        sink.bytes += chunk.length;
        if (sink.bytes > config.maxFileBytes) sink.truncated = true;
        if (fatal || sink.truncated) return; // keep draining, but write no more
        const ready = sink.stream.write(chunk);
        if (!ready && !sink.paused) {
          sink.paused = true;
          req.pause();
          sink.stream.once("drain", () => {
            sink.paused = false;
            if (!finished) req.resume();
          });
        }
      },
      onFileEnd: (sink) => {
        activeSink = null;
        track(finishFile(sink));
      },
    });

    async function finalize() {
      try {
        if (activeSink) {
          const sink = activeSink;
          activeSink = null;
          track(finishFile(sink));
        }
        const results = await Promise.allSettled(writes);
        const bad = results.find((r) => r.status === "rejected");
        if (bad) throw bad.reason;
        if (fatal) throw fatal;
        if (pendingPath !== null) throw new AppError("INVALID_REQUEST");
        if (!sawFile || files.length === 0) throw new AppError("NO_FILES");
        files.sort((a, b) => a.path.localeCompare(b.path));
        finished = true;
        detach();
        resolve({ stagingDir, files, message });
      } catch (err) {
        fail(err instanceof AppError ? err : new AppError("INVALID_REQUEST"));
      }
    }

    const onData = (chunk) => {
      if (finished) return;
      try {
        parser.feed(chunk);
      } catch (err) {
        fail(err instanceof AppError ? err : new AppError("INVALID_REQUEST"));
      }
    };

    const onEnd = () => {
      if (finished) return;
      if (!parser.finish()) {
        fail(new AppError("INVALID_REQUEST"));
        return;
      }
      void finalize();
    };

    // Staging exists before the first byte is read, so every write has a home.
    try {
      fs.mkdirSync(stagingDir, { recursive: true });
      prepared = true;
    } catch {
      reject(new AppError("INTERNAL"));
      return;
    }

    req.on("data", onData);
    req.on("end", onEnd);
    req.on("error", onEarlyError);
    req.on("aborted", onAbort);
    req.on("close", onClose);

    // The client may have hung up while repository validation awaited I/O.
    if (req.destroyed || req.aborted) onAbort();
  });
}

async function lstatSafe(p) {
  try {
    return await fsp.lstat(p);
  } catch {
    return null;
  }
}

/** SPEC §10.4 pre-checks: no symlinks anywhere along the path, no file/folder clash. */
async function planTargets(repoDir, relPaths) {
  const plans = [];
  for (const rel of relPaths) {
    const target = path.resolve(repoDir, rel);
    const relCheck = path.relative(repoDir, target);
    if (relCheck === "" || relCheck.startsWith("..") || path.isAbsolute(relCheck)) {
      throw new AppError("INVALID_PATH", `Invalid file path: ${rel}`);
    }
    const segments = rel.split("/");
    let cursor = repoDir;
    for (let i = 0; i < segments.length - 1; i++) {
      cursor = path.join(cursor, segments[i]);
      const st = await lstatSafe(cursor);
      if (!st) break;
      if (st.isSymbolicLink()) throw new AppError("INVALID_PATH", `Invalid file path: ${rel}`);
      if (!st.isDirectory()) throw new AppError("PATH_CONFLICT", `'${rel}' conflicts with an existing file or folder.`);
    }
    const finalSt = await lstatSafe(target);
    if (finalSt) {
      if (finalSt.isSymbolicLink()) throw new AppError("INVALID_PATH", `Invalid file path: ${rel}`);
      if (finalSt.isDirectory()) throw new AppError("PATH_CONFLICT", `'${rel}' conflicts with an existing file or folder.`);
    }
    plans.push({ rel, target });
  }
  return plans;
}

/**
 * Full upload pipeline for one request.
 * @param {import('node:http').IncomingMessage} req
 * @param {string} name repository name
 */
export async function uploadRequest(req, name) {
  const repoDir = resolveRepoPath(name); // validates the name first
  const exists = await fsp
    .stat(path.join(repoDir, ".git"))
    .then((st) => st.isDirectory())
    .catch(() => false);
  if (!exists) throw new AppError("REPO_NOT_FOUND");

  const received = await receive(req);
  const { stagingDir, files } = received;

  try {
    return await withRepoLock(name, () => applyUpload(repoDir, received));
  } finally {
    await fsp.rm(stagingDir, { recursive: true, force: true }).catch(() => {});
  }
}

async function applyUpload(repoDir, { stagingDir, files, message }) {
  const head = await revParse(repoDir, "HEAD");
  if (!head) throw new AppError("REPO_NO_COMMITS");

  const status = await statusPorcelain(repoDir);
  if (status.length > 0) throw new AppError("REPO_DIRTY");

  const relPaths = files.map((f) => f.path);
  const plans = await planTargets(repoDir, relPaths);

  const commitMessage = normalizeMessage(message, files.length);

  let moved = false;
  try {
    for (const file of files) {
      const plan = plans.find((p) => p.rel === file.path);
      await fsp.mkdir(path.dirname(plan.target), { recursive: true });
      const src = path.join(stagingDir, String(file.index));
      try {
        await fsp.rename(src, plan.target);
      } catch (err) {
        if (err.code === "EXDEV") {
          await fsp.copyFile(src, plan.target);
          await fsp.unlink(src);
        } else {
          throw err;
        }
      }
    }
    moved = true;

    await addPaths(repoDir, relPaths);
    const changed = await hasStagedChanges(repoDir);
    if (!changed) {
      return {
        committed: false,
        fileCount: files.length,
        message: "No changes: the uploaded files are identical to the current version.",
      };
    }
    await commit(repoDir, commitMessage);
    const [newHead, last] = await Promise.all([revParse(repoDir, "HEAD"), lastCommit(repoDir)]);
    return {
      committed: true,
      fileCount: files.length,
      commit: {
        hash: newHead,
        shortHash: last ? last.shortHash : newHead.slice(0, 7),
        subject: last ? last.subject : commitMessage,
        date: last ? last.date : new Date().toISOString(),
      },
    };
  } catch (err) {
    if (moved) {
      try {
        await rollbackWorkingTree(repoDir);
      } catch (rollbackErr) {
        console.error("[rollback] failed after upload error:", rollbackErr);
        throw new AppError("ROLLBACK_FAILED");
      }
    }
    if (err instanceof AppError) throw err;
    console.error("[upload] failed:", err);
    throw new AppError("GIT_FAILED");
  }
}
