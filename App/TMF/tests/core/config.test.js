// Owner: Time And Time Studio
// Date: 2026-10-11 19:30 +0700

import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { loadConfig, publicConfig } from '../../src/core/config.js';
import { ConfigError } from '../../src/core/errors.js';

function tmpDir() {
  return fs.mkdtempSync(path.join(os.tmpdir(), 'tmf-config-'));
}

function cleanup(dir) {
  fs.rmSync(dir, { recursive: true, force: true });
}

test('loadConfig uses defaults', () => {
  const dir = tmpDir();
  try {
    const config = loadConfig({ env: { TMF_DATA_DIR: dir } });

    assert.equal(config.name, 'TMF');
    assert.equal(config.server.host, '127.0.0.1');
    assert.equal(config.server.port, 8651);
    assert.equal(config.log.level, 'warn');
    assert.equal(config.paths.webDir, path.join(config.projectRoot, 'web'));
    assert.ok(config.paths.dataDir.startsWith(dir));
    assert.ok(Object.isFrozen(config));
  } finally {
    cleanup(dir);
  }
});

test('environment overrides config file', () => {
  const dir = tmpDir();
  try {
    fs.writeFileSync(
      path.join(dir, 'config.json'),
      JSON.stringify({ host: '0.0.0.0', port: 1111, log: 'debug' })
    );

    const fromFile = loadConfig({ env: { TMF_DATA_DIR: dir } });
    assert.equal(fromFile.server.host, '0.0.0.0');
    assert.equal(fromFile.server.port, 1111);
    assert.equal(fromFile.log.level, 'debug');

    const fromEnv = loadConfig({ env: { TMF_DATA_DIR: dir, TMF_PORT: '9999', TMF_LOG_LEVEL: 'warn' } });
    assert.equal(fromEnv.server.port, 9999);
    assert.equal(fromEnv.log.level, 'warn');
  } finally {
    cleanup(dir);
  }
});

test('invalid values raise ConfigError', () => {
  const dir = tmpDir();
  try {
    assert.throws(() => loadConfig({ env: { TMF_DATA_DIR: dir, TMF_PORT: 'abc' } }), ConfigError);
    assert.throws(() => loadConfig({ env: { TMF_DATA_DIR: dir, TMF_PORT: '70000' } }), ConfigError);
    assert.throws(() => loadConfig({ env: { TMF_DATA_DIR: dir, TMF_LOG_LEVEL: 'loud' } }), ConfigError);
    assert.throws(() => loadConfig({ env: { TMF_DATA_DIR: dir, TMF_HOST: '' } }), ConfigError);

    fs.writeFileSync(path.join(dir, 'config.json'), '{ not json');
    assert.throws(() => loadConfig({ env: { TMF_DATA_DIR: dir } }), ConfigError);
  } finally {
    cleanup(dir);
  }
});

test('port 0 is allowed for tests', () => {
  const dir = tmpDir();
  try {
    const config = loadConfig({ env: { TMF_DATA_DIR: dir, TMF_PORT: '0' } });
    assert.equal(config.server.port, 0);
  } finally {
    cleanup(dir);
  }
});

test('publicConfig exposes only the safe subset', () => {
  const dir = tmpDir();
  try {
    const config = loadConfig({ env: { TMF_DATA_DIR: dir } });
    const view = publicConfig(config);
    const json = JSON.stringify(view);

    assert.equal(view.name, 'TMF');
    assert.equal(view.version, config.version);
    assert.ok(json.includes(dir));
    assert.equal(typeof view.log, 'string', 'the log level is a flat string, not a group');
    assert.ok(!json.includes('tmf.log'), 'the log file path must stay private');
    assert.ok(!('projectRoot' in view));
    assert.ok(!json.includes('configFile'));
  } finally {
    cleanup(dir);
  }
});
