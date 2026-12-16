// Owner: Time And Time Studio
// Date: 2026-10-11 19:30 +0700

import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = fileURLToPath(new URL('../..', import.meta.url));
const SRC = path.join(ROOT, 'src');
const WEB = path.join(ROOT, 'web');

function walk(dir, filter) {
  const out = [];
  for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
    const abs = path.join(dir, entry.name);
    if (entry.isDirectory()) out.push(...walk(abs, filter));
    else if (filter(abs)) out.push(abs);
  }
  return out;
}

const IMPORT_RE = /(?:^|\n)\s*(?:import|export)[^'"\n]*?from\s+['"]([^'"]+)['"]/g;

test('rules 1-2: no npm dependencies and only built-in or relative imports', () => {
  const version = fs.readFileSync(path.join(ROOT, 'APP_VERSION'), 'utf8').trim();
  assert.match(version, /^\d+\.\d+\.\d+$/, 'application version must be semantic');

  for (const file of walk(SRC, (abs) => abs.endsWith('.js'))) {
    const source = fs.readFileSync(file, 'utf8');
    for (const match of source.matchAll(IMPORT_RE)) {
      const spec = match[1];
      const ok =
        spec.startsWith('node:') ||
        spec.startsWith('./') ||
        spec.startsWith('../') ||
        spec.startsWith('/');
      assert.ok(ok, `${path.relative(ROOT, file)} imports a non-builtin module: ${spec}`);
    }
  }
});

test('rules 3-4: web UI is self-contained vanilla HTML/CSS/JS', () => {
  for (const page of ['index.html', 'viewer.html']) {
    const html = fs.readFileSync(path.join(WEB, page), 'utf8');
    const externalTag = /(?:src|href)\s*=\s*["']https?:\/\//i;
    const stripped = html.replace(/<a\s[^>]*href\s*=\s*["']https?:\/\/[^"']*["'][^>]*>/gi, '');
    assert.ok(!externalTag.test(stripped), `no external scripts/stylesheets/links in ${page}`);
    assert.ok(!/<script[^>]+src=["']https?:/i.test(html), `scripts must be served from self in ${page}`);
  }

  for (const jsFile of walk(path.join(WEB, 'js'), (abs) => abs.endsWith('.js'))) {
    const app = fs.readFileSync(jsFile, 'utf8');
    assert.ok(!/from\s+["'](?:react|vue|svelte|jquery|axios)/i.test(app), 'no UI frameworks');
    for (const match of app.matchAll(/fetch\(\s*["'`]([^"'`]+)/g)) {
      const target = match[1];
      assert.ok(
        target.startsWith('/') || target.startsWith('${') || target === '',
        `fetch target must be same-origin: ${target}`
      );
    }
  }
});

test('rule 20: code never creates symlinks or hard links', () => {
  for (const file of walk(SRC, (abs) => abs.endsWith('.js'))) {
    const source = fs.readFileSync(file, 'utf8');
    assert.ok(!/\bfs\.symlinkSync\s*\(/.test(source), `${path.relative(ROOT, file)} uses fs.symlinkSync`);
    assert.ok(!/\bsymlinkSync\s*\(/.test(source), `${path.relative(ROOT, file)} uses symlinkSync`);
    assert.ok(!/\blinkSync\s*\(/.test(source), `${path.relative(ROOT, file)} uses linkSync (hard link)`);
    assert.ok(
      !/\.symlink\s*\(/.test(source) && !/\bfsPromises\.symlink/.test(source),
      `${path.relative(ROOT, file)} calls promise symlink`
    );
  }
});

test('rule 31: linux only — no win32 or darwin code paths', () => {
  const platform = fs.readFileSync(path.join(SRC, 'core', 'platform.js'), 'utf8');
  assert.match(platform, /UNSUPPORTED_PLATFORM/);
  assert.match(platform, /'linux'/);

  for (const file of walk(SRC, (abs) => abs.endsWith('.js'))) {
    const source = fs.readFileSync(file, 'utf8');
    assert.ok(!/['"]win32['"]/.test(source), `${path.relative(ROOT, file)} contains a win32 branch`);
    assert.ok(!/['"]darwin['"]/.test(source), `${path.relative(ROOT, file)} contains a darwin branch`);
  }
});
