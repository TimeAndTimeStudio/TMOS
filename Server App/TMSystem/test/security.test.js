// TMSystem — Security Hardening Test Suite
// Date: 2026-11-16

import { test, describe, before, after } from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import fs from 'node:fs/promises';
import path from 'node:path';
import os from 'node:os';
import { loadConfig } from '../server/config.js';
import { startServer } from '../server/index.js';

describe('Phase 5: Security Hardening & Edge Cases', () => {
  let serverInstance = null;
  let testPort = 0;
  let testDataDir = '';
  let testFilesDir = '';

  before(async () => {
    testDataDir = await fs.mkdtemp(path.join(os.tmpdir(), 'tmsystem-sec-data-'));
    testFilesDir = await fs.mkdtemp(path.join(os.tmpdir(), 'tmsystem-sec-files-'));

    const config = loadConfig({
      PORT: '0',
      HOST: '127.0.0.1',
      ALLOWED_HOSTS: 'my-panel.internal, admin.local:3100',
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

  function rawRequest(options, body = null) {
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
          try { json = JSON.parse(raw); } catch {}
          resolve({ status: res.statusCode, headers: res.headers, raw, json });
        });
      });
      req.on('error', reject);
      if (body) req.write(body);
      req.end();
    });
  }

  test('Host allow-list allows localhost, 127.0.0.1, [::1], and configured ALLOWED_HOSTS', async () => {
    // 127.0.0.1 with port
    const r1 = await rawRequest({ path: '/api/config', headers: { host: `127.0.0.1:${testPort}` } });
    assert.equal(r1.status, 200);

    // localhost
    const r2 = await rawRequest({ path: '/api/config', headers: { host: `localhost:${testPort}` } });
    assert.equal(r2.status, 200);

    // [::1] IPv6 loopback
    const r3 = await rawRequest({ path: '/api/config', headers: { host: `[::1]:${testPort}` } });
    assert.equal(r3.status, 200);

    // Configured ALLOWED_HOSTS
    const r4 = await rawRequest({ path: '/api/config', headers: { host: 'my-panel.internal' } });
    assert.equal(r4.status, 200);

    const r5 = await rawRequest({ path: '/api/config', headers: { host: 'admin.local:3100' } });
    assert.equal(r5.status, 200);

    // Unlisted host -> 403 FORBIDDEN_HOST
    const r6 = await rawRequest({ path: '/api/config', headers: { host: 'evil-phishing.com' } });
    assert.equal(r6.status, 403);
    assert.equal(r6.json.code, 'FORBIDDEN_HOST');
  });

  test('Zero CORS headers on every endpoint and method', async () => {
    const endpoints = [
      { method: 'GET', path: '/' },
      { method: 'GET', path: '/api/config' },
      { method: 'GET', path: '/api/files' },
      { method: 'GET', path: '/terminal' },
      { method: 'POST', path: '/api/uploads' },
      { method: 'OPTIONS', path: '/api/files' },
    ];

    for (const ep of endpoints) {
      const res = await rawRequest({
        method: ep.method,
        path: ep.path,
        headers: {
          host: `127.0.0.1:${testPort}`,
          origin: 'http://evil.com',
          'x-tmsystem-request': '1',
        },
      });
      assert.equal(res.headers['access-control-allow-origin'], undefined, `CORS header present on ${ep.method} ${ep.path}`);
      assert.equal(res.headers['access-control-allow-credentials'], undefined);
      assert.equal(res.headers['access-control-allow-methods'], undefined);
    }
  });

  test('Security headers present: CSP frame-ancestors none, nosniff, no-referrer', async () => {
    const res = await rawRequest({
      path: '/',
      headers: { host: `127.0.0.1:${testPort}` },
    });
    assert.equal(res.status, 200);
    assert.match(res.headers['content-security-policy'], /frame-ancestors 'none'/);
    assert.match(res.headers['content-security-policy'], /default-src 'self'/);
    assert.equal(res.headers['x-content-type-options'], 'nosniff');
    assert.equal(res.headers['referrer-policy'], 'no-referrer');
  });

  test('CSRF protection: cross-origin form POST blocked without X-TMSystem-Request', async () => {
    const res = await rawRequest({
      method: 'POST',
      path: '/api/uploads',
      headers: {
        host: `127.0.0.1:${testPort}`,
        origin: 'http://attacker-site.com',
        'content-type': 'application/x-www-form-urlencoded',
      },
    }, 'path=bad');

    assert.equal(res.status, 403);
    assert.equal(res.json.code, 'FORBIDDEN_ORIGIN');
  });

  test('Path jail fuzzing: comprehensive traversal payload rejection', async () => {
    const fuzzPayloads = [
      '../',
      '..%2f',
      '%2e%2e/',
      '%2e%2e%2f',
      '....//',
      '..\\',
      '..%5c',
      '%2e%2e%5c',
      '/etc/shadow',
      'C:\\Windows\\System32',
      '%00/etc/passwd',
      'sub/%00/file',
      '.tmsystem-tmp',
      'sub/.tmsystem-tmp',
      '.tmsystem-tmp/secret',
    ];

    for (const payload of fuzzPayloads) {
      // 1. Files listing
      const listRes = await rawRequest({
        path: `/api/files?path=${encodeURIComponent(payload)}`,
        headers: { host: `127.0.0.1:${testPort}` },
      });
      assert.ok(
        listRes.status === 400 || listRes.status === 404,
        `Expected 400/404 for list payload '${payload}', got ${listRes.status}`
      );

      // 2. Static server
      const staticRes = await rawRequest({
        path: `/${payload}`,
        headers: { host: `127.0.0.1:${testPort}` },
      });
      assert.ok(
        staticRes.status === 400 || staticRes.status === 404,
        `Expected 400/404 for static payload '${payload}', got ${staticRes.status}`
      );
    }
  });

  test('Remote bind refusal: starts only with explicit ALLOW_REMOTE=1', () => {
    assert.throws(() => {
      loadConfig({ HOST: '10.0.0.1' });
    }, /Refusing to bind non-loopback host/);

    assert.throws(() => {
      loadConfig({ HOST: '0.0.0.0', ALLOW_REMOTE: '0' });
    }, /Refusing to bind non-loopback host/);

    const cfg = loadConfig({ HOST: '0.0.0.0', ALLOW_REMOTE: '1' });
    assert.equal(cfg.allowRemote, true);
  });
});
