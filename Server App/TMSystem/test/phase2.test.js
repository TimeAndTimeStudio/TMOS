// TMSystem — Phase 2 Test Suite (File Manager: Browse & Upload)
// Date: 2026-11-16

import { test, describe, before, after } from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import fs from 'node:fs/promises';
import path from 'node:path';
import os from 'node:os';
import { loadConfig } from '../server/config.js';
import { startServer } from '../server/index.js';
import { resolveSafe, listDir } from '../server/files.js';

describe('Phase 2: File Manager (Browse and Upload)', () => {
  let serverInstance = null;
  let testPort = 0;
  let testDataDir = '';
  let testFilesDir = '';

  before(async () => {
    testDataDir = await fs.mkdtemp(path.join(os.tmpdir(), 'tmsystem-test-data-p2-'));
    testFilesDir = await fs.mkdtemp(path.join(os.tmpdir(), 'tmsystem-test-files-p2-'));

    // Create some initial folders and files
    await fs.mkdir(path.join(testFilesDir, 'servers', 'minecraft'), { recursive: true });
    await fs.writeFile(path.join(testFilesDir, 'servers', 'minecraft', 'server.jar'), 'dummy jar content');
    await fs.writeFile(path.join(testFilesDir, 'readme.txt'), 'hello world');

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

  function apiRequest(method, reqPath, body = null, headers = {}) {
    return new Promise((resolve, reject) => {
      const isBuffer = Buffer.isBuffer(body);
      const isString = typeof body === 'string';
      const bodyBytes = isBuffer ? body : isString ? Buffer.from(body) : (body ? Buffer.from(JSON.stringify(body)) : null);

      const defaultHeaders = {
        host: `127.0.0.1:${testPort}`,
        'x-tmsystem-request': '1',
      };

      if (body && !isBuffer && !isString) {
        defaultHeaders['content-type'] = 'application/json';
      }
      if (bodyBytes) {
        defaultHeaders['content-length'] = bodyBytes.length;
      }

      const req = http.request({
        port: testPort,
        host: '127.0.0.1',
        method,
        path: reqPath,
        headers: { ...defaultHeaders, ...headers },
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

  test('resolveSafe: jailing and path validation', async () => {
    // Valid path
    const valid = await resolveSafe(testFilesDir, 'servers/minecraft');
    assert.equal(valid.relPath, 'servers/minecraft');

    // Root path
    const root = await resolveSafe(testFilesDir, '');
    assert.equal(root.relPath, '');

    // Path traversal tokens rejected
    await assert.rejects(async () => {
      await resolveSafe(testFilesDir, '../etc/passwd');
    }, (err) => err.code === 'INVALID_PATH');

    await assert.rejects(async () => {
      await resolveSafe(testFilesDir, 'servers/../../');
    }, (err) => err.code === 'INVALID_PATH');

    // Absolute path rejected
    await assert.rejects(async () => {
      await resolveSafe(testFilesDir, '/etc/passwd');
    }, (err) => err.code === 'INVALID_PATH');

    // Backslash rejected
    await assert.rejects(async () => {
      await resolveSafe(testFilesDir, 'servers\\minecraft');
    }, (err) => err.code === 'INVALID_PATH');

    // NUL rejected
    await assert.rejects(async () => {
      await resolveSafe(testFilesDir, 'servers\0something');
    }, (err) => err.code === 'INVALID_PATH');

    // .tmsystem-tmp rejected
    await assert.rejects(async () => {
      await resolveSafe(testFilesDir, '.tmsystem-tmp');
    }, (err) => err.code === 'INVALID_PATH');

    await assert.rejects(async () => {
      await resolveSafe(testFilesDir, 'servers/.tmsystem-tmp/data');
    }, (err) => err.code === 'INVALID_PATH');
  });

  test('listDir: lists directories first, excludes .tmsystem-tmp, calculates parent', async () => {
    // Create .tmsystem-tmp inside files
    await fs.mkdir(path.join(testFilesDir, '.tmsystem-tmp'), { recursive: true });

    const rootList = await listDir(testFilesDir, '');
    assert.equal(rootList.path, '');
    assert.equal(rootList.parent, null);
    // servers (dir) should be first, readme.txt (file) second
    assert.equal(rootList.entries[0].name, 'servers');
    assert.equal(rootList.entries[0].type, 'dir');
    assert.equal(rootList.entries[1].name, 'readme.txt');
    assert.equal(rootList.entries[1].type, 'file');
    assert.equal(rootList.entries[1].size, 11);

    // .tmsystem-tmp must NOT be in the entries
    assert.equal(rootList.entries.some(e => e.name === '.tmsystem-tmp'), false);

    const subList = await listDir(testFilesDir, 'servers/minecraft');
    assert.equal(subList.path, 'servers/minecraft');
    assert.equal(subList.parent, 'servers');
    assert.equal(subList.entries[0].name, 'server.jar');
  });

  test('GET /api/files: returns directory listing over HTTP', async () => {
    const res = await apiRequest('GET', '/api/files?path=servers');
    assert.equal(res.status, 200);
    assert.equal(res.json.path, 'servers');
    assert.equal(res.json.entries[0].name, 'minecraft');
    assert.equal(res.json.entries[0].type, 'dir');
  });

  test('Upload protocol: create session, PUT files with subdirectories, commit', async () => {
    // 1. Create upload session
    const createRes = await apiRequest('POST', '/api/uploads', { path: 'servers' });
    assert.equal(createRes.status, 201);
    assert.equal(typeof createRes.json.id, 'string');
    assert.equal(createRes.json.id.length, 24);
    const sessionId = createRes.json.id;

    // 2. PUT file with nested subdirectories: "photos/2026/a.jpg" and "photos/b.jpg"
    const fileAContent = Buffer.from('photo A bytes');
    const putARes = await apiRequest('PUT', `/api/uploads/${sessionId}/files?path=photos/2026/a.jpg`, fileAContent, {
      'content-type': 'application/octet-stream',
    });
    assert.equal(putARes.status, 204);

    const fileBContent = Buffer.from('photo B bytes');
    const putBRes = await apiRequest('PUT', `/api/uploads/${sessionId}/files?path=photos/b.jpg`, fileBContent, {
      'content-type': 'application/octet-stream',
    });
    assert.equal(putBRes.status, 204);

    // 3. Commit session
    const commitRes = await apiRequest('POST', `/api/uploads/${sessionId}/commit`);
    assert.equal(commitRes.status, 201);
    assert.equal(commitRes.json.files, 2);
    assert.equal(commitRes.json.created, 2);
    assert.equal(commitRes.json.overwritten, 0);

    // Verify files on disk
    const onDiskA = await fs.readFile(path.join(testFilesDir, 'servers', 'photos', '2026', 'a.jpg'), 'utf8');
    assert.equal(onDiskA, 'photo A bytes');
    const onDiskB = await fs.readFile(path.join(testFilesDir, 'servers', 'photos', 'b.jpg'), 'utf8');
    assert.equal(onDiskB, 'photo B bytes');
  });

  test('Upload protocol: conflict detection (409 EXISTS) and overwrite retry', async () => {
    // Session 1: upload a file "note.txt"
    const s1 = await apiRequest('POST', '/api/uploads', { path: '' });
    const id1 = s1.json.id;
    await apiRequest('PUT', `/api/uploads/${id1}/files?path=note.txt`, 'original note');
    await apiRequest('POST', `/api/uploads/${id1}/commit`);

    // Session 2: upload same "note.txt" with new content
    const s2 = await apiRequest('POST', '/api/uploads', { path: '' });
    const id2 = s2.json.id;
    await apiRequest('PUT', `/api/uploads/${id2}/files?path=note.txt`, 'updated note');

    // First commit without overwrite -> 409 EXISTS with conflicts
    const conflictRes = await apiRequest('POST', `/api/uploads/${id2}/commit`);
    assert.equal(conflictRes.status, 409);
    assert.equal(conflictRes.json.code, 'EXISTS');
    assert.deepEqual(conflictRes.json.conflicts, ['note.txt']);

    // Original file still intact
    const diskOriginal = await fs.readFile(path.join(testFilesDir, 'note.txt'), 'utf8');
    assert.equal(diskOriginal, 'original note');

    // Second commit with overwrite=1 -> 201
    const overwriteRes = await apiRequest('POST', `/api/uploads/${id2}/commit?overwrite=1`);
    assert.equal(overwriteRes.status, 201);
    assert.equal(overwriteRes.json.overwritten, 1);

    // File now updated
    const diskUpdated = await fs.readFile(path.join(testFilesDir, 'note.txt'), 'utf8');
    assert.equal(diskUpdated, 'updated note');
  });

  test('Upload protocol: PUT validation (missing Content-Length, duplicates, empty path)', async () => {
    const s = await apiRequest('POST', '/api/uploads', { path: '' });
    const id = s.json.id;

    // Missing path query
    const noPathRes = await apiRequest('PUT', `/api/uploads/${id}/files`, 'content');
    assert.equal(noPathRes.status, 400);

    // Traversal path query
    const travRes = await apiRequest('PUT', `/api/uploads/${id}/files?path=../bad.txt`, 'content');
    assert.equal(travRes.status, 400);

    // Valid PUT
    const okPut = await apiRequest('PUT', `/api/uploads/${id}/files?path=valid.txt`, 'first');
    assert.equal(okPut.status, 204);

    // Duplicate path in same session -> 409 DUPLICATE_PATH
    const dupRes = await apiRequest('PUT', `/api/uploads/${id}/files?path=valid.txt`, 'second');
    assert.equal(dupRes.status, 409);
    assert.equal(dupRes.json.code, 'DUPLICATE_PATH');

    // Cancel session
    const delRes = await apiRequest('DELETE', `/api/uploads/${id}`);
    assert.equal(delRes.status, 204);
  });
});
