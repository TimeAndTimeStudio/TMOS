// TMSystem — Streaming Raw Upload Manager
// Date: 2026-11-16

import crypto from 'node:crypto';
import fs from 'node:fs/promises';
import { createWriteStream } from 'node:fs';
import path from 'node:path';
import { AppError } from './errors.js';
import { validateRelativePath, resolveSafe } from './files.js';

async function safeMoveFile(src, dst) {
  try {
    await fs.rename(src, dst);
  } catch (err) {
    if (err.code === 'EXDEV') {
      await fs.copyFile(src, dst);
      await fs.unlink(src);
    } else {
      throw err;
    }
  }
}

export class UploadManager {
  constructor(config) {
    this.config = config;
    this.sessions = new Map();

    // Start idle sweeper (every minute)
    this.sweeperInterval = setInterval(() => {
      this.sweepIdleSessions();
    }, 60 * 1000);
    if (this.sweeperInterval.unref) {
      this.sweeperInterval.unref();
    }
  }

  async sweepIdleSessions() {
    const now = Date.now();
    for (const [id, session] of this.sessions.entries()) {
      if (now > session.expiresAt && !session.busy) {
        this.sessions.delete(id);
        try {
          await fs.rm(session.stagingDir, { recursive: true, force: true });
        } catch {}
      }
    }
  }

  getSession(id) {
    const session = this.sessions.get(id);
    if (!session) {
      throw new AppError(404, 'UPLOAD_NOT_FOUND', 'Upload session not found or expired');
    }
    if (Date.now() > session.expiresAt && !session.busy) {
      this.cancelSession(id);
      throw new AppError(404, 'UPLOAD_NOT_FOUND', 'Upload session expired');
    }
    return session;
  }

  async createSession(targetRel) {
    if (this.sessions.size >= 5) {
      throw new AppError(409, 'TOO_MANY_UPLOADS', 'Maximum concurrent upload sessions (5) reached');
    }

    const { relPath, absPath } = await resolveSafe(this.config.filesRoot, targetRel);

    const st = await fs.stat(absPath).catch((err) => {
      if (err.code === 'ENOENT') throw new AppError(404, 'NOT_FOUND', 'Target directory not found');
      throw err;
    });

    if (!st.isDirectory()) {
      throw new AppError(400, 'NOT_A_DIRECTORY', 'Target path is not a directory');
    }

    const id = crypto.randomBytes(12).toString('hex');
    const stagingDir = path.join(this.config.dataDir, '.tmsystem-tmp', id);
    await fs.mkdir(stagingDir, { recursive: true, mode: 0o700 });

    const session = {
      id,
      targetRel: relPath,
      targetAbs: absPath,
      stagingDir,
      files: new Map(), // relFilePath -> { stagingFile, size }
      totalBytes: 0,
      fileCount: 0,
      busy: false,
      createdAt: Date.now(),
      expiresAt: Date.now() + this.config.uploadTtlMin * 60 * 1000,
    };

    this.sessions.set(id, session);
    return {
      id,
      expiresInSec: this.config.uploadTtlMin * 60,
    };
  }

  async putFile(id, relFilePath, req) {
    const session = this.getSession(id);
    if (session.busy) {
      throw new AppError(409, 'UPLOAD_BUSY', 'Upload session is currently committing');
    }

    const clHeader = req.headers['content-length'];
    if (!clHeader) {
      throw new AppError(411, 'LENGTH_REQUIRED', 'Content-Length header is required');
    }

    const contentLength = parseInt(clHeader, 10);
    if (isNaN(contentLength) || contentLength < 0) {
      throw new AppError(400, 'INVALID_REQUEST', 'Invalid Content-Length header');
    }

    const cleanFileRel = validateRelativePath(relFilePath);
    if (!cleanFileRel) {
      throw new AppError(400, 'INVALID_PATH', 'File path cannot be empty');
    }

    if (session.files.has(cleanFileRel)) {
      throw new AppError(409, 'DUPLICATE_PATH', `File '${cleanFileRel}' is already in this upload session`);
    }

    const limits = this.config.limits;
    if (contentLength > limits.maxFileBytes) {
      throw new AppError(413, 'FILE_TOO_LARGE', `File exceeds maximum limit of ${limits.maxFileBytes} bytes`);
    }
    if (session.totalBytes + contentLength > limits.maxTotalBytes) {
      throw new AppError(413, 'UPLOAD_TOO_LARGE', `Upload exceeds total session limit of ${limits.maxTotalBytes} bytes`);
    }
    if (session.files.size + 1 > limits.maxFiles) {
      throw new AppError(413, 'TOO_MANY_FILES', `Upload exceeds limit of ${limits.maxFiles} files`);
    }

    // Reserve limits
    session.totalBytes += contentLength;
    session.fileCount += 1;
    const stagingFile = path.join(session.stagingDir, `part_${session.fileCount}`);

    let receivedBytes = 0;
    let streamFailed = false;

    const cleanupStaging = async () => {
      session.totalBytes -= contentLength;
      try {
        await fs.rm(stagingFile, { force: true });
      } catch {}
    };

    return new Promise((resolve, reject) => {
      const outStream = createWriteStream(stagingFile, { flags: 'wx', mode: 0o600 });

      outStream.on('error', async (err) => {
        streamFailed = true;
        await cleanupStaging();
        reject(err);
      });

      req.on('data', (chunk) => {
        receivedBytes += chunk.length;
        if (receivedBytes > contentLength || receivedBytes > limits.maxFileBytes) {
          streamFailed = true;
          req.destroy();
          outStream.destroy();
          cleanupStaging().then(() => {
            reject(new AppError(413, 'FILE_TOO_LARGE', 'File size exceeded limit during transfer'));
          });
          return;
        }
        outStream.write(chunk);
      });

      req.on('aborted', async () => {
        streamFailed = true;
        outStream.destroy();
        await cleanupStaging();
        reject(new AppError(400, 'INVALID_REQUEST', 'Client connection aborted mid-stream'));
      });

      req.on('error', async (err) => {
        streamFailed = true;
        outStream.destroy();
        await cleanupStaging();
        reject(err);
      });

      req.on('end', () => {
        outStream.end();
      });

      outStream.on('finish', async () => {
        if (streamFailed) return;

        if (receivedBytes !== contentLength) {
          await cleanupStaging();
          reject(new AppError(400, 'INVALID_REQUEST', `Received bytes (${receivedBytes}) do not match Content-Length (${contentLength})`));
          return;
        }

        session.files.set(cleanFileRel, {
          stagingFile,
          size: contentLength,
        });
        session.expiresAt = Date.now() + this.config.uploadTtlMin * 60 * 1000;
        resolve();
      });
    });
  }

