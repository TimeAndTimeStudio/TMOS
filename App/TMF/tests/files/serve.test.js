// Owner: Time And Time Studio
// Date: 2026-10-11 19:30 +0700

import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import http from 'node:http';
import { serveFile, contentTypeFor } from '../../src/files/serve.js';

function tmpDir() {
  return fs.mkdtempSync(path.join(os.tmpdir(), 'tmf-serve-'));
}

function cleanup(dir) {
  fs.rmSync(dir, { recursive: true, force: true });
}

test('contentTypeFor maps known extensions', () => {
  assert.match(contentTypeFor('a.png'), /image\/png/);
  assert.match(contentTypeFor('a.mp4'), /video\/mp4/);
  assert.match(contentTypeFor('a.webm'), /video\/webm/);
  assert.match(contentTypeFor('a.txt'), /text\/plain/);
  assert.equal(contentTypeFor('a.xyz'), 'application/octet-stream');
});

async function withServer(handler, fn) {
  const server = http.createServer(handler);
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  const port = server.address().port;
  try {
    return await fn(port);
  } finally {
    await new Promise((resolve) => server.close(resolve));
  }
}

function get(port, pathname, headers = {}) {
  return new Promise((resolve, reject) => {
    const req = http.request({ host: '127.0.0.1', port, path: pathname, headers }, (res) => {
      const chunks = [];
      res.on('data', (c) => chunks.push(c));
      res.on('end', () =>
        resolve({ status: res.statusCode, headers: res.headers, body: Buffer.concat(chunks) })
      );
    });
    req.on('error', reject);
    req.end();
  });
}

test('serveFile streams a full file with 200', async () => {
  const dir = tmpDir();
  const file = path.join(dir, 'data.txt');
  fs.writeFileSync(file, 'Hello TMF');
  try {
    const result = await withServer(
      (req, res) => serveFile(req, res, file),
      (port) => get(port, '/')
    );
    assert.equal(result.status, 200);
    assert.equal(result.body.toString(), 'Hello TMF');
    assert.match(result.headers['content-type'], /text\/plain/);
    assert.equal(result.headers['accept-ranges'], 'bytes');
  } finally {
    cleanup(dir);
  }
});

test('serveFile honors Range header with 206', async () => {
  const dir = tmpDir();
  const file = path.join(dir, 'data.txt');
  fs.writeFileSync(file, '0123456789');
  try {
    const result = await withServer(
      (req, res) => serveFile(req, res, file),
      (port) => get(port, '/', { Range: 'bytes=2-5' })
    );
    assert.equal(result.status, 206);
    assert.equal(result.body.toString(), '2345');
    assert.equal(result.headers['content-range'], 'bytes 2-5/10');
    assert.equal(result.headers['content-length'], '4');
  } finally {
    cleanup(dir);
  }
});

test('serveFile supports suffix Range bytes=-N', async () => {
  const dir = tmpDir();
  const file = path.join(dir, 'data.txt');
  fs.writeFileSync(file, '0123456789');
  try {
    const result = await withServer(
      (req, res) => serveFile(req, res, file),
      (port) => get(port, '/', { Range: 'bytes=-3' })
    );
    assert.equal(result.status, 206);
    assert.equal(result.body.toString(), '789');
  } finally {
    cleanup(dir);
  }
});

test('serveFile on missing file responds 404 (error handled by HTTP layer)', async () => {
  const dir = tmpDir();
  try {
    const result = await withServer(
      (req, res) => serveFile(req, res, path.join(dir, 'no-such-file-xyz')).catch((err) => {
        res.statusCode = err.status ?? 500;
        res.end(err.message);
      }),
      (port) => get(port, '/')
    );
    assert.equal(result.status, 404);
  } finally {
    cleanup(dir);
  }
});
