// TMSystem — TMT Copy & 4 Edits Verification Test
// Date: 2026-11-16

import { test, describe } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const ROOT = path.resolve(__dirname, '..');

describe('TMT Copy & Edits Verification', () => {
  test('tmt/ directory structure is intact', async () => {
    const statSrc = await fs.stat(path.join(ROOT, 'tmt', 'src'));
    assert.ok(statSrc.isDirectory());

    const statWeb = await fs.stat(path.join(ROOT, 'tmt', 'web'));
    assert.ok(statWeb.isDirectory());

    const statPty = await fs.stat(path.join(ROOT, 'tmt', 'bin', 'pty_helper'));
    assert.ok(statPty.isFile());

    const statVer = await fs.stat(path.join(ROOT, 'tmt', 'APP_VERSION'));
    assert.ok(statVer.isFile());
  });

  test('tmt/web/js/app.js contains all 4 documented edits', async () => {
    const content = await fs.readFile(path.join(ROOT, 'tmt', 'web', 'js', 'app.js'), 'utf8');

    // Edit 1: api() prefixes with /tmt
    assert.match(content, /fetch\(['"]\/tmt['"]\s*\+\s*path/);

    // Edit 2: EventSource prefixes with /tmt
    assert.match(content, /new\s+EventSource\([`'"]\/tmt\/api\/terminal/);

    // Edit 3: DELETE fetches prefix with /tmt
    const deleteMatches = content.match(/fetch\([`'"]\/tmt\/api\/terminal\/\$\{sessionId\}[`'"],\s*\{\s*method:\s*['"]DELETE['"]/g);
    assert.ok(deleteMatches && deleteMatches.length === 2, 'Found both /tmt DELETE fetches');

    // Edit 4: createSession reads cwd and command query parameters
    assert.match(content, /urlParams\.get\(['"]cwd['"]\)/);
    assert.match(content, /urlParams\.get\(['"]command['"]\)/);
    assert.match(content, /queryCwd\s*\|\|\s*queryCmd/);
  });
});
