// TMGit — releases service: Git tags + release metadata + source archives + binary assets.
import fs from "node:fs";
import fsp from "node:fs/promises";
import path from "node:path";
import { randomUUID } from "node:crypto";
import config from "./config.js";
import { AppError } from "./errors.js";
import { MultipartParser, multipartBoundary } from "./multipart.js";
import {
  revParse,
  listTags,
  createTag,
  deleteTag,
  streamArchive,
} from "./git.js";
import { resolveRepoPath, withRepoLock } from "./repos.js";
import { stagingRoot, validateUploadPath } from "./upload.js";

const TAG_RE = /^[A-Za-z0-9][A-Za-z0-9._/-]{0,63}$/;

/** Validate Git tag name according to Git ref rules and SPEC requirements. */
export function validateTagName(raw) {
  if (typeof raw !== "string") throw new AppError("INVALID_TAG_NAME");
  const tag = raw.trim();
  if (!tag || tag.length > 64) throw new AppError("INVALID_TAG_NAME");
  if (!TAG_RE.test(tag)) throw new AppError("INVALID_TAG_NAME");
  if (tag.endsWith(".") || tag.endsWith("/") || tag.endsWith(".lock")) {
    throw new AppError("INVALID_TAG_NAME");
  }
  if (tag.includes("..") || tag.includes("//")) {
    throw new AppError("INVALID_TAG_NAME");
  }
  return tag;
}

/** Validate single asset filename. Reuses validateUploadPath guarantees. */
export function validateAssetFilename(raw) {
  if (typeof raw !== "string" || raw.length === 0) {
    throw new AppError("INVALID_PATH");
  }
  if (raw.includes("/") || raw.includes("\\")) {
    throw new AppError("INVALID_PATH");
  }
  return validateUploadPath(raw);
}

function tagToKey(tag) {
  return Buffer.from(tag, "utf8").toString("hex");
}

function repoDirs(repoDir) {
  const root = path.join(repoDir, ".git", "tmgit-releases");
  return {
    metaDir: path.join(root, "meta"),
    assetsDir: path.join(root, "assets"),
  };
}

function metaFilePath(metaDir, tag) {
  return path.join(metaDir, `${tagToKey(tag)}.json`);
}

function tagAssetsDirPath(assetsDir, tag) {
  return path.join(assetsDir, tagToKey(tag));
}

async function readMeta(metaDir, tag) {
  try {
    const data = await fsp.readFile(metaFilePath(metaDir, tag), "utf8");
    return JSON.parse(data);
  } catch {
    return null;
  }
}

async function writeMeta(metaDir, tag, data) {
  await fsp.mkdir(metaDir, { recursive: true });
  await fsp.writeFile(metaFilePath(metaDir, tag), JSON.stringify(data, null, 2), "utf8");
}

/**
 * List all releases for a repository.
 * Merges Git tags with stored metadata; calculates latest release badge.
 */
export async function listReleases(repoName) {
  const repoDir = resolveRepoPath(repoName);
  const exists = await fsp
    .stat(path.join(repoDir, ".git"))
    .then((st) => st.isDirectory())
    .catch(() => false);
  if (!exists) throw new AppError("REPO_NOT_FOUND");

  const { metaDir } = repoDirs(repoDir);
  const tags = await listTags(repoDir);

  const releases = [];
  for (const t of tags) {
    const meta = await readMeta(metaDir, t.name);
    const rel = {
      tag: t.name,
      title: (meta && meta.title) || t.subject || t.name,
      notes: (meta && meta.notes !== undefined) ? meta.notes : t.message,
      commit: (meta && meta.commit) || t.commitSha,
      shortCommit: ((meta && meta.commit) || t.commitSha).slice(0, 7),
      prerelease: meta ? Boolean(meta.prerelease) : /alpha|beta|rc/i.test(t.name),
      createdAt: (meta && meta.createdAt) || t.date,
      updatedAt: (meta && (meta.updatedAt || meta.createdAt)) || t.date,
      assets: meta && Array.isArray(meta.assets) ? meta.assets : [],
      isLatest: false,
    };
    releases.push(rel);
  }

  // Mark latest release: newest non-prerelease, or newest release if all are prereleases.
  let latestIndex = releases.findIndex((r) => !r.prerelease);
  if (latestIndex === -1 && releases.length > 0) {
    latestIndex = 0;
  }
  if (latestIndex >= 0) {
    releases[latestIndex].isLatest = true;
  }

  return { releases };
}

