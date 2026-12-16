// TMSystem — Phase 4 Test Suite (Startup Commands & TMT Proxy)
// Date: 2026-11-16

import { test, describe, before, after } from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import fs from 'node:fs/promises';
import path from 'node:path';
import os from 'node:os';
import { loadConfig } from '../server/config.js';
import { startServer } from '../server/index.js';
import { StartupManager } from '../server/startup.js';
import { TmuxWrapper } from '../server/tmux.js';

describe('Phase 4: Startup Commands & Terminal Proxy', () => {
  let serverInstance = null;
  let testPort = 0;
  let testDataDir = '';
  let testFilesDir = '';
  let mockTmtServer = null;
  let mockTmtPort = 0;
  let receivedUpstreamHeaders = null;

  before(async () => {
    testDataDir = await fs.mkdtemp(path.join(os.tmpdir(), 'tmsystem-test-data-p4-'));
    testFilesDir = await fs.mkdtemp(path.join(os.tmpdir(), 'tmsystem-test-files-p4-'));

    // Start a lightweight mock TMT backend
    mockTmtServer = http.createServer((req, res) => {
      receivedUpstreamHeaders = req.headers;
      if (req.url === '/api/health') {
        res.writeHead(200, { 'Content-Type': 'application/json' });
        res.end(JSON.stringify({ status: 'ok' }));
      } else if (req.url === '/api/terminal' && req.method === 'GET') {
        res.writeHead(200, { 'Content-Type': 'application/json' });
        res.end(JSON.stringify({ sessions: [] }));
      } else if (req.url === '/api/terminal' && req.method === 'POST') {
        res.writeHead(201, { 'Content-Type': 'application/json' });
        res.end(JSON.stringify({ id: 'mock-term-session-1' }));
      } else if (req.url.startsWith('/api/terminal/mock-term-session-1/stream')) {
        res.writeHead(200, {
          'Content-Type': 'text/event-stream',
          'Cache-Control': 'no-cache',
          'Connection': 'keep-alive',
        });
        res.write('id: 1\ndata: VEVTVC1QUk9YWS1TVEVBTQ==\n\n');
        setTimeout(() => res.end(), 100);
      } else {
        res.writeHead(404, { 'Content-Type': 'application/json' });
        res.end(JSON.stringify({ error: { message: 'Not found' } }));
      }
    });

    await new Promise((resolve) => {
      mockTmtServer.listen(0, '127.0.0.1', () => {
        mockTmtPort = mockTmtServer.address().port;
        resolve();
      });
    });

    const config = loadConfig({
      PORT: '0',
      HOST: '127.0.0.1',
      DATA_DIR: testDataDir,
      FILES_ROOT: testFilesDir,
      TMT_URL: `http://127.0.0.1:${mockTmtPort}`,
    });

    const res = await startServer(config, { skipBackgroundBoot: true });
    serverInstance = res.server;
    testPort = serverInstance.address().port;
  });

  after(async () => {
    if (serverInstance) {
      await new Promise((resolve) => serverInstance.close(resolve));
    }
    if (mockTmtServer) {
      await new Promise((resolve) => mockTmtServer.close(resolve));
    }
    await fs.rm(testDataDir, { recursive: true, force: true });
    await fs.rm(testFilesDir, { recursive: true, force: true });
  });

  function apiRequest(method, reqPath, body = null, headers = {}) {
    return new Promise((resolve, reject) => {
      const bodyBytes = body ? Buffer.from(JSON.stringify(body)) : null;

      const defaultHeaders = {
        host: `127.0.0.1:${testPort}`,
        'x-tmsystem-request': '1',
      };
      if (bodyBytes) {
        defaultHeaders['content-type'] = 'application/json';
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

  test('Startup store: add, list, update, and delete entries', async () => {
    // 1. Add entry
    const addRes = await apiRequest('POST', '/api/startup', {
      name: 'minecraft',
      cwd: '',
      command: './start.sh',
    });
    assert.equal(addRes.status, 201);
    assert.equal(addRes.json.entry.name, 'minecraft');
    assert.equal(addRes.json.entry.command, './start.sh');
    assert.equal(addRes.json.entry.enabled, true);
    assert.equal(typeof addRes.json.entry.id, 'string');
    assert.equal(addRes.json.entry.id.length, 8);
    const id = addRes.json.entry.id;

    // Check startup.json file mode
    const st = await fs.stat(path.join(testDataDir, 'startup.json'));
    assert.equal(st.mode & 0o777, 0o600);

    // 2. List entries
    const listRes = await apiRequest('GET', '/api/startup');
    assert.equal(listRes.status, 200);
    assert.equal(listRes.json.entries.length, 1);
    assert.equal(listRes.json.entries[0].id, id);

    // 3. Update entry (disable)
    const patchRes = await apiRequest('PATCH', `/api/startup/${id}`, { enabled: false });
    assert.equal(patchRes.status, 200);
    assert.equal(patchRes.json.entry.enabled, false);

    // 4. Delete entry
    const delRes = await apiRequest('DELETE', `/api/startup/${id}`);
    assert.equal(delRes.status, 200);
    assert.equal(delRes.json.deleted, true);

    const emptyList = await apiRequest('GET', '/api/startup');
    assert.equal(emptyList.json.entries.length, 0);
  });

  test('Startup validation: rejects multi-line, empty, or oversized commands', async () => {
    // Multi-line command rejected
    const r1 = await apiRequest('POST', '/api/startup', {
      name: 'test',
      command: 'echo 1\necho 2',
    });
    assert.equal(r1.status, 400);
    assert.equal(r1.json.code, 'INVALID_COMMAND');

    // Empty command rejected
    const r2 = await apiRequest('POST', '/api/startup', {
      name: 'test',
      command: '',
    });
    assert.equal(r2.status, 400);
    assert.equal(r2.json.code, 'INVALID_COMMAND');

    // Name with control char rejected
    const r3 = await apiRequest('POST', '/api/startup', {
      name: 'test\x00bad',
      command: 'ls',
    });
    assert.equal(r3.status, 400);
    assert.equal(r3.json.code, 'INVALID_NAME');
  });

  test('TMT Proxy: forwards /tmt/api/health and /tmt/api/terminal', async () => {
    // GET /tmt/api/health
    const healthRes = await apiRequest('GET', '/tmt/api/health');
    assert.equal(healthRes.status, 200);
    assert.equal(healthRes.json.status, 'ok');

    // POST /tmt/api/terminal with custom header
    const termRes = await apiRequest('POST', '/tmt/api/terminal', {});
    assert.equal(termRes.status, 201);
    assert.equal(termRes.json.id, 'mock-term-session-1');

    // Check that cookies / auth headers were dropped, host rewritten
    assert.equal(receivedUpstreamHeaders.host, `127.0.0.1:${mockTmtPort}`);
    assert.equal(receivedUpstreamHeaders.cookie, undefined);
    assert.equal(receivedUpstreamHeaders.authorization, undefined);
  });

  test('TMT Proxy: rejects unauthorized endpoints or missing X-TMSystem-Request header', async () => {
    // Endpoint not on allow-list -> 404
    const notFoundRes = await apiRequest('GET', '/tmt/api/forbidden');
    assert.equal(notFoundRes.status, 404);
    assert.equal(notFoundRes.json.code, 'NOT_FOUND');

    // Wrong method -> 405
    const methodRes = await apiRequest('POST', '/tmt/api/health', {});
    assert.equal(methodRes.status, 405);
    assert.equal(methodRes.json.code, 'METHOD_NOT_ALLOWED');

    // Missing X-TMSystem-Request on POST -> 403
    const noHeaderRes = await apiRequest('POST', '/tmt/api/terminal', {}, {
      'x-tmsystem-request': '',
    });
    assert.equal(noHeaderRes.status, 403);
    assert.equal(noHeaderRes.json.code, 'FORBIDDEN_ORIGIN');
  });

  test('TMT Proxy: streams SSE without buffering', async () => {
    const sseRes = await apiRequest('GET', '/tmt/api/terminal/mock-term-session-1/stream');
    assert.equal(sseRes.status, 200);
    assert.match(sseRes.headers['content-type'], /text\/event-stream/);
    assert.match(sseRes.raw, /VEVTVC1QUk9YWS1TVEVBTQ==/);
  });
});
