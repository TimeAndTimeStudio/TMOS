// TMGit — /api route table. Routes validate and call services.
import config, { setDataDir } from "./config.js";
import { AppError } from "./errors.js";
import { version } from "./git.js";
import { listRepos, createRepo, getRepo, deleteRepo, withRepoLock, resolveRepoPath, reposRoot } from "./repos.js";
import { uploadRequest } from "./upload.js";
import { logPage, countCommits, revParse, revertToCommit, streamBlob } from "./git.js";
import { listFiles, findFile, deleteFile, renameFile, createFolder, deleteFolder, renameFolder } from "./files.js";
import {
  listReleases,
  getRelease,
  createRelease,
  updateRelease,
  deleteRelease,
  streamReleaseArchive,
  uploadAsset,
  findAsset,
  deleteAsset,
} from "./releases.js";
import fs from "node:fs";
import path from "node:path";
import fsp from "node:fs/promises";

const SHA_RE = /^[0-9a-f]{40}$/;

function intQuery(req, name, { min, max, fallback }) {
  const raw = req.query[name];
  if (raw === undefined) return fallback;
  if (typeof raw !== "string" || !/^\d+$/.test(raw)) {
    throw new AppError("INVALID_REQUEST");
  }
  const n = Number(raw);
  if (n < min || n > max) throw new AppError("INVALID_REQUEST");
  return n;
}

async function repoExists(name) {
  const dir = resolveRepoPath(name);
  return fsp
    .stat(path.join(dir, ".git"))
    .then((st) => st.isDirectory())
    .catch(() => false);
}

// ── handlers ───────────────────────────────────────────────────────────

async function getConfig(_req, res) {
  const v = await version();
  res.json({
    gitVersion: v ? v.text : null,
    limits: {
      maxFileBytes: config.maxFileBytes,
      maxTotalBytes: config.maxTotalBytes,
      maxReleaseAssetBytes: config.maxReleaseAssetBytes,
      maxFiles: config.maxFiles,
      maxMessageLength: config.maxMessageLength,
    },
    repoNamePattern: config.repoNamePattern,
  });
}

async function listReposRoute(_req, res) {
  res.json({ repos: await listRepos() });
}

async function createRepoRoute(req, res) {
  const body = req.body;
  if (!body || typeof body !== "object" || typeof body.name !== "string") {
    throw new AppError("INVALID_REQUEST");
  }
  const result = await createRepo(body.name);
  res.status(201).json(result);
}

async function getRepoRoute(req, res) {
  res.json(await getRepo(req.params.name));
}

async function deleteRepoRoute(req, res) {
  res.json(await deleteRepo(req.params.name));
}

async function getSettingsRoute(_req, res) {
  res.json({
    dataDir: config.dataDir,
    reposRoot: reposRoot(),
    tmpDir: config.tmpDir,
  });
}

async function updateSettingsRoute(req, res) {
  const body = req.body;
  if (!body || typeof body !== "object" || typeof body.dataDir !== "string") {
    throw new AppError("INVALID_REQUEST");
  }
  try {
    const updated = await setDataDir(body.dataDir);
    res.json(updated);
  } catch (err) {
    if (err instanceof AppError) throw err;
    throw new AppError("INVALID_PATH", err?.message || "Cannot use that storage path");
  }
}

async function uploadRoute(req, res) {
  const result = await uploadRequest(req, req.params.name);
  res.status(result.committed ? 201 : 200).json(result);
}

async function commitsRoute(req, res) {
  const name = req.params.name;
  if (!(await repoExists(name))) throw new AppError("REPO_NOT_FOUND");
  const dir = resolveRepoPath(name);
  const limit = intQuery(req, "limit", { min: 1, max: 200, fallback: 50 });
  const skip = intQuery(req, "skip", { min: 0, max: Number.MAX_SAFE_INTEGER, fallback: 0 });

  const head = await revParse(dir, "HEAD");
  if (!head) throw new AppError("REPO_NO_COMMITS");
  const total = await countCommits(dir);
  const commits = await logPage(dir, limit, skip);
  res.json({
    head,
    total,
    limit,
    skip,
    commits: commits.map((c) => ({
      hash: c.hash,
      shortHash: c.shortHash,
      author: c.author,
      date: c.date,
      subject: c.subject,
      isRoot: c.parents.length === 0,
      revertedTo: c.revertedTo,
    })),
  });
}

