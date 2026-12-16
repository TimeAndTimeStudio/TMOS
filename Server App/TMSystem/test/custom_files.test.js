// TMSystem — Custom File Operations & System-Wide Navigation Test
// Date: 2026-11-16

import { test, describe, before, after } from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import fs from 'node:fs/promises';
import path from 'node:path';
import os from 'node:os';
import { loadConfig } from '../server/config.js';
import { startServer } from '../server/index.js';

describe('Custom File Input & System Navigation', () => {
  let serverInstance = null;
  let testPort = 0;
  let testDataDir = '';
  let testFilesDir = '';

  before(async () => {
    testDataDir = await fs.mkdtemp(path.join(os.tmpdir(), 'tmsystem-custom-data-'));
    testFilesDir = await fs.mkdtemp(path.join(os.tmpdir(), 'tmsystem-custom-files-'));

    const config = loadConfig({
      PORT: '0',
      HOST: '127.0.0.1',
      DATA_DIR: testDataDir,
      FILES_ROOT: testFilesDir,
    });

    const res = await startServer(config, { skipBackgroundBoot: true });
    serverInstance = res.server;
    testPort = serverInstance.address().port;
  });

  after(async () => {
    if (serverInstance) {
      await new Promise((resolve) => serverInstance.close(resolve));
    }
    await fs.rm(testDataDir, { recursive: true, force: true });
    await fs.rm(testFilesDir, { recursive: true, force: true });
  });

  function apiRequest(method, reqPath, body = null) {
    return new Promise((resolve, reject) => {
      const bodyBytes = body ? Buffer.from(JSON.stringify(body)) : null;

      const headers = {
        host: `127.0.0.1:${testPort}`,
        'x-tmsystem-request': '1',
      };
      if (bodyBytes) {
        headers['content-type'] = 'application/json';
        headers['content-length'] = bodyBytes.length;
      }

      const req = http.request({
        port: testPort,
        host: '127.0.0.1',
        method,
        path: reqPath,
        headers,
      }, (res) => {
        const chunks = [];
        res.on('data', chunk => chunks.push(chunk));
        res.on('end', () => {
          const raw = Buffer.concat(chunks).toString('utf8');
          let json = null;
          try { json = JSON.parse(raw); } catch {}
          resolve({ status: res.statusCode, headers: res.headers, raw, json });
        });
      });

      req.on('error', reject);
      if (bodyBytes) req.write(bodyBytes);
      req.end();
    });
  }

  test('POST /api/files/create: creates custom input file with initial content', async () => {
    const res = await apiRequest('POST', '/api/files/create', {
      path: 'my-config.env',
      content: 'PORT=8001\nNODE_ENV=production\n',
    });
    assert.equal(res.status, 201);
    assert.equal(res.json.path, 'my-config.env');

    // Read on disk
    const content = await fs.readFile(path.join(testFilesDir, 'my-config.env'), 'utf8');
    assert.equal(content, 'PORT=8001\nNODE_ENV=production\n');
  });

  test('POST /api/files/mkdir: creates a new directory', async () => {
    const res = await apiRequest('POST', '/api/files/mkdir', {
      path: 'logs/nginx',
    });
    assert.equal(res.status, 201);
    assert.equal(res.json.path, 'logs/nginx');

    const st = await fs.stat(path.join(testFilesDir, 'logs', 'nginx'));
    assert.ok(st.isDirectory());
  });

  test('GET /api/files/content and POST /api/files/save: view and edit file content', async () => {
    // 1. Get content
    const getRes = await apiRequest('GET', '/api/files/content?path=my-config.env');
    assert.equal(getRes.status, 200);
    assert.equal(getRes.json.path, 'my-config.env');
    assert.match(getRes.json.content, /PORT=8001/);

    // 2. Save modified content
    const saveRes = await apiRequest('POST', '/api/files/save', {
      path: 'my-config.env',
      content: 'PORT=8001\nUPDATED=true\n',
    });
    assert.equal(saveRes.status, 200);
    assert.equal(saveRes.json.saved, true);

    // Verify on disk
    const content = await fs.readFile(path.join(testFilesDir, 'my-config.env'), 'utf8');
    assert.equal(content, 'PORT=8001\nUPDATED=true\n');
  });

  test('GET /api/files/download: downloads file with attachment disposition', async () => {
    const res = await apiRequest('GET', '/api/files/download?path=my-config.env');
    assert.equal(res.status, 200);
    assert.match(res.headers['content-disposition'], /attachment; filename="my-config.env"/);
    assert.equal(res.raw, 'PORT=8001\nUPDATED=true\n');
  });

  test('listDir on root "/" can access system subdirectories without escaping error', async () => {
    const { listDir } = await import('../server/files.js');
    const res = await listDir('/', 'home');
    assert.ok(Array.isArray(res.entries));
    assert.equal(res.path, 'home');
  });
});
