// TMSystem — Phase 3 Test Suite (File Manager: Rename & Delete)
// Date: 2026-11-16

import { test, describe, before, after } from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import fs from 'node:fs/promises';
import path from 'node:path';
import os from 'node:os';
import { loadConfig } from '../server/config.js';
import { startServer } from '../server/index.js';

describe('Phase 3: File Manager (Rename and Delete)', () => {
  let serverInstance = null;
  let testPort = 0;
  let testDataDir = '';
  let testFilesDir = '';
  let outsideDir = '';

  before(async () => {
    testDataDir = await fs.mkdtemp(path.join(os.tmpdir(), 'tmsystem-test-data-p3-'));
    testFilesDir = await fs.mkdtemp(path.join(os.tmpdir(), 'tmsystem-test-files-p3-'));
    outsideDir = await fs.mkdtemp(path.join(os.tmpdir(), 'tmsystem-test-outside-'));

    // Create test files
    await fs.mkdir(path.join(testFilesDir, 'servers', 'web'), { recursive: true });
    await fs.writeFile(path.join(testFilesDir, 'servers', 'a.txt'), 'content of a');
    await fs.writeFile(path.join(testFilesDir, 'servers', 'existing.txt'), 'already here');
    await fs.writeFile(path.join(testFilesDir, 'servers', 'web', 'index.html'), 'hello');

    // Create external file and a symlink pointing to it
    const outsideFile = path.join(outsideDir, 'target.txt');
    await fs.writeFile(outsideFile, 'external target content');
    await fs.symlink(outsideFile, path.join(testFilesDir, 'link-to-outside'));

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
    await fs.rm(outsideDir, { recursive: true, force: true });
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

  test('POST /api/files/rename: successfully renames file within same folder', async () => {
    const res = await apiRequest('POST', '/api/files/rename', {
      path: 'servers/a.txt',
      newName: 'b.txt',
    });
    assert.equal(res.status, 200);
    assert.equal(res.json.path, 'servers/b.txt');

    // Verify on disk
    await assert.rejects(async () => {
      await fs.access(path.join(testFilesDir, 'servers', 'a.txt'));
    });
    const content = await fs.readFile(path.join(testFilesDir, 'servers', 'b.txt'), 'utf8');
    assert.equal(content, 'content of a');
  });

  test('POST /api/files/rename: collision returns 409 EXISTS', async () => {
    const res = await apiRequest('POST', '/api/files/rename', {
      path: 'servers/b.txt',
      newName: 'existing.txt',
    });
    assert.equal(res.status, 409);
    assert.equal(res.json.code, 'EXISTS');
  });

  test('POST /api/files/rename: invalid names and paths return 400', async () => {
    // Empty newName
    const r1 = await apiRequest('POST', '/api/files/rename', { path: 'servers/b.txt', newName: '' });
    assert.equal(r1.status, 400);
    assert.equal(r1.json.code, 'INVALID_NAME');

    // Path separator in newName
    const r2 = await apiRequest('POST', '/api/files/rename', { path: 'servers/b.txt', newName: 'sub/c.txt' });
    assert.equal(r2.status, 400);
    assert.equal(r2.json.code, 'INVALID_NAME');

    // Dot dot in newName
    const r3 = await apiRequest('POST', '/api/files/rename', { path: 'servers/b.txt', newName: '..' });
    assert.equal(r3.status, 400);
    assert.equal(r3.json.code, 'INVALID_NAME');

    // Reserved name
    const r4 = await apiRequest('POST', '/api/files/rename', { path: 'servers/b.txt', newName: '.tmsystem-tmp' });
    assert.equal(r4.status, 400);
    assert.equal(r4.json.code, 'INVALID_NAME');

    // Renaming root directory
    const r5 = await apiRequest('POST', '/api/files/rename', { path: '', newName: 'newroot' });
    assert.equal(r5.status, 400);
    assert.equal(r5.json.code, 'INVALID_PATH');
  });

  test('DELETE /api/files: deletes file and recursive directory', async () => {
    // Delete file
    const r1 = await apiRequest('DELETE', '/api/files?path=servers/b.txt');
    assert.equal(r1.status, 200);
    assert.equal(r1.json.deleted, true);

    await assert.rejects(async () => {
      await fs.access(path.join(testFilesDir, 'servers', 'b.txt'));
    });

    // Delete folder recursively
    const r2 = await apiRequest('DELETE', '/api/files?path=servers/web');
    assert.equal(r2.status, 200);
    assert.equal(r2.json.deleted, true);

    await assert.rejects(async () => {
      await fs.access(path.join(testFilesDir, 'servers', 'web'));
    });
  });

  test('DELETE /api/files: deleting symlink removes ONLY link, not outside target', async () => {
    const res = await apiRequest('DELETE', '/api/files?path=link-to-outside');
    assert.equal(res.status, 200);
    assert.equal(res.json.deleted, true);

    // Link inside files is gone
    await assert.rejects(async () => {
      await fs.lstat(path.join(testFilesDir, 'link-to-outside'));
    });

    // Outside file must still exist and be intact!
    const targetContent = await fs.readFile(path.join(outsideDir, 'target.txt'), 'utf8');
    assert.equal(targetContent, 'external target content');
  });

  test('DELETE /api/files: deleting root or .tmsystem-tmp is refused (400)', async () => {
    const r1 = await apiRequest('DELETE', '/api/files?path=');
    assert.equal(r1.status, 400);
    assert.equal(r1.json.code, 'INVALID_PATH');

    const r2 = await apiRequest('DELETE', '/api/files?path=.tmsystem-tmp');
    assert.equal(r2.status, 400);
    assert.equal(r2.json.code, 'INVALID_PATH');
  });

  test('Audit log: records rename and delete operations', async () => {
    // Wait briefly for fire-and-forget append
    await new Promise(r => setTimeout(r, 50));

    const auditContent = await fs.readFile(path.join(testDataDir, 'audit.log'), 'utf8');
    const lines = auditContent.trim().split('\n').map(l => JSON.parse(l));

    const renameEntry = lines.find(l => l.action === 'rename');
    assert.ok(renameEntry, 'Audit log contains rename action');
    assert.equal(renameEntry.target, 'servers/a.txt');
    assert.equal(renameEntry.result, 'ok');

    const deleteEntry = lines.find(l => l.action === 'delete' && l.target === 'servers/b.txt');
    assert.ok(deleteEntry, 'Audit log contains delete action');
    assert.equal(deleteEntry.result, 'ok');
  });
});
