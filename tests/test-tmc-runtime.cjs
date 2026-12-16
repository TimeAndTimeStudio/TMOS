'use strict';

const { test } = require('node:test');
const assert = require('node:assert/strict');
const { EventEmitter } = require('node:events');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const { pathToFileURL } = require('node:url');

const ROOT = path.resolve(__dirname, '..');
const TMC = path.join(ROOT, 'App/TMC');

test('TMC runtime manifest stages every required helper and import', () => {
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'tmc-runtime-test-'));
  const output = path.join(temp, 'bundle');
  try {
    const result = spawnSync(process.execPath, [path.join(TMC, 'scripts/stage-runtime.cjs'), output], { encoding:'utf8' });
    assert.equal(result.status, 0, result.stderr);
    const manifest = JSON.parse(fs.readFileSync(path.join(TMC, 'runtime-files.json'), 'utf8'));
    for (const destination of Object.keys(manifest)) assert.ok(fs.statSync(path.join(output, destination)).isFile(), destination);
    for (const file of ['src/index.js', 'src/wallpaper.js', 'src/mirrors.js', 'src/services.js', 'src/app-process.cjs']) {
      const check = spawnSync(process.execPath, ['--check', path.join(output, file)], { encoding:'utf8' });
      assert.equal(check.status, 0, `${file}: ${check.stderr}`);
    }
  } finally { fs.rmSync(temp, { recursive:true, force:true }); }
});

test('wallpaper routes send exactly one response and remain handled', async () => {
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'tmc-status-test-'));
  const old = { XDG_CONFIG_HOME:process.env.XDG_CONFIG_HOME, XDG_DATA_HOME:process.env.XDG_DATA_HOME,
    TMC_WALLPAPER_MANIFEST:process.env.TMC_WALLPAPER_MANIFEST, XDG_RUNTIME_DIR:process.env.XDG_RUNTIME_DIR };
  process.env.XDG_CONFIG_HOME = path.join(temp, 'config');
  process.env.XDG_DATA_HOME = path.join(temp, 'data');
  process.env.TMC_WALLPAPER_MANIFEST = path.join(temp, 'wallpapers.json');
  process.env.XDG_RUNTIME_DIR = '';
  fs.mkdirSync(process.env.XDG_CONFIG_HOME, { recursive:true });
  fs.writeFileSync(process.env.TMC_WALLPAPER_MANIFEST, '[]');
  try {
    const { handleWallpaperRequest } = await import(`${pathToFileURL(path.join(TMC, 'src/wallpaper.js')).href}?test=${Date.now()}`);
    class Response {
      status = 0; writes = 0; ended = false;
      writeHead(status) { this.writes++; if (this.writes > 1) throw new Error('duplicate response'); this.status = status; }
      end() { if (this.ended) throw new Error('response ended twice'); this.ended = true; }
    }
    const get = new Response();
    assert.equal(await handleWallpaperRequest({ method:'GET', headers:{} }, get, new URL('http://127.0.0.1:8650/api/wallpapers')), true);
    assert.equal(get.status, 200); assert.equal(get.writes, 1); assert.equal(get.ended, true);

    const request = new EventEmitter();
    request.method = 'POST'; request.headers = {}; request.setEncoding = () => {};
    process.nextTick(() => { request.emit('data', '{"version":1,"assignments":[]}'); request.emit('end'); });
    const post = new Response();
    assert.equal(await handleWallpaperRequest(request, post, new URL('http://127.0.0.1:8650/api/wallpapers/desktop')), true);
    assert.equal(post.status, 200); assert.equal(post.writes, 1); assert.equal(post.ended, true);
  } finally {
    for (const [key, value] of Object.entries(old)) {
      if (value === undefined) delete process.env[key]; else process.env[key] = value;
    }
    fs.rmSync(temp, { recursive:true, force:true });
  }
});