/** Get a single release by tag name. */
export async function getRelease(repoName, rawTag) {
  const tag = validateTagName(rawTag);
  const { releases } = await listReleases(repoName);
  const release = releases.find((r) => r.tag === tag);
  if (!release) throw new AppError("RELEASE_NOT_FOUND");
  return { release };
}

/** Create a new Git Tag and store its Release metadata. */
export async function createRelease(repoName, body) {
  if (!body || typeof body !== "object") throw new AppError("INVALID_REQUEST");
  const tag = validateTagName(body.tag);
  const title = typeof body.title === "string" && body.title.trim() ? body.title.trim() : tag;
  const notes = typeof body.notes === "string" ? body.notes : "";
  const prerelease = Boolean(body.prerelease);
  const targetCommit = typeof body.targetCommit === "string" && body.targetCommit.trim()
    ? body.targetCommit.trim()
    : null;

  return withRepoLock(repoName, async () => {
    const repoDir = resolveRepoPath(repoName);
    const existing = await revParse(repoDir, `refs/tags/${tag}`).catch(() => null);
    if (existing) throw new AppError("TAG_EXISTS");

    let commitSha;
    if (targetCommit) {
      commitSha = await revParse(repoDir, targetCommit).catch(() => null);
      if (!commitSha) throw new AppError("INVALID_COMMIT");
    } else {
      commitSha = await revParse(repoDir, "HEAD").catch(() => null);
      if (!commitSha) throw new AppError("REPO_NO_COMMITS");
    }

    const tagMessage = `${title}\n\n${notes}`.trim();
    await createTag(repoDir, tag, commitSha, tagMessage);

    const now = new Date().toISOString();
    const { metaDir } = repoDirs(repoDir);
    const releaseData = {
      tag,
      title,
      notes,
      commit: commitSha,
      shortCommit: commitSha.slice(0, 7),
      prerelease,
      createdAt: now,
      updatedAt: now,
      assets: [],
    };
    await writeMeta(metaDir, tag, releaseData);

    return { release: releaseData };
  });
}

/** Update release metadata (title, notes, prerelease flag). */
export async function updateRelease(repoName, rawTag, body) {
  if (!body || typeof body !== "object") throw new AppError("INVALID_REQUEST");
  const tag = validateTagName(rawTag);

  return withRepoLock(repoName, async () => {
    const repoDir = resolveRepoPath(repoName);
    const commitSha = await revParse(repoDir, `refs/tags/${tag}`).catch(() => null);
    if (!commitSha) throw new AppError("RELEASE_NOT_FOUND");

    const { metaDir } = repoDirs(repoDir);
    const existing = (await readMeta(metaDir, tag)) || {
      tag,
      title: tag,
      notes: "",
      commit: commitSha,
      shortCommit: commitSha.slice(0, 7),
      prerelease: false,
      createdAt: new Date().toISOString(),
      assets: [],
    };

    if (typeof body.title === "string" && body.title.trim()) {
      existing.title = body.title.trim();
    }
    if (typeof body.notes === "string") {
      existing.notes = body.notes;
    }
    if (body.prerelease !== undefined) {
      existing.prerelease = Boolean(body.prerelease);
    }
    existing.updatedAt = new Date().toISOString();

    await writeMeta(metaDir, tag, existing);
    return { release: existing };
  });
}

/** Delete a release: delete Git tag, metadata JSON, and all associated assets. */
export async function deleteRelease(repoName, rawTag) {
  const tag = validateTagName(rawTag);

  return withRepoLock(repoName, async () => {
    const repoDir = resolveRepoPath(repoName);
    const commitSha = await revParse(repoDir, `refs/tags/${tag}`).catch(() => null);
    if (!commitSha) throw new AppError("RELEASE_NOT_FOUND");

    await deleteTag(repoDir, tag);

    const { metaDir, assetsDir } = repoDirs(repoDir);
    await fsp.rm(metaFilePath(metaDir, tag), { force: true }).catch(() => {});
    await fsp.rm(tagAssetsDirPath(assetsDir, tag), { recursive: true, force: true }).catch(() => {});

    return { deleted: true, tag };
  });
}

