// Owner: Time And Time Studio
// Date: 2026-10-11 19:30 +0700

import test, { after, before } from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { loadConfig } from '../../src/core/config.js';
import { createLogger } from '../../src/core/logger.js';
import { createApiRouter } from '../../src/server/routes.js';
import { createTmfServer } from '../../src/server/server.js';

let server;
let port;
let dataDir;

function rawRequest(pathname, method = 'GET', body = null) {
  return new Promise((resolve, reject) => {
    const opts = { host: '127.0.0.1', port, path: pathname, method };
    if (body) {
      opts.headers = { 'Content-Type': 'application/json' };
    }
    const req = http.request(opts, (res) => {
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
    if (body) req.write(JSON.stringify(body));
    req.end();
  });
}

before(async () => {
  dataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'tmf-server-'));
  const config = loadConfig({ env: { TMF_DATA_DIR: dataDir, TMF_PORT: '0', TMF_LOG_LEVEL: 'silent' } });
  const logger = createLogger({ level: 'silent' });
  const router = createApiRouter({ config, logger });
  server = createTmfServer({ config, logger, router });

  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', resolve);
  });
  port = server.address().port;
});

after(async () => {
  await new Promise((resolve) => server.close(resolve));
  fs.rmSync(dataDir, { recursive: true, force: true });
});

test('GET /api/health returns app status', async () => {
  const res = await rawRequest('/api/health');
  assert.equal(res.status, 200);
  assert.match(res.headers['content-type'], /application\/json/);

  const payload = JSON.parse(res.body);
  assert.equal(payload.ok, true);
  assert.equal(payload.name, 'TMF');
  assert.equal(typeof payload.version, 'string');
});

test('GET /api/config returns configuration', async () => {
  const res = await rawRequest('/api/config');
  assert.equal(res.status, 200);

  const payload = JSON.parse(res.body);
  assert.equal(payload.name, 'TMF');
  assert.ok(payload.paths.dataDir);
});

test('GET /api/fs/archive-formats reports only ZIP and tar.gz formats', async () => {
  const res = await rawRequest('/api/fs/archive-formats');
  assert.equal(res.status, 200);
  const { formats } = JSON.parse(res.body);
  assert.ok(Array.isArray(formats));
  assert.ok(formats.every((format) => ['zip', 'tar.gz'].includes(format.id)));
  assert.ok(formats.every((format) => typeof format.extension === 'string' && typeof format.label === 'string'));
});

test('delete jobs report completed entries and remove selected trees without following symlinks', async () => {
  const root = fs.mkdtempSync(path.join(dataDir, 'delete-job-'));
  const tree = path.join(root, 'folder');
  fs.mkdirSync(path.join(tree, 'nested'), { recursive:true });
  fs.writeFileSync(path.join(tree, 'nested', 'item.txt'), 'delete me');
  const outside = path.join(root, 'outside.txt');
  fs.writeFileSync(outside, 'keep me');
  fs.symlinkSync(outside, path.join(tree, 'outside-link'));
  const started = await rawRequest('/api/fs/delete-jobs', 'POST', { paths:[tree] });
  assert.equal(started.status, 202);
  const { id } = JSON.parse(started.body);
  let job;
  for (let attempt = 0; attempt < 100; attempt += 1) {
    const response = await rawRequest(`/api/fs/delete-jobs/${encodeURIComponent(id)}`);
    assert.equal(response.status, 200);
    job = JSON.parse(response.body);
    if (job.status !== 'running') break;
    await new Promise((resolve) => setTimeout(resolve, 10));
  }
  assert.equal(job.status, 'complete', job.error);
  assert.equal(job.progress, 100);
  assert.ok(job.deleted >= 4);
  assert.equal(fs.existsSync(tree), false);
  assert.equal(fs.readFileSync(outside, 'utf8'), 'keep me');
});

test('GET / serves the file manager UI', async () => {
  const res = await rawRequest('/');
  assert.equal(res.status, 200);
  assert.match(res.headers['content-type'], /text\/html/);
  assert.match(res.body, /TMF/);
  assert.match(res.body, /Time Mini File/);
  assert.equal(res.headers['x-content-type-options'], 'nosniff');
});

test('GET /viewer.html serves the viewer page', async () => {
  const res = await rawRequest('/viewer.html');
  assert.equal(res.status, 200);
  assert.match(res.headers['content-type'], /text\/html/);
  assert.match(res.body, /viewer/);
});