async function revertRoute(req, res) {
  const body = req.body;
  if (!body || typeof body !== "object" || typeof body.commit !== "string" || !SHA_RE.test(body.commit)) {
    throw new AppError("INVALID_COMMIT");
  }
  const name = req.params.name;
  if (!(await repoExists(name))) throw new AppError("REPO_NOT_FOUND");
  const dir = resolveRepoPath(name);
  const result = await withRepoLock(name, () => revertToCommit(dir, body.commit));
  res.status(201).json(result);
}

function stringField(body, key) {
  if (!body || typeof body !== "object" || typeof body[key] !== "string" || body[key].length === 0) {
    throw new AppError("INVALID_REQUEST");
  }
  return body[key];
}

/** RFC 5987 filename: ASCII fallback plus UTF-8 encoded original. */
function contentDisposition(filename) {
  const ascii = filename.replace(/[^\x20-\x7e]/g, "_").replace(/["\\]/g, "_");
  return `attachment; filename="${ascii}"; filename*=UTF-8''${encodeURIComponent(filename)}`;
}

async function filesRoute(req, res) {
  res.json(await listFiles(req.params.name));
}

async function fileRoute(req, res) {
  const rawPath = req.query.path;
  if (typeof rawPath !== "string" || rawPath.length === 0) throw new AppError("INVALID_REQUEST");
  const target = await findFile(req.params.name, rawPath);

  res.status(200);
  res.setHeader("Content-Type", "application/octet-stream");
  res.setHeader("Content-Disposition", contentDisposition(target.path));
  res.setHeader("Content-Length", String(target.size));
  res.setHeader("Cache-Control", "no-store");
  try {
    await streamBlob(target.dir, target.sha, res);
  } catch (err) {
    // Headers are already on the wire: only the socket can carry the failure.
    if (!res.headersSent) throw err;
    res.destroy();
  }
}

async function deleteFileRoute(req, res) {
  const name = req.params.name;
  res.json(await deleteFile(name, stringField(req.body, "path")));
}

async function renameFileRoute(req, res) {
  const name = req.params.name;
  res.json(await renameFile(name, stringField(req.body, "from"), stringField(req.body, "to")));
}

async function createFolderRoute(req, res) {
  const name = req.params.name;
  res.status(201).json(await createFolder(name, stringField(req.body, "path")));
}

async function deleteFolderRoute(req, res) {
  const name = req.params.name;
  res.json(await deleteFolder(name, stringField(req.body, "path")));
}

async function renameFolderRoute(req, res) {
  const name = req.params.name;
  res.json(await renameFolder(name, stringField(req.body, "from"), stringField(req.body, "to")));
}

async function listReleasesRoute(req, res) {
  res.json(await listReleases(req.params.name));
}

async function createReleaseRoute(req, res) {
  res.status(201).json(await createRelease(req.params.name, req.body));
}

async function getReleaseRoute(req, res) {
  res.json(await getRelease(req.params.name, req.params.tag));
}

async function updateReleaseRoute(req, res) {
  res.json(await updateRelease(req.params.name, req.params.tag, req.body));
}

async function deleteReleaseRoute(req, res) {
  res.json(await deleteRelease(req.params.name, req.params.tag));
}

async function archiveReleaseRoute(req, res) {
  const format = req.query.format === "tar.gz" ? "tar.gz" : "zip";
  await streamReleaseArchive(req.params.name, req.params.tag, format, res);
}

async function uploadAssetRoute(req, res) {
  const result = await uploadAsset(req, req.params.name, req.params.tag);
  res.status(201).json(result);
}

async function getAssetRoute(req, res) {
  const target = await findAsset(req.params.name, req.params.tag, req.params.filename);
  res.status(200);
  res.setHeader("Content-Type", "application/octet-stream");
  res.setHeader("Content-Disposition", contentDisposition(target.filename));
  res.setHeader("Content-Length", String(target.size));
  res.setHeader("Cache-Control", "no-store");
  const stream = fs.createReadStream(target.absPath);
  stream.on("error", (err) => {
    if (!res.headersSent) throw err;
    res.destroy();
  });
  stream.pipe(res);
}

async function deleteAssetRoute(req, res) {
  res.json(await deleteAsset(req.params.name, req.params.tag, req.params.filename));
}

// ── table ──────────────────────────────────────────────────────────────
const ROUTES = [
  { method: "GET", re: /^\/config$/, handle: getConfig },
  { method: "GET", re: /^\/settings$/, handle: getSettingsRoute },
  { method: "PUT", re: /^\/settings$/, handle: updateSettingsRoute },
  { method: "GET", re: /^\/repos$/, handle: listReposRoute },
  { method: "POST", re: /^\/repos$/, handle: createRepoRoute },
  { method: "GET", re: /^\/repos\/([^/]+)$/, handle: getRepoRoute },
  { method: "DELETE", re: /^\/repos\/([^/]+)$/, handle: deleteRepoRoute },
  { method: "POST", re: /^\/repos\/([^/]+)\/uploads$/, handle: uploadRoute },
  { method: "GET", re: /^\/repos\/([^/]+)\/commits$/, handle: commitsRoute },
  { method: "POST", re: /^\/repos\/([^/]+)\/revert$/, handle: revertRoute },
  { method: "GET", re: /^\/repos\/([^/]+)\/files$/, handle: filesRoute },
  { method: "GET", re: /^\/repos\/([^/]+)\/file$/, handle: fileRoute },
  { method: "DELETE", re: /^\/repos\/([^/]+)\/file$/, handle: deleteFileRoute },
  { method: "POST", re: /^\/repos\/([^/]+)\/rename$/, handle: renameFileRoute },
  { method: "POST", re: /^\/repos\/([^/]+)\/folder$/, handle: createFolderRoute },
  { method: "DELETE", re: /^\/repos\/([^/]+)\/folder$/, handle: deleteFolderRoute },
  { method: "POST", re: /^\/repos\/([^/]+)\/rename-folder$/, handle: renameFolderRoute },
  { method: "GET", re: /^\/repos\/([^/]+)\/releases\/([^/]+)\/archive$/, handle: archiveReleaseRoute },
  { method: "GET", re: /^\/repos\/([^/]+)\/releases\/([^/]+)\/assets\/([^/]+)$/, handle: getAssetRoute },
  { method: "DELETE", re: /^\/repos\/([^/]+)\/releases\/([^/]+)\/assets\/([^/]+)$/, handle: deleteAssetRoute },
  { method: "POST", re: /^\/repos\/([^/]+)\/releases\/([^/]+)\/assets$/, handle: uploadAssetRoute },
  { method: "GET", re: /^\/repos\/([^/]+)\/releases\/([^/]+)$/, handle: getReleaseRoute },
  { method: "POST", re: /^\/repos\/([^/]+)\/releases\/([^/]+)$/, handle: updateReleaseRoute },
  { method: "DELETE", re: /^\/repos\/([^/]+)\/releases\/([^/]+)$/, handle: deleteReleaseRoute },
  { method: "GET", re: /^\/repos\/([^/]+)\/releases$/, handle: listReleasesRoute },
  { method: "POST", re: /^\/repos\/([^/]+)\/releases$/, handle: createReleaseRoute },
];

/** Dispatch one /api request: route match → params → handler, else 405/404. */
export async function handleApi(req, res) {
  const p = req.path.slice("/api".length) || "/";
  let pathMatched = false;
  for (const route of ROUTES) {
    const m = p.match(route.re);
    if (!m) continue;
    pathMatched = true;
    if (route.method !== req.method) continue;
    req.params = {};
    if (m[1] !== undefined) {
      try {
        req.params.name = decodeURIComponent(m[1]);
        if (m[2] !== undefined) req.params.tag = decodeURIComponent(m[2]);
        if (m[3] !== undefined) req.params.filename = decodeURIComponent(m[3]);
      } catch {
        throw new AppError("INVALID_REQUEST");
      }
    }
    await route.handle(req, res);
    return;
  }
  if (pathMatched) throw new AppError("METHOD_NOT_ALLOWED");
  throw new AppError("NOT_FOUND");
}

export default handleApi;