  async commitSession(id, overwrite = false, audit = null, ip = '') {
    const session = this.getSession(id);
    if (session.busy) {
      throw new AppError(409, 'UPLOAD_BUSY', 'Upload session is already committing');
    }

    if (session.files.size === 0) {
      throw new AppError(400, 'NO_FILES', 'No files in upload session to commit');
    }

    session.busy = true;

    try {
      const targetAbs = session.targetAbs;

      // Step 1: Pre-validation & conflict detection
      const conflicts = [];
      for (const relFile of session.files.keys()) {
        const dest = path.join(targetAbs, relFile);

        // Check if destination path escapes target directory
        const allowedPrefix = targetAbs.endsWith(path.sep) ? targetAbs : targetAbs + path.sep;
        if (!dest.startsWith(allowedPrefix)) {
          throw new AppError(400, 'INVALID_PATH', 'File path escapes upload directory');
        }

        // Check each parent segment along path
        let checkDir = path.dirname(dest);
        while (checkDir.length > targetAbs.length) {
          try {
            const st = await fs.lstat(checkDir);
            if (!st.isDirectory()) {
              throw new AppError(409, 'PATH_CONFLICT', `Path component '${checkDir}' exists and is not a directory`);
            }
          } catch (err) {
            if (err.code !== 'ENOENT') throw err;
          }
          checkDir = path.dirname(checkDir);
        }

        // Check destination file existence
        try {
          const destStat = await fs.lstat(dest);
          if (destStat.isDirectory()) {
            throw new AppError(409, 'PATH_CONFLICT', `Target path '${relFile}' exists as a directory`);
          }
          conflicts.push(relFile);
        } catch (err) {
          if (err.code !== 'ENOENT') throw err;
        }
      }

      // Step 2: Conflict check
      if (conflicts.length > 0 && !overwrite) {
        session.busy = false; // Keep session open so client can prompt user and retry with overwrite=1
        throw new AppError(409, 'EXISTS', `${conflicts.length} files already exist.`, {
          conflicts,
          total: conflicts.length,
        });
      }

      // Step 3: Backup existing files
      const backupDir = path.join(session.stagingDir, 'backup');
      await fs.mkdir(backupDir, { recursive: true, mode: 0o700 });
      const backedUp = [];

      for (const relFile of conflicts) {
        const dest = path.join(targetAbs, relFile);
        const backupDest = path.join(backupDir, crypto.randomBytes(8).toString('hex'));
        await safeMoveFile(dest, backupDest);
        backedUp.push({ dest, backupDest });
      }

      // Step 4: Apply staged files
      const placed = [];
      try {
        for (const [relFile, fileInfo] of session.files.entries()) {
          const dest = path.join(targetAbs, relFile);
          await fs.mkdir(path.dirname(dest), { recursive: true });
          await safeMoveFile(fileInfo.stagingFile, dest);
          placed.push(dest);
        }
      } catch (applyErr) {
        // Rollback
        try {
          for (const p of placed) {
            await fs.rm(p, { force: true });
          }
          for (const b of backedUp) {
            await safeMoveFile(b.backupDest, b.dest);
          }
        } catch (rbErr) {
          if (audit) {
            audit.log({ ip, action: 'upload', target: session.targetRel, result: 'rollback_failed', extra: { error: rbErr.message } });
          }
          throw new AppError(500, 'ROLLBACK_FAILED', `Upload failed and rollback could not restore files: ${rbErr.message}`);
        }
        throw new AppError(500, 'UPLOAD_FAILED', `Upload commit failed: ${applyErr.message}`);
      }

      // Step 5: Cleanup & Audit
      const totalFiles = session.files.size;
      const overwrittenCount = conflicts.length;
      const createdCount = totalFiles - overwrittenCount;

      this.sessions.delete(id);
      await fs.rm(session.stagingDir, { recursive: true, force: true });

      if (audit) {
        audit.log({
          ip,
          action: 'upload',
          target: session.targetRel,
          result: 'ok',
          extra: { files: totalFiles, created: createdCount, overwritten: overwrittenCount },
        });
      }

      return {
        files: totalFiles,
        created: createdCount,
        overwritten: overwrittenCount,
      };
    } catch (err) {
      if (err.code === 'EXISTS' || err.code === 'PATH_CONFLICT') {
        throw err;
      }
      // On fatal failures, wipe session
      this.sessions.delete(id);
      await fs.rm(session.stagingDir, { recursive: true, force: true }).catch(() => {});
      throw err;
    }
  }

  async cancelSession(id) {
    const session = this.sessions.get(id);
    if (session) {
      this.sessions.delete(id);
      try {
        await fs.rm(session.stagingDir, { recursive: true, force: true });
      } catch {}
    }
  }
}
