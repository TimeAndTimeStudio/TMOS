// TMGit — file service: list, download, delete and rename files of a repository.
import fs from "node:fs/promises";
import path from "node:path";
import { AppError } from "./errors.js";
import {
  runGit,
  gitErrorToAppError,
  revParse,
  statusPorcelain,
  addPaths,
  hasStagedChanges,
  commit,
  lastCommit,
  rollbackWorkingTree,
} from "./git.js";
import { resolveRepoPath, withRepoLock } from "./repos.js";
import { validateUploadPath } from "./upload.js";

async function git(dir, args, opts) {
  try {
    return await runGit(dir, args, opts);
  } catch (err) {
    throw gitErrorToAppError(err);
  }
}

async function repoDir(name) {
  const dir = resolveRepoPath(name);
  const ok = await fs
    .stat(path.join(dir, ".git"))
    .then((st) => st.isDirectory())
    .catch(() => false);
  if (!ok) throw new AppError("REPO_NOT_FOUND");
  const head = await revParse(dir, "HEAD");
  if (!head) throw new AppError("REPO_NO_COMMITS");
  return dir;
}

/** Every blob of HEAD as { path, size, sha }, sorted by path. */
async function headFiles(dir) {
  const { stdout } = await git(dir, ["ls-tree", "-r", "-l", "-z", "HEAD"], { raw: true });
  const files = [];
  for (const record of stdout.toString("utf8").split("\0")) {
    if (!record) continue;
    const tab = record.indexOf("\t");
    if (tab < 0) continue;
    const meta = record.slice(0, tab).trim().split(/\s+/);
    if (meta.length < 4 || meta[1] !== "blob") continue;
    const size = Number(meta[3]);
    files.push({ path: record.slice(tab + 1), size: Number.isFinite(size) ? size : 0, sha: meta[2] });
  }
  files.sort((a, b) => (a.path < b.path ? -1 : a.path > b.path ? 1 : 0));
  return files;
}

/** Absolute path of a tracked file, still inside the repository. */
async function insideRepo(dir, rel) {
  const abs = path.resolve(dir, rel);
  const back = path.relative(dir, abs);
  if (back === "" || back.startsWith("..") || path.isAbsolute(back)) {
    throw new AppError("INVALID_PATH", `Invalid file path: ${rel}`);
  }
  let cursor = dir;
  for (const seg of rel.split("/").slice(0, -1)) {
    cursor = path.join(cursor, seg);
    const st = await fs.lstat(cursor).catch(() => null);
    if (!st) break;
    if (st.isSymbolicLink()) throw new AppError("INVALID_PATH", `Invalid file path: ${rel}`);
    if (!st.isDirectory()) throw new AppError("PATH_CONFLICT", `'${rel}' conflicts with an existing file or folder.`);
  }
  return abs;
}

/**
 * Apply one working-tree change, stage it and commit it as ONE commit.
 * Any failure restores the repository (same contract as an upload).
 */
async function commitChange(name, dir, message, change) {
  return withRepoLock(name, async () => {
    const head = await revParse(dir, "HEAD");
    if (!head) throw new AppError("REPO_NO_COMMITS");
    const status = await statusPorcelain(dir);
    if (status.length > 0) throw new AppError("REPO_DIRTY");

    let staged = [];
    try {
      staged = await change();
      if (staged.length === 0) throw new AppError("INVALID_REQUEST");
      await addPaths(dir, staged);
      if (!(await hasStagedChanges(dir))) {
        await rollbackWorkingTree(dir);
        return { committed: false, message: "No changes." };
      }
      await commit(dir, message);
    } catch (err) {
      try {
        await rollbackWorkingTree(dir);
      } catch {
        throw new AppError("ROLLBACK_FAILED");
      }
      throw err instanceof AppError ? err : new AppError("GIT_FAILED");
    }

    const [newHead, last] = await Promise.all([revParse(dir, "HEAD"), lastCommit(dir)]);
    return {
      committed: true,
      commit: {
        hash: newHead,
        shortHash: last ? last.shortHash : newHead.slice(0, 7),
        subject: last ? last.subject : message,
        date: last ? last.date : new Date().toISOString(),
      },
    };
  });
}

/** GET /api/repos/:name/files */
export async function listFiles(name) {
  const dir = await repoDir(name);
  const files = await headFiles(dir);
  return { files: files.map((f) => ({ path: f.path, size: f.size })) };
}

/** Resolve one tracked path to a blob id (download). */
export async function findFile(name, rawPath) {
  const dir = await repoDir(name);
  const target = validateUploadPath(rawPath);
  const entry = (await headFiles(dir)).find((f) => f.path === target);
  if (!entry) throw new AppError("FILE_NOT_FOUND");
  return { dir, sha: entry.sha, size: entry.size, path: entry.path };
}

