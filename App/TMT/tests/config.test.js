// Owner: Time And Time Studio
// Date: 2026-10-15 15:40 +0700

import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { loadConfig, publicConfig, DEFAULT_DATA_DIR, VERSION } from '../src/core/config.js';

function tmpDataDir(t) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'tmt-config-'));
  t.after(() => fs.rmSync(dir, { recursive: true, force: true }));
  return dir;
}

test('defaults: TMT identity, port 8655, ~/.tmt data dir', (t) => {
  const dataDir = tmpDataDir(t);
  const config = loadConfig({ env: { TMT_DATA_DIR: dataDir } });

  assert.equal(config.name, 'TMT');
  assert.equal(config.fullName, 'TMT — Time Mini Terminal');
  assert.equal(config.version, VERSION);
  assert.equal(config.server.host, '127.0.0.1');
  assert.equal(config.server.port, 8655);
  assert.equal(config.server.hostFromEnv, false);
  assert.equal(config.log.level, 'warn');
  assert.equal(config.log.file, path.join(dataDir, 'logs', 'tmt.log'));
  assert.equal(config.terminal.backend, 'auto');
  assert.equal(config.terminal.term, 'xterm-256color');
  assert.equal(config.terminal.shell, null);
  assert.match(DEFAULT_DATA_DIR, /\.tmt$/);
  assert.ok(config.paths.webDir.endsWith(path.join('web')));
  assert.ok(config.paths.ptyHelperSource.endsWith('pty_helper.c'));
  // prebuilt ./bin/pty_helper when present, otherwise built into the data dir
  assert.match(config.paths.ptyHelperBin, /bin[\\/]pty_helper$/);
});

test('TMT_* environment overrides win', (t) => {
  const dataDir = tmpDataDir(t);
  const config = loadConfig({
    env: {
      TMT_DATA_DIR: dataDir,
      TMT_HOST: '0.0.0.0',
      TMT_PORT: '9011',
      TMT_LOG_LEVEL: 'debug',
      TMT_BACKEND: 'pty',
      TMT_SHELL: '/bin/zsh',
      TMT_TERM: 'screen-256color',
    },
  });

  assert.equal(config.server.host, '0.0.0.0');
  assert.equal(config.server.port, 9011);
  assert.equal(config.server.hostFromEnv, true);
  assert.equal(config.server.portFromEnv, true);
  assert.equal(config.log.level, 'debug');
  assert.equal(config.log.fromEnv, true);
  assert.equal(config.terminal.backend, 'pty');
  assert.equal(config.terminal.shell, '/bin/zsh');
  assert.equal(config.terminal.term, 'screen-256color');
});

test('config.json supplies defaults the environment can still beat', (t) => {
  const dataDir = tmpDataDir(t);
  fs.writeFileSync(path.join(dataDir, 'config.json'), JSON.stringify({ port: 7777, log: 'info', backend: 'pty' }));

  const fromFile = loadConfig({ env: { TMT_DATA_DIR: dataDir } });
  assert.equal(fromFile.server.port, 7777);
  assert.equal(fromFile.log.level, 'info');
  assert.equal(fromFile.terminal.backend, 'pty');

  const beaten = loadConfig({ env: { TMT_DATA_DIR: dataDir, TMT_PORT: '8888' } });
  assert.equal(beaten.server.port, 8888);
});

test('invalid values are rejected with a config error', (t) => {
  const dataDir = tmpDataDir(t);

  assert.throws(() => loadConfig({ env: { TMT_DATA_DIR: dataDir, TMT_PORT: 'nope' } }), /port must be an integer/);
  assert.throws(() => loadConfig({ env: { TMT_DATA_DIR: dataDir, TMT_LOG_LEVEL: 'loud' } }), /log must be one of/);
  assert.throws(() => loadConfig({ env: { TMT_DATA_DIR: dataDir, TMT_BACKEND: 'kernel' } }), /backend must be one of/);
  // The pipe fallback was removed; it must be rejected, not silently accepted.
  assert.throws(() => loadConfig({ env: { TMT_DATA_DIR: dataDir, TMT_BACKEND: 'pipe' } }), /backend must be one of/);

  fs.writeFileSync(path.join(dataDir, 'config.json'), '{not json');
  assert.throws(() => loadConfig({ env: { TMT_DATA_DIR: dataDir } }), /Invalid JSON/);
});

test('publicConfig exposes the safe surface only', (t) => {
  const dataDir = tmpDataDir(t);
  const config = loadConfig({ env: { TMT_DATA_DIR: dataDir, TMT_PORT: '0' } });
  const view = publicConfig(config);

  assert.equal(view.name, 'TMT');
  assert.equal(view.port, 0);
  assert.ok(view.paths.dataDir);
  assert.ok(view.paths.logsDir);
  const json = JSON.stringify(view);
  assert.ok(!/password|secret|token|cookie/i.test(json));
  assert.ok(!json.includes('ptyHelper'), 'helper path is server-internal');
});
