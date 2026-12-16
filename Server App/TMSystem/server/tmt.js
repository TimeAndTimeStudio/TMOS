// TMSystem — TMT Backend Management & Proxy
// Date: 2026-11-16

import http from 'node:http';
import https from 'node:https';
import net from 'node:net';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { spawn } from 'node:child_process';
import { AppError } from './errors.js';

async function findAvailablePort(startPort, host = '127.0.0.1') {
  const p = parseInt(startPort, 10) || 8656;
  for (let port = p; port < p + 50; port++) {
    const available = await new Promise((resolve) => {
      const server = net.createServer();
      server.unref();
      server.on('error', () => resolve(false));
      server.listen(port, host, () => {
        server.close(() => resolve(true));
      });
    });
    if (available) return port;
  }
  return p;
}

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);
const PROJECT_ROOT = path.resolve(__dirname, '..');

const ALLOW_LIST = [
  { pattern: /^\/api\/health\/?$/, methods: ['GET'] },
  { pattern: /^\/api\/config\/?$/, methods: ['GET'] },
  { pattern: /^\/api\/launch\/claim\/?$/, methods: ['GET'] },
  { pattern: /^\/api\/terminal\/?$/, methods: ['GET', 'POST'] },
  { pattern: /^\/api\/terminal\/[a-zA-Z0-9_-]+\/?$/, methods: ['GET', 'DELETE'] },
  { pattern: /^\/api\/terminal\/[a-zA-Z0-9_-]+\/input\/?$/, methods: ['POST'] },
  { pattern: /^\/api\/terminal\/[a-zA-Z0-9_-]+\/resize\/?$/, methods: ['POST'] },
  { pattern: /^\/api\/terminal\/[a-zA-Z0-9_-]+\/stream\/?$/, methods: ['GET'] },
];

let ensurePromise = null;

export async function checkTmtHealth(tmtUrl) {
  return new Promise((resolve) => {
    try {
      const url = new URL('/api/health', tmtUrl);
      const client = url.protocol === 'https:' ? https : http;
      const req = client.get(url, { timeout: 1500 }, (res) => {
        resolve(res.statusCode >= 200 && res.statusCode < 300);
      });
      req.on('error', () => resolve(false));
      req.on('timeout', () => {
        req.destroy();
        resolve(false);
      });
    } catch {
      resolve(false);
    }
  });
}

export async function ensureTmt(config, { forceFresh = false } = {}) {
  if (!forceFresh && (await checkTmtHealth(config.tmtUrl))) {
    return true;
  }

  if (ensurePromise) {
    return ensurePromise;
  }

  ensurePromise = (async () => {
    try {
      const parsedUrl = new URL(config.tmtUrl);
      const configuredPort = parsedUrl.port || (parsedUrl.protocol === 'https:' ? '443' : '8656');
      const host = parsedUrl.hostname;

      // Find an available port in case the configured port is occupied
      const port = await findAvailablePort(configuredPort, host);
      config.tmtUrl = `${parsedUrl.protocol}//${host}:${port}`;

      const tmtDataDir = path.join(config.dataDir, 'tmt');
      await fs.promises.mkdir(path.join(tmtDataDir, 'logs'), { recursive: true });

      const logPath = path.join(config.dataDir, 'tmt.log');
      const logFd = fs.openSync(logPath, 'a');

      const sanitizedEnv = {
        PATH: process.env.PATH || '/usr/local/bin:/usr/bin:/bin',
        HOME: process.env.HOME || '/tmp',
        USER: process.env.USER || 'nobody',
        LOGNAME: process.env.LOGNAME || process.env.USER || 'nobody',
        LANG: process.env.LANG || 'C.UTF-8',
        LC_ALL: process.env.LC_ALL || 'C.UTF-8',
        SHELL: config.shellBin || '/bin/bash',
        TERM: 'xterm-256color',
        TMT_HOST: host,
        TMT_PORT: String(port),
        TMT_DATA_DIR: tmtDataDir,
        TMT_LOG_LEVEL: 'warn',
      };

      const child = spawn(
        process.execPath,
        [path.join(PROJECT_ROOT, 'tmt', 'src', 'index.js')],
        {
          detached: true,
          stdio: ['ignore', logFd, logFd],
          env: sanitizedEnv,
        }
      );

      child.unref();

      // Poll health endpoint for up to 10 seconds
      const start = Date.now();
      while (Date.now() - start < 10000) {
        await new Promise((r) => setTimeout(r, 200));
        if (await checkTmtHealth(config.tmtUrl)) {
          return true;
        }
      }

      throw new AppError(503, 'TMT_UNAVAILABLE', 'TMT backend did not become healthy within 10 seconds');
    } finally {
      ensurePromise = null;
    }
  })();

  return ensurePromise;
}

export function createTmtProxy(config) {
  return async function proxy(req, res) {
    const rawPath = req.url;
    // Strip /tmt prefix
    const upstreamUrlStr = rawPath.replace(/^\/tmt/, '') || '/';
    const parsedUpstream = new URL(upstreamUrlStr, 'http://localhost');
    const pathname = parsedUpstream.pathname;
    const method = req.method.toUpperCase();

    // Check allow-list
    let matchedRule = null;
    for (const rule of ALLOW_LIST) {
      if (rule.pattern.test(pathname)) {
        matchedRule = rule;
        break;
      }
    }

    if (!matchedRule) {
      throw new AppError(404, 'NOT_FOUND', `Endpoint '${pathname}' not allowed in terminal proxy`);
    }

    if (!matchedRule.methods.includes(method)) {
      throw new AppError(405, 'METHOD_NOT_ALLOWED', `Method ${method} not allowed for ${pathname}`);
    }

    // Try to ensure backend is running if health check fails
    const healthy = await checkTmtHealth(config.tmtUrl);
    if (!healthy) {
      try {
        await ensureTmt(config);
      } catch {
        throw new AppError(503, 'TMT_UNAVAILABLE', 'TMT backend is not available');
      }
    }

    const targetBase = new URL(config.tmtUrl);
    const targetUrl = new URL(upstreamUrlStr, targetBase);

    // Filter headers
    const forwardedHeaders = {};
    const allowedHeaders = ['content-type', 'accept', 'accept-language', 'last-event-id', 'cache-control'];
    for (const [k, v] of Object.entries(req.headers)) {
      if (allowedHeaders.includes(k.toLowerCase())) {
        forwardedHeaders[k] = v;
      }
    }
    forwardedHeaders.host = targetBase.host;

    const isSSE = pathname.includes('/stream');

    const client = targetUrl.protocol === 'https:' ? https : http;
    const upstreamReq = client.request(
      targetUrl,
      {
        method,
        headers: forwardedHeaders,
        timeout: isSSE ? 0 : 30000,
      },
      (upstreamRes) => {
        const respHeaders = { ...upstreamRes.headers };
        // Drop hop-by-hop headers
        delete respHeaders.connection;
        delete respHeaders['keep-alive'];
        delete respHeaders['transfer-encoding'];

        if (!isSSE) {
          respHeaders['cache-control'] = 'no-store';
        }

        res.writeHead(upstreamRes.statusCode, respHeaders);
        upstreamRes.pipe(res);
      }
    );

    upstreamReq.on('error', (err) => {
      if (!res.headersSent) {
        res.writeHead(503, { 'Content-Type': 'application/json; charset=utf-8' });
        res.end(JSON.stringify({ code: 'TMT_UNAVAILABLE', message: `Upstream error: ${err.message}` }));
      } else {
        res.destroy();
      }
    });

    req.pipe(upstreamReq);
  };
}
