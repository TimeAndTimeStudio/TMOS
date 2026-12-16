// TMSystem — API Routes
// Date: 2026-11-16

import http from 'node:http';
import fs from 'node:fs/promises';
import { createReadStream } from 'node:fs';
import path from 'node:path';
import { sendJson, AppError } from './errors.js';
import { resolveSafe, listDir, renameEntry, deleteEntry, createFile, createDirectory, getFileContent, saveFileContent } from './files.js';
import { listFirewall, addFirewallPort, removeFirewallRule } from './firewall.js';
import { getSystemSettings, scheduleShutdown, cancelShutdown, syncBangkokTime } from './settings.js';
import { listDisks, runDiskAction } from './disks.js';
import { getClientIp } from './audit.js';
import { readJson } from './router.js';

let tmtHealthCache = {
  available: false,
  timestamp: 0,
};

async function checkTmtHealth(tmtUrl) {
  const now = Date.now();
  if (now - tmtHealthCache.timestamp < 10000) {
    return tmtHealthCache.available;
  }

  return new Promise((resolve) => {
    let resolved = false;
    try {
      const url = new URL('/api/health', tmtUrl);
      const req = http.get(url, { timeout: 2000 }, (res) => {
        if (!resolved) {
          resolved = true;
          const available = res.statusCode >= 200 && res.statusCode < 300;
          tmtHealthCache = { available, timestamp: Date.now() };
          resolve(available);
        }
      });

      req.on('error', () => {
        if (!resolved) {
          resolved = true;
          tmtHealthCache = { available: false, timestamp: Date.now() };
          resolve(false);
        }
      });

      req.on('timeout', () => {
        req.destroy();
        if (!resolved) {
          resolved = true;
          tmtHealthCache = { available: false, timestamp: Date.now() };
          resolve(false);
        }
      });
    } catch {
      resolve(false);
    }
  });
}