/** Stream a Git source code archive (.zip or .tar.gz) for a release. */
export async function streamReleaseArchive(repoName, rawTag, format, res) {
  if (format !== "zip" && format !== "tar.gz") {
    throw new AppError("INVALID_REQUEST");
  }
  const tag = validateTagName(rawTag);
  const repoDir = resolveRepoPath(repoName);
  const commitSha = await revParse(repoDir, `refs/tags/${tag}^{commit}`).catch(() => null);
  if (!commitSha) throw new AppError("RELEASE_NOT_FOUND");

  const ext = format === "tar.gz" ? "tar.gz" : "zip";
  const mime = format === "tar.gz" ? "application/gzip" : "application/zip";
  const filename = `${repoName}-${tag}.${ext}`;
  const ascii = filename.replace(/[^\x20-\x7e]/g, "_").replace(/["\\]/g, "_");

  res.status(200);
  res.setHeader("Content-Type", mime);
  res.setHeader(
    "Content-Disposition",
    `attachment; filename="${ascii}"; filename*=UTF-8''${encodeURIComponent(filename)}`,
  );
  res.setHeader("Cache-Control", "no-store");

  try {
    await streamArchive(repoDir, `refs/tags/${tag}`, format, `${repoName}-${tag}`, res);
  } catch (err) {
    if (!res.headersSent) throw err;
    res.destroy();
  }
}

/** Stream receive an uploaded asset file for a release. */
export async function uploadAsset(req, repoName, rawTag) {
  const tag = validateTagName(rawTag);
  const boundary = multipartBoundary(req.headers["content-type"]);
  if (boundary.kind !== "ok") {
    throw new AppError(boundary.kind === "not-multipart" ? "UNSUPPORTED_MEDIA_TYPE" : "INVALID_REQUEST");
  }

  const stagingDir = path.join(stagingRoot(), randomUUID());
  await fsp.mkdir(stagingDir, { recursive: true });

  let fileInfo = null;
  try {
    fileInfo = await new Promise((resolve, reject) => {
      let settled = false;
      let fatal = null;
      let targetFile = null;
      let activeStream = null;
      let bytes = 0;
      let paused = false;

      const fail = (err) => {
        if (settled) return;
        settled = true;
        parser.stop();
        if (activeStream) activeStream.destroy();
        req.destroy();
        reject(err);
      };

      const parser = new MultipartParser(
        boundary.boundary,
        { files: 1, fields: 5, parts: 6 },
        {
          onError: (err) => fail(err),
          onField: () => {},
          onFileStart: (_name, filename) => {
            if (fatal) return null;
            if (!filename) {
              fail(new AppError("NO_FILES"));
              return null;
            }
            let validName;
            try {
              validName = validateAssetFilename(path.basename(filename));
            } catch (err) {
              fail(err);
              return null;
            }
            const outPath = path.join(stagingDir, "asset.tmp");
            activeStream = fs.createWriteStream(outPath, { flags: "wx" });
            activeStream.on("error", (err) => fail(err));
            targetFile = { filename: validName, outPath };
            return targetFile;
          },
          onFileData: (_sink, chunk) => {
            bytes += chunk.length;
            if (bytes > config.maxReleaseAssetBytes) {
              fail(new AppError("FILE_TOO_LARGE"));
              return;
            }
            if (activeStream) {
              const ready = activeStream.write(chunk);
              if (!ready && !paused) {
                paused = true;
                req.pause();
                activeStream.once("drain", () => {
                  paused = false;
                  if (!settled) req.resume();
                });
              }
            }
          },
          onFileEnd: () => {
            if (activeStream) {
              activeStream.end();
            }
          },
        },
      );

      req.on("data", (chunk) => parser.feed(chunk));
      req.on("error", (err) => fail(err));
      req.on("end", async () => {
        if (settled) return;
        if (!parser.finish() || !targetFile) {
          fail(fatal || new AppError("NO_FILES"));
          return;
        }
        if (activeStream) {
          activeStream.once("finish", () => {
            if (settled) return;
            settled = true;
            resolve({ filename: targetFile.filename, tempPath: targetFile.outPath, size: bytes });
          });
        } else {
          fail(new AppError("NO_FILES"));
        }
      });
    });

    return await withRepoLock(repoName, async () => {
      const repoDir = resolveRepoPath(repoName);
      const commitSha = await revParse(repoDir, `refs/tags/${tag}`).catch(() => null);
      if (!commitSha) throw new AppError("RELEASE_NOT_FOUND");

      const { metaDir, assetsDir } = repoDirs(repoDir);
      const meta = (await readMeta(metaDir, tag)) || {
        tag,
        title: tag,
        notes: "",
        commit: commitSha,
        shortCommit: commitSha.slice(0, 7),
        prerelease: false,
        createdAt: new Date().toISOString(),
        assets: [],
      };

      if (!Array.isArray(meta.assets)) meta.assets = [];
      if (meta.assets.some((a) => a.name.toLowerCase() === fileInfo.filename.toLowerCase())) {
        throw new AppError("ASSET_EXISTS");
      }

      const tagDir = tagAssetsDirPath(assetsDir, tag);
      await fsp.mkdir(tagDir, { recursive: true });
      const finalPath = path.join(tagDir, fileInfo.filename);

      try {
        await fsp.rename(fileInfo.tempPath, finalPath);
      } catch (err) {
        if (err.code === "EXDEV") {
          await fsp.copyFile(fileInfo.tempPath, finalPath);
          await fsp.unlink(fileInfo.tempPath);
        } else {
          throw err;
        }
      }

      const assetRecord = {
        name: fileInfo.filename,
        size: fileInfo.size,
        uploadedAt: new Date().toISOString(),
      };
      meta.assets.push(assetRecord);
      meta.updatedAt = new Date().toISOString();
      await writeMeta(metaDir, tag, meta);

      return { asset: assetRecord };
    });
  } finally {
    await fsp.rm(stagingDir, { recursive: true, force: true }).catch(() => {});
  }
}

/** Locate an asset file for download. */
export async function findAsset(repoName, rawTag, rawFilename) {
  const tag = validateTagName(rawTag);
  const filename = validateAssetFilename(rawFilename);
  const repoDir = resolveRepoPath(repoName);
  const commitSha = await revParse(repoDir, `refs/tags/${tag}`).catch(() => null);
  if (!commitSha) throw new AppError("RELEASE_NOT_FOUND");

  const { assetsDir } = repoDirs(repoDir);
  const absPath = path.join(tagAssetsDirPath(assetsDir, tag), filename);

  let st;
  try {
    st = await fsp.stat(absPath);
    if (!st.isFile()) throw new Error();
  } catch {
    throw new AppError("ASSET_NOT_FOUND");
  }

  return { absPath, size: st.size, filename };
}

/** Delete an asset file from a release. */
export async function deleteAsset(repoName, rawTag, rawFilename) {
  const tag = validateTagName(rawTag);
  const filename = validateAssetFilename(rawFilename);

  return withRepoLock(repoName, async () => {
    const repoDir = resolveRepoPath(repoName);
    const commitSha = await revParse(repoDir, `refs/tags/${tag}`).catch(() => null);
    if (!commitSha) throw new AppError("RELEASE_NOT_FOUND");

    const { metaDir, assetsDir } = repoDirs(repoDir);
    const meta = await readMeta(metaDir, tag);
    if (!meta || !Array.isArray(meta.assets)) throw new AppError("ASSET_NOT_FOUND");

    const idx = meta.assets.findIndex((a) => a.name === filename);
    if (idx === -1) throw new AppError("ASSET_NOT_FOUND");

    const absPath = path.join(tagAssetsDirPath(assetsDir, tag), filename);
    await fsp.rm(absPath, { force: true }).catch(() => {});

    meta.assets.splice(idx, 1);
    meta.updatedAt = new Date().toISOString();
    await writeMeta(metaDir, tag, meta);

    return { deleted: true, filename };
  });
}