test('static assets are served with correct content types', async () => {
  const css = await rawRequest('/css/style.css');
  assert.equal(css.status, 200);
  assert.match(css.headers['content-type'], /text\/css/);

  const js = await rawRequest('/js/app.js');
  assert.equal(js.status, 200);
  assert.match(js.headers['content-type'], /javascript/);

  const viewerJs = await rawRequest('/js/viewer.js');
  assert.equal(viewerJs.status, 200);
  assert.match(viewerJs.headers['content-type'], /javascript/);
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
  assert.match(res.headers.allow, /GET/);
});

test('owned viewer sessions learn when their main window closes', async () => {
  const ownerId = `owner-${Date.now()}`;
  const viewerId = `viewer-${Date.now()}`;

  const ownerPing = await rawRequest('/api/window/ping', 'POST', {
    id: ownerId,
    role: 'main',
  });
  assert.equal(ownerPing.status, 200);

  const viewerPing = await rawRequest('/api/window/ping', 'POST', {
    id: viewerId,
    role: 'auxiliary',
    ownerId,
  });
  assert.equal(JSON.parse(viewerPing.body).parentAlive, true);

  const ownerClose = await rawRequest('/api/window/close', 'POST', {
    id: ownerId,
    role: 'main',
  });
  assert.equal(ownerClose.status, 200);

  const orphanPing = await rawRequest('/api/window/ping', 'POST', {
    id: viewerId,
    role: 'auxiliary',
    ownerId,
  });
  assert.equal(JSON.parse(orphanPing.body).parentAlive, false);

  await rawRequest('/api/window/close', 'POST', { id: viewerId, role: 'auxiliary', ownerId });
});

test('api routes are listed', async () => {
  const res = await rawRequest('/api/routes');
  assert.equal(res.status, 200);
  const payload = JSON.parse(res.body);
  assert.ok(payload.routes.includes('GET /api/health'));
  assert.ok(payload.routes.includes('GET /api/fs/list'));
  assert.ok(payload.routes.includes('GET /api/fs/content'));
  assert.ok(payload.routes.includes('GET /api/fs/text'));
  assert.ok(payload.routes.includes('POST /api/fs/delete'));
  assert.ok(payload.routes.includes('POST /api/fs/rename'));
});

test('security headers include media-src for video preview', async () => {
  const res = await rawRequest('/index.html');
  const csp = res.headers['content-security-policy'];
  assert.ok(csp, 'every response carries a Content-Security-Policy');
  assert.match(csp, /media-src[^;]*'self'/, 'video preview loads from same origin');
  assert.match(csp, /img-src[^;]*'self'/, 'image preview loads from same origin');
});

test('missing paths return 404 instead of 500', async () => {
  const res = await rawRequest(`/api/fs/text?path=${encodeURIComponent('/definitely/not/a/real/tmf-file')}`);
  assert.equal(res.status, 404);
  const payload = JSON.parse(res.body);
  assert.match(payload.error.message, /not found/i);
});

test('symlink loops return 400 instead of 500', async () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'tmf-loop-'));
  try {
    fs.symlinkSync(path.join(dir, 'b'), path.join(dir, 'a'));
    fs.symlinkSync(path.join(dir, 'a'), path.join(dir, 'b'));
    const res = await rawRequest(`/api/fs/text?path=${encodeURIComponent(path.join(dir, 'a'))}`);
    assert.equal(res.status, 400);
    const payload = JSON.parse(res.body);
    assert.equal(payload.error.code, 'ELOOP');
    assert.match(payload.error.message, /symbolic links/);
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('unreadable files return 403 with a permission message', { skip: process.getuid?.() === 0 }, async () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'tmf-perm-'));
  try {
    const file = path.join(dir, 'secret.txt');
    fs.writeFileSync(file, 'secret');
    fs.chmodSync(file, 0o000);
    const res = await rawRequest(`/api/fs/text?path=${encodeURIComponent(file)}`);
    assert.equal(res.status, 403);
    const payload = JSON.parse(res.body);
    assert.equal(payload.error.code, 'EACCES');
    assert.match(payload.error.message, /Permission denied/);
    assert.doesNotMatch(payload.error.message, /Internal server error/);
  } finally {
    fs.chmodSync(path.join(dir, 'secret.txt'), 0o600);
    fs.rmSync(dir, { recursive: true, force: true });
  }
});