export function registerRoutes(router, context) {
  const { config, audit, uploadManager, tmuxAvailable = true } = context;

  // GET /api/config
  router.get('/api/config', async (req, res) => {
    const tmtAvailable = await checkTmtHealth(config.tmtUrl);

    sendJson(res, 200, {
      host: config.systemHostName,
      tmuxAvailable,
      tmtAvailable,
      limits: {
        maxFileBytes: config.limits.maxFileBytes,
        maxTotalBytes: config.limits.maxTotalBytes,
        maxFiles: config.limits.maxFiles,
      },
    });
  });

  // GET /api/files?path=<dir>
  router.get('/api/files', async (req, res) => {
    const dirPath = req.query.path || '';
    const result = await listDir(config.filesRoot, dirPath);
    sendJson(res, 200, result);
  });

  // POST /api/uploads
  router.post('/api/uploads', async (req, res) => {
    const body = await readJson(req);
    const targetPath = body.path || '';
    const session = await uploadManager.createSession(targetPath);
    sendJson(res, 201, session);
  });

  // PUT /api/uploads/:id/files?path=<rel>
  router.put('/api/uploads/:id/files', async (req, res, params) => {
    const sessionId = params.id;
    const relFilePath = req.query.path;
    if (!relFilePath) {
      throw new AppError(400, 'INVALID_PATH', 'Query parameter "path" is required');
    }

    await uploadManager.putFile(sessionId, relFilePath, req);
    res.writeHead(204);
    res.end();
  });

  // POST /api/uploads/:id/commit?overwrite=0|1
  router.post('/api/uploads/:id/commit', async (req, res, params) => {
    const sessionId = params.id;
    const overwrite = req.query.overwrite === '1';
    const ip = getClientIp(req, config.trustProxy);

    const result = await uploadManager.commitSession(sessionId, overwrite, audit, ip);
    sendJson(res, 201, result);
  });

  // DELETE /api/uploads/:id
  router.delete('/api/uploads/:id', async (req, res, params) => {
    const sessionId = params.id;
    await uploadManager.cancelSession(sessionId);
    res.writeHead(204);
    res.end();
  });

  // POST /api/files/rename
  router.post('/api/files/rename', async (req, res) => {
    const body = await readJson(req);
    const userPath = body.path;
    const newName = body.newName;
    const ip = getClientIp(req, config.trustProxy);

    const result = await renameEntry(config.filesRoot, userPath, newName, audit, ip);
    sendJson(res, 200, result);
  });

  // DELETE /api/files?path=<entry>
  router.delete('/api/files', async (req, res) => {
    const userPath = req.query.path;
    const ip = getClientIp(req, config.trustProxy);

    const result = await deleteEntry(config.filesRoot, userPath, audit, ip);
    sendJson(res, 200, result);
  });

  // POST /api/files/create (Custom file input & creation)
  router.post('/api/files/create', async (req, res) => {
    const body = await readJson(req, 1024 * 1024);
    const userPath = body.path;
    const content = body.content || '';
    const ip = getClientIp(req, config.trustProxy);

    const result = await createFile(config.filesRoot, userPath, content, audit, ip);
    sendJson(res, 201, result);
  });

  // POST /api/files/mkdir
  router.post('/api/files/mkdir', async (req, res) => {
    const body = await readJson(req);
    const userPath = body.path;
    const ip = getClientIp(req, config.trustProxy);

    const result = await createDirectory(config.filesRoot, userPath, audit, ip);
    sendJson(res, 201, result);
  });

  // GET /api/files/content?path=...
  router.get('/api/files/content', async (req, res) => {
    const userPath = req.query.path || '';
    const result = await getFileContent(config.filesRoot, userPath);
    sendJson(res, 200, result);
  });

  // POST /api/files/save
  router.post('/api/files/save', async (req, res) => {
    const body = await readJson(req, 5 * 1024 * 1024);
    const userPath = body.path;
    const content = body.content || '';
    const ip = getClientIp(req, config.trustProxy);

    const result = await saveFileContent(config.filesRoot, userPath, content, audit, ip);
    sendJson(res, 200, result);
  });

  // GET /api/files/download?path=...
  router.get('/api/files/download', async (req, res) => {
    const userPath = req.query.path || '';
    const { absPath } = await resolveSafe(config.filesRoot, userPath);

    let stat;
    try {
      stat = await fs.stat(absPath);
    } catch (err) {
      if (err.code === 'ENOENT') throw new AppError(404, 'NOT_FOUND', 'File not found');
      if (err.code === 'EACCES') throw new AppError(403, 'PERMISSION_DENIED', 'Permission denied');
      throw err;
    }

    if (!stat.isFile()) {
      throw new AppError(400, 'NOT_A_FILE', 'Only files can be downloaded');
    }

    const filename = path.basename(absPath);

    res.writeHead(200, {
      'Content-Type': 'application/octet-stream',
      'Content-Length': stat.size,
      'Content-Disposition': `attachment; filename="${encodeURIComponent(filename)}"`,
      'Cache-Control': 'no-cache',
    });

    const { createReadStream } = await import('node:fs');
    const stream = createReadStream(absPath);
    req.on('close', () => {
      stream.destroy();
    });
    stream.on('error', () => {
      if (!res.headersSent) {
        res.writeHead(500);
      }
      res.end();
    });
    stream.pipe(res);
  });

  // Startup commands routes
  const { startupManager } = context;

  // GET /api/startup
  router.get('/api/startup', async (req, res) => {
    if (!startupManager) {
      sendJson(res, 200, { entries: [] });
      return;
    }
    const result = await startupManager.listEntries();
    sendJson(res, 200, result);
  });

  // POST /api/startup
  router.post('/api/startup', async (req, res) => {
    const body = await readJson(req);
    const ip = getClientIp(req, config.trustProxy);
    const result = await startupManager.addEntry(body, audit, ip);
    sendJson(res, 201, result);
  });

  // PATCH /api/startup/:id
  router.patch('/api/startup/:id', async (req, res, params) => {
    const body = await readJson(req);
    const ip = getClientIp(req, config.trustProxy);
    const result = await startupManager.updateEntry(params.id, body, audit, ip);
    sendJson(res, 200, result);
  });

  // DELETE /api/startup/:id
  router.delete('/api/startup/:id', async (req, res, params) => {
    const ip = getClientIp(req, config.trustProxy);
    const result = await startupManager.deleteEntry(params.id, audit, ip);
    sendJson(res, 200, result);
  });

  // POST /api/startup/:id/run
  router.post('/api/startup/:id/run', async (req, res, params) => {
    const ip = getClientIp(req, config.trustProxy);
    const result = await startupManager.runEntry(params.id, audit, ip);
    sendJson(res, 201, result);
  });

  // POST /api/startup/:id/stop
  router.post('/api/startup/:id/stop', async (req, res, params) => {
    const ip = getClientIp(req, config.trustProxy);
    const result = await startupManager.stopEntry(params.id, audit, ip);
    sendJson(res, 200, result);
  });

  // GET /api/startup/:id/output
  router.get('/api/startup/:id/output', async (req, res, params) => {
    const result = await startupManager.getOutput(params.id);
    sendJson(res, 200, result);
  });

  // Firewall routes (firewalld public zone)
  router.get('/api/firewall', async (req, res) => {
    const result = await listFirewall();
    sendJson(res, 200, result);
  });

  router.post('/api/firewall/ports', async (req, res) => {
    const body = await readJson(req);
    const result = await addFirewallPort(body);
    sendJson(res, 201, result);
  });

  router.delete('/api/firewall/rules', async (req, res) => {
    const body = await readJson(req);
    const result = await removeFirewallRule(body);
    sendJson(res, 200, result);
  });

  // System Settings routes (Scheduled Shutdown & UTC+7 Asia/Bangkok Time Sync)
  router.get('/api/settings/system', async (req, res) => {
    const result = await getSystemSettings();
    sendJson(res, 200, result);
  });

  router.post('/api/settings/shutdown', async (req, res) => {
    const body = await readJson(req);
    const result = await scheduleShutdown(body);
    sendJson(res, 200, result);
  });

  // Disks routes (non-system disks only)
  router.get('/api/disks', async (req, res) => {
    const result = await listDisks(config.dataDir);
    sendJson(res, 200, result);
  });

  router.post('/api/disks/action', async (req, res) => {
    const body = await readJson(req);
    const result = await runDiskAction(body, config);
    sendJson(res, 200, result);
  });

  router.delete('/api/settings/shutdown', async (req, res) => {
    const result = await cancelShutdown();
    sendJson(res, 200, result);
  });

  router.post('/api/settings/time/sync', async (req, res) => {
    const result = await syncBangkokTime();
    sendJson(res, 200, result);
  });
}
