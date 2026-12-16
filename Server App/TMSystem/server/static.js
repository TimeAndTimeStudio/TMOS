// TMSystem — Static File Server (Two Jailed Roots)
// Date: 2026-11-16

import fs from 'node:fs/promises';
import { createReadStream } from 'node:fs';
import path from 'node:path';
import { AppError } from './errors.js';

const MIME_TYPES = {
  '.html': 'text/html; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.js': 'application/javascript; charset=utf-8',
  '.mjs': 'application/javascript; charset=utf-8',
  '.svg': 'image/svg+xml',
  '.woff2': 'font/woff2',
  '.ttf': 'font/ttf',
  '.png': 'image/png',
  '.ico': 'image/x-icon',
  '.json': 'application/json; charset=utf-8',
};

function sanitizePath(rawUrlPath) {
  let decoded;
  try {
    decoded = decodeURIComponent(rawUrlPath);
  } catch {
    return null;
  }

  if (decoded.includes('\0') || decoded.includes('\\')) {
    return null;
  }

  const segments = decoded.split('/');
  for (const seg of segments) {
    if (seg === '..') {
      return null;
    }
  }

  return decoded.replace(/^\/+/, '');
}

function resolveInRoot(rootDir, relativePath) {
  const resolvedRoot = path.resolve(rootDir);
  const resolvedTarget = path.resolve(resolvedRoot, relativePath);
  if (resolvedTarget === resolvedRoot || resolvedTarget.startsWith(resolvedRoot + path.sep)) {
    return resolvedTarget;
  }
  return null;
}

export function createStaticServer(primaryRoot, secondaryRoot) {
  const realPrimary = path.resolve(primaryRoot);
  const realSecondary = path.resolve(secondaryRoot);

  return async function serveStatic(req, res) {
    const method = req.method.toUpperCase();
    if (method !== 'GET' && method !== 'HEAD') {
      return false;
    }

    const rawPath = req.url.split('?')[0];
    const cleanRel = sanitizePath(rawPath);
    if (cleanRel === null) {
      throw new AppError(400, 'INVALID_PATH', 'Invalid path');
    }

    const parsedUrl = new URL(req.url, 'http://localhost');
    const pathname = parsedUrl.pathname;

    // Special routing for terminal
    if (pathname === '/terminal' || pathname === '/terminal/') {
      const terminalIndex = path.join(realSecondary, 'index.html');
      return await sendFile(res, terminalIndex, method);
    }

    const targetRel = cleanRel === '' ? 'index.html' : cleanRel;

    // Check primary root first
    const primaryCandidate = resolveInRoot(realPrimary, targetRel);
    if (!primaryCandidate) {
      throw new AppError(400, 'INVALID_PATH', 'Path traversal attempt');
    }

    let stats = null;
    try {
      stats = await fs.stat(primaryCandidate);
      if (stats.isFile()) {
        return await sendFile(res, primaryCandidate, method);
      }
    } catch {
      // Not in primary root, try secondary root
    }

    // Check secondary root
    const secondaryCandidate = resolveInRoot(realSecondary, targetRel);
    if (!secondaryCandidate) {
      throw new AppError(400, 'INVALID_PATH', 'Path traversal attempt');
    }

    try {
      stats = await fs.stat(secondaryCandidate);
      if (stats.isFile()) {
        return await sendFile(res, secondaryCandidate, method);
      }
    } catch {
      // Not found in secondary root
    }

    return false;
  };
}

async function sendFile(res, filePath, method) {
  try {
    const stats = await fs.stat(filePath);
    if (!stats.isFile()) return false;

    const ext = path.extname(filePath).toLowerCase();
    const contentType = MIME_TYPES[ext] || 'application/octet-stream';
    const isHtmlCssJs = ext === '.html' || ext === '.css' || ext === '.js' || ext === '.mjs';

    res.writeHead(200, {
      'Content-Type': contentType,
      'Content-Length': stats.size,
      'Cache-Control': isHtmlCssJs ? 'no-cache' : 'public, max-age=3600',
    });

    if (method === 'HEAD') {
      res.end();
      return true;
    }

    const stream = createReadStream(filePath);
    stream.pipe(res);
    return true;
  } catch {
    return false;
  }
}
