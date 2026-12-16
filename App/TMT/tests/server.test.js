// Owner: Time And Time Studio
// Date: 2026-10-15 15:40 +0700

import test, { after, before } from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { loadConfig } from '../src/core/config.js';
import { createLogger } from '../src/core/logger.js';
import { createApiRouter } from '../src/server/routes.js';
import { createTmtServer } from '../src/server/server.js';
import { createTerminalManager } from '../src/terminal/manager.js';
import { probePty } from '../src/terminal/pty.js';

let server;
let port;
let dataDir;
let manager;

function rawRequest(pathname, method = 'GET') {
  return new Promise((resolve, reject) => {
    const req = http.request({ host: '127.0.0.1', port, path: pathname, method }, (res) => {
      const chunks = [];
      res.on('data', (chunk) => chunks.push(chunk));
      res.on('end', () =>
        resolve({
          status: res.statusCode,
          headers: res.headers,
          body: Buffer.concat(chunks).toString('utf8'),
        })
      );
    });
    req.on('error', reject);
    req.end();
  });
}

before(async () => {
  dataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'tmt-server-'));
  const config = loadConfig({
    env: { TMT_DATA_DIR: dataDir, TMT_PORT: '0', TMT_LOG_LEVEL: 'silent', TMT_SHELL: '/bin/bash' },
  });
  const logger = createLogger({ level: 'silent' });
  const probe = probePty({ source: config.paths.ptyHelperSource, bin: config.paths.ptyHelperBin });
  manager = createTerminalManager({ config, logger, probe });
  const router = createApiRouter({ config, logger, manager, startedAt: Date.now(), probe });
  server = createTmtServer({ config, logger, router });

  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', resolve);
  });
  port = server.address().port;
});

after(async () => {
  await manager.shutdown();
  await new Promise((resolve) => server.close(resolve));
  fs.rmSync(dataDir, { recursive: true, force: true });
});

test('GET /api/health reports the terminal', async () => {
  const res = await rawRequest('/api/health');
  assert.equal(res.status, 200);
  assert.match(res.headers['content-type'], /application\/json/);

  const payload = JSON.parse(res.body);
  assert.equal(payload.status, 'ok');
  assert.equal(payload.name, 'TMT');
  assert.equal(payload.fullName, 'TMT — Time Mini Terminal');
  assert.equal(typeof payload.uptimeSeconds, 'number');
  assert.equal(payload.node, process.version);
  assert.equal(typeof payload.pty.available, 'boolean');
  assert.equal(typeof payload.sessions, 'number');
});

test('GET /api/config returns the terminal configuration', async () => {
  const res = await rawRequest('/api/config');
  assert.equal(res.status, 200);

  const payload = JSON.parse(res.body);
  assert.equal(payload.port, 0);
  assert.ok(payload.paths.dataDir);
  assert.equal(payload.backend, 'auto');
  assert.ok(!/password|secret|token/i.test(res.body));
});

test('GET / serves the terminal UI', async () => {
  const res = await rawRequest('/');
  assert.equal(res.status, 200);
  assert.match(res.headers['content-type'], /text\/html/);
  assert.match(res.body, /TMT/);
  assert.match(res.body, /Time Mini Terminal/);
  assert.match(res.body, /type="module"/);
  assert.equal(res.headers['x-content-type-options'], 'nosniff');
  assert.match(res.headers['content-security-policy'], /default-src 'self'/);
});

test('static assets are served with correct content types', async () => {
  const css = await rawRequest('/css/style.css');
  assert.equal(css.status, 200);
  assert.match(css.headers['content-type'], /text\/css/);

  const term = await rawRequest('/js/term.js');
  assert.equal(term.status, 200);
  assert.match(term.headers['content-type'], /javascript/);

  const app = await rawRequest('/js/app.js');
  assert.equal(app.status, 200);
  assert.match(app.headers['content-type'], /javascript/);
  assert.match(app.body, /from '\.\/term\.js'/, 'app.js pulls the emulator as a module');

  const icon = await rawRequest('/favicon.svg');
  assert.equal(icon.status, 200);
  assert.match(icon.headers['content-type'], /image\/svg\+xml/);
});

test('index.html carries asset versions stamped from file mtimes', async () => {
  const res = await rawRequest('/index.html');
  assert.equal(res.status, 200);
  for (const asset of ['/css/style.css', '/js/app.js']) {
    const version = res.body.match(new RegExp(`${asset.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')}\\?v=([^"' ]+)`))?.[1];
    assert.ok(version, `${asset} link must carry a ?v= version`);
    assert.notEqual(version, '1', 'placeholder ?v=1 must be replaced with a real mtime');
  }
});

test('unknown API route returns JSON 404', async () => {
  const res = await rawRequest('/api/does-not-exist');
  assert.equal(res.status, 404);
  assert.match(res.headers['content-type'], /application\/json/);
  assert.equal(JSON.parse(res.body).error.code, 'NOT_FOUND');
});

test('wrong method returns 405 with Allow header', async () => {
  const res = await rawRequest('/api/health', 'POST');
  assert.equal(res.status, 405);
  assert.equal(JSON.parse(res.body).error.code, 'METHOD_NOT_ALLOWED');
  assert.equal(res.headers.allow, 'GET');
});

test('static path escape is rejected', async () => {
  // %2f keeps the traversal out of URL normalisation so it reaches resolveWithin.
  const res = await rawRequest('/..%2fpackage.json');
  assert.equal(res.status, 400);
  assert.equal(JSON.parse(res.body).error.code, 'PATH_ESCAPE');
});