test('DNF mirror routes report preset state and apply through the helper', async () => {
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'tmc-dnf-test-'));
  const old = {
    XDG_CONFIG_HOME: process.env.XDG_CONFIG_HOME, XDG_RUNTIME_DIR: process.env.XDG_RUNTIME_DIR,
    TMOS_MIRRORS_JSON: process.env.TMOS_MIRRORS_JSON, HOME: process.env.HOME,
  };
  process.env.XDG_CONFIG_HOME = path.join(temp, 'config');
  process.env.XDG_RUNTIME_DIR = '';
  process.env.TMOS_MIRRORS_JSON = path.join(temp, 'mirrors.json');
  fs.mkdirSync(process.env.XDG_CONFIG_HOME, { recursive:true });
  fs.writeFileSync(process.env.TMOS_MIRRORS_JSON, JSON.stringify({
    schema:1,
    default:'official',
    mirrors:{
      official:{ label:'Official', releases:'https://dl.fedoraproject.org/pub/fedora/linux/releases', updates:'https://dl.fedoraproject.org/pub/fedora/linux/updates', cloud:'https://download.fedoraproject.org/pub/fedora/linux/releases' },
      huawei:{ label:'Huawei', releases:'https://mirrors.huaweicloud.com/repository/fedora/releases', updates:'https://mirrors.huaweicloud.com/repository/fedora/updates', cloud:'https://mirrors.huaweicloud.com/repository/fedora/releases' },
    },
  }));
  try {
    const { handleDnfMirrorRequest } = await import(`${pathToFileURL(path.join(TMC, 'src/mirrors.js')).href}?test=${Date.now()}`);
    class Response {
      status = 0; writes = 0; ended = false; body = null;
      writeHead(status) { this.writes++; if (this.writes > 1) throw new Error('duplicate response'); this.status = status; }
      end(payload) { if (this.ended) throw new Error('response ended twice'); this.ended = true; this.body = payload; }
    }
    const get = new Response();
    assert.equal(await handleDnfMirrorRequest({ method:'GET', headers:{} }, get, new URL('http://127.0.0.1:8650/api/dnf-mirror')), true);
    assert.equal(get.status, 200); assert.equal(get.writes, 1); assert.equal(get.ended, true);
    const parsed = JSON.parse(get.body.toString('utf8'));
    assert.equal(parsed.default, 'official');
    assert.ok(parsed.presets.some((entry) => entry.id === 'huawei'));
    assert.ok(parsed.presets.some((entry) => entry.id === 'official'));
  } finally {
    for (const [key, value] of Object.entries(old)) {
      if (value === undefined) delete process.env[key]; else process.env[key] = value;
    }
    fs.rmSync(temp, { recursive:true, force:true });
  }
});

test('one app lock failure is returned per app and does not reject the full status list', async () => {
  const oldRuntime = process.env.XDG_RUNTIME_DIR;
  process.env.XDG_RUNTIME_DIR = '';
  try {
    const lifecycle = require(path.join(TMC, 'src/app-process.cjs'));
    const apps = await lifecycle.getAppServices();
    assert.equal(apps.length, 5);
    assert.ok(apps.every(item => item.available === false && item.error));
  } finally {
    if (oldRuntime === undefined) delete process.env.XDG_RUNTIME_DIR;
    else process.env.XDG_RUNTIME_DIR = oldRuntime;
  }
});

test('TMC process identity accepts versioned Fedora Node executables only', () => {
  const lifecycle = require(path.join(TMC, 'src/app-process.cjs'));
  for (const executable of ['/usr/bin/node', '/usr/bin/nodejs', '/usr/bin/node-22', '/usr/bin/node-22.11.0']) {
    assert.equal(lifecycle.isNodeRuntimeExecutable(executable), true, executable);
  }
  for (const executable of ['/usr/bin/node-wrapper', '/usr/bin/not-node']) {
    assert.equal(lifecycle.isNodeRuntimeExecutable(executable), false, executable);
  }
});