/** DELETE /api/repos/:name/file */
export async function deleteFile(name, rawPath) {
  const dir = await repoDir(name);
  const target = validateUploadPath(rawPath);
  return commitChange(name, dir, `Delete: ${target}`, async () => {
    const entry = (await headFiles(dir)).find((f) => f.path === target);
    if (!entry) throw new AppError("FILE_NOT_FOUND");
    const abs = await insideRepo(dir, target);
    const st = await fs.lstat(abs).catch(() => null);
    if (!st) throw new AppError("FILE_NOT_FOUND");
    if (st.isDirectory()) throw new AppError("PATH_CONFLICT");
    await fs.rm(abs, { force: true });
    return [target];
  });
}

/** POST /api/repos/:name/rename */
export async function renameFile(name, rawFrom, rawTo) {
  const dir = await repoDir(name);
  const from = validateUploadPath(rawFrom);
  const to = validateUploadPath(rawTo);
  if (from === to) throw new AppError("INVALID_REQUEST");
  return commitChange(name, dir, `Rename: ${from} → ${to}`, async () => {
    const files = await headFiles(dir);
    if (!files.some((f) => f.path === from)) throw new AppError("FILE_NOT_FOUND");
    if (files.some((f) => f.path === to)) throw new AppError("PATH_CONFLICT");
    const src = await insideRepo(dir, from);
    const dst = await insideRepo(dir, to);
    if (await fs.lstat(dst).catch(() => null)) throw new AppError("PATH_CONFLICT");
    await fs.mkdir(path.dirname(dst), { recursive: true });
    await fs.rename(src, dst);
    return [from, to];
  });
}

/** POST /api/repos/:name/folder */
export async function createFolder(name, rawFolder) {
  const dir = await repoDir(name);
  const cleanFolder = (rawFolder || "").trim().replace(/^\/+|\/+$/g, "");
  if (!cleanFolder) throw new AppError("INVALID_PATH", "Folder name cannot be empty.");
  const keepPath = validateUploadPath(`${cleanFolder}/.gitkeep`);

  return commitChange(name, dir, `Create folder: ${cleanFolder}`, async () => {
    const files = await headFiles(dir);
    if (files.some((f) => f.path === keepPath)) throw new AppError("PATH_CONFLICT");
    const abs = await insideRepo(dir, keepPath);
    await fs.mkdir(path.dirname(abs), { recursive: true });
    await fs.writeFile(abs, "");
    return [keepPath];
  });
}

/** DELETE /api/repos/:name/folder */
export async function deleteFolder(name, rawFolder) {
  const dir = await repoDir(name);
  const cleanFolder = (rawFolder || "").trim().replace(/^\/+|\/+$/g, "");
  if (!cleanFolder) throw new AppError("INVALID_PATH");
  const prefix = cleanFolder + "/";

  return commitChange(name, dir, `Delete folder: ${cleanFolder}`, async () => {
    const files = await headFiles(dir);
    const inFolder = files.filter((f) => f.path === cleanFolder || f.path.startsWith(prefix));
    if (inFolder.length === 0) throw new AppError("FILE_NOT_FOUND");
    const staged = [];
    for (const f of inFolder) {
      const abs = await insideRepo(dir, f.path);
      await fs.rm(abs, { force: true }).catch(() => null);
      staged.push(f.path);
    }
    const folderAbs = path.resolve(dir, cleanFolder);
    await fs.rm(folderAbs, { recursive: true, force: true }).catch(() => null);
    return staged;
  });
}

/** POST /api/repos/:name/rename-folder */
export async function renameFolder(name, rawFrom, rawTo) {
  const dir = await repoDir(name);
  const from = (rawFrom || "").trim().replace(/^\/+|\/+$/g, "");
  const to = (rawTo || "").trim().replace(/^\/+|\/+$/g, "");
  if (!from || !to || from === to) throw new AppError("INVALID_REQUEST");
  const fromPrefix = from + "/";
  const toPrefix = to + "/";

  return commitChange(name, dir, `Rename folder: ${from} → ${to}`, async () => {
    const files = await headFiles(dir);
    const inFolder = files.filter((f) => f.path.startsWith(fromPrefix));
    if (inFolder.length === 0) throw new AppError("FILE_NOT_FOUND");
    if (files.some((f) => f.path.startsWith(toPrefix))) throw new AppError("PATH_CONFLICT");

    const staged = [];
    for (const f of inFolder) {
      const newPath = toPrefix + f.path.slice(fromPrefix.length);
      const srcAbs = await insideRepo(dir, f.path);
      const dstAbs = await insideRepo(dir, newPath);
      await fs.mkdir(path.dirname(dstAbs), { recursive: true });
      await fs.rename(srcAbs, dstAbs);
      staged.push(f.path, newPath);
    }
    const oldDirAbs = path.resolve(dir, from);
    await fs.rm(oldDirAbs, { recursive: true, force: true }).catch(() => null);
    return staged;
  });
}
