// TMSystem — Phase 1 Test Suite
// Date: 2026-11-16

import { test, describe, before, after } from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import fs from 'node:fs/promises';
import path from 'node:path';
import os from 'node:os';
import { loadConfig } from '../server/config.js';
import { startServer } from '../server/index.js';

describe('Phase 1: Foundation and UI Shell', () => {
  let serverInstance = null;
  let testPort = 0;
  let testDataDir = '';
  let testFilesDir = '';

  before(async () => {
    testDataDir = await fs.mkdtemp(path.join(os.tmpdir(), 'tmsystem-test-data-'));
    testFilesDir = await fs.mkdtemp(path.join(os.tmpdir(), 'tmsystem-test-files-'));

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

  function request(options, body = null) {
    return new Promise((resolve, reject) => {
      const req = http.request({
        port: testPort,
        host: '127.0.0.1',
        ...options,
      }, (res) => {
        const chunks = [];
        res.on('data', chunk => chunks.push(chunk));
        res.on('end', () => {
          const raw = Buffer.concat(chunks).toString('utf8');
          let json = null;
          try {
            json = JSON.parse(raw);
          } catch {}
          resolve({ status: res.statusCode, headers: res.headers, raw, json });
        });
      });
      req.on('error', reject);
      if (body) {
        req.write(body);
      }
      req.end();
    });
  }

  test('Config loading: rejects non-loopback host without ALLOW_REMOTE=1', () => {
    assert.throws(() => {
      loadConfig({ HOST: '0.0.0.0' });
    }, /Refusing to bind non-loopback host/);

    assert.throws(() => {
      loadConfig({ HOST: '192.168.1.50' });
    }, /Refusing to bind non-loopback host/);

    // Allowed with ALLOW_REMOTE=1
    const cfg = loadConfig({ HOST: '0.0.0.0', ALLOW_REMOTE: '1' });
    assert.equal(cfg.host, '0.0.0.0');
    assert.equal(cfg.allowRemote, true);
  });

  test('Config loading: rejects invalid TMT_URL scheme or non-loopback without ALLOW_REMOTE', () => {
    assert.throws(() => {
      loadConfig({ TMT_URL: 'javascript:alert(1)' });
    }, /Invalid TMT_URL scheme/);

    assert.throws(() => {
      loadConfig({ TMT_URL: 'ftp://127.0.0.1:8655' });
    }, /Invalid TMT_URL scheme/);

    assert.throws(() => {
      loadConfig({ TMT_URL: 'http://example.com:8655' });
    }, /Refusing non-loopback TMT_URL/);

    const cfg = loadConfig({ TMT_URL: 'http://example.com:8655', ALLOW_REMOTE: '1' });
    assert.equal(cfg.tmtUrl, 'http://example.com:8655');
  });

  test('Security guards: foreign Host header returns 403 FORBIDDEN_HOST', async () => {
    const res = await request({
      path: '/api/config',
      headers: { host: 'evil.attacker.com' },
    });
    assert.equal(res.status, 403);
    assert.equal(res.json?.code, 'FORBIDDEN_HOST');
    assert.equal(res.headers['access-control-allow-origin'], undefined);
  });

  test('Security guards: foreign Origin on /api returns 403 FORBIDDEN_ORIGIN', async () => {
    const res = await request({
      path: '/api/config',
      headers: {
        host: `127.0.0.1:${testPort}`,
        origin: 'http://evil.com',
      },
    });
    assert.equal(res.status, 403);
    assert.equal(res.json?.code, 'FORBIDDEN_ORIGIN');
    assert.equal(res.headers['access-control-allow-origin'], undefined);
  });

  test('Security guards: POST to /api without X-TMSystem-Request returns 403', async () => {
    const res = await request({
      method: 'POST',
      path: '/api/test',
      headers: {
        host: `127.0.0.1:${testPort}`,
        'content-type': 'application/json',
      },
    }, JSON.stringify({}));
    assert.equal(res.status, 403);
    assert.equal(res.json?.code, 'FORBIDDEN_ORIGIN');
  });

  test('Security response headers are set and no CORS headers exist', async () => {
    const res = await request({
      path: '/api/config',
      headers: { host: `127.0.0.1:${testPort}` },
    });
    assert.equal(res.status, 200);
    assert.match(res.headers['content-security-policy'], /frame-ancestors 'none'/);
    assert.equal(res.headers['x-content-type-options'], 'nosniff');
    assert.equal(res.headers['referrer-policy'], 'no-referrer');
    assert.equal(res.headers['cache-control'], 'no-store');
    assert.equal(res.headers['access-control-allow-origin'], undefined);
  });

  test('GET /api/config returns host and limits', async () => {
    const res = await request({
      path: '/api/config',
      headers: { host: `127.0.0.1:${testPort}` },
    });
    assert.equal(res.status, 200);
    assert.equal(typeof res.json.host, 'string');
    assert.equal(typeof res.json.tmuxAvailable, 'boolean');
    assert.equal(typeof res.json.tmtAvailable, 'boolean');
    assert.equal(typeof res.json.limits.maxFileBytes, 'number');
    assert.equal(typeof res.json.limits.maxTotalBytes, 'number');
    assert.equal(typeof res.json.limits.maxFiles, 'number');
  });

  test('Static serving: serves index.html at root /', async () => {
    const res = await request({
      path: '/',
      headers: { host: `127.0.0.1:${testPort}` },
    });
    assert.equal(res.status, 200);
    assert.match(res.headers['content-type'], /text\/html/);
    assert.match(res.raw, /<title>TMSystem<\/title>/);
  });

  test('Static serving: serves favicon.svg (with background) and logo.svg', async () => {
    const fav = await request({
      path: '/favicon.svg',
      headers: { host: `127.0.0.1:${testPort}` },
    });
    assert.equal(fav.status, 200);
    assert.equal(fav.headers['content-type'], 'image/svg+xml');
    assert.match(fav.raw, /fill="#000000"/);

    const logo = await request({
      path: '/img/logo.svg',
      headers: { host: `127.0.0.1:${testPort}` },
    });
    assert.equal(logo.status, 200);
    assert.equal(logo.headers['content-type'], 'image/svg+xml');
    assert.doesNotMatch(logo.raw, /fill="#000000"/);
  });

  test('Static serving: serves /terminal from secondary root (tmt/web/index.html)', async () => {
    const res = await request({
      path: '/terminal',
      headers: { host: `127.0.0.1:${testPort}` },
    });
    assert.equal(res.status, 200);
    assert.match(res.headers['content-type'], /text\/html/);
    assert.match(res.raw, /TMT/);
  });

  test('Static serving: path traversal attacks are rejected with 400 or 404', async () => {
    const attacks = [
      '/../package.json',
      '/%2e%2e/package.json',
      '/..%2fpackage.json',
      '/css/../../package.json',
      '/css/..\\..\\package.json',
      '/..%00/package.json',
    ];

    for (const attack of attacks) {
      const res = await request({
        path: attack,
        headers: { host: `127.0.0.1:${testPort}` },
      });
      assert.ok(res.status === 400 || res.status === 404, `Attack ${attack} gave status ${res.status}`);
    }
  });
});
