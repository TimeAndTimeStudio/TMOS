// Owner: Time And Time Studio
// Date: 2026-10-16 11:00 +0700

import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {
  QUALITY_NAMES,
  QUALITY_PRESETS,
  loadConfig,
  normalizeMicGate,
  normalizeMicVolume,
  normalizeNoiseSuppression,
  normalizeQuality,
  normalizeRtmpUrl,
  publicConfig,
  qualityPreset,
  readStreamSettings,
  redactRtmpUrl,
  writeStreamSettings,
} from '../../src/core/config.js';

function withDataDir(fn) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'tms-config-'));
  try {
    return fn(dir);
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
}

test('defaults: port 8654, 1080p30, no RTMP URL', () => {
  withDataDir((dir) => {
    const config = loadConfig({ env: { TMS_DATA_DIR: dir } });
    assert.equal(config.name, 'TMS');
    assert.equal(config.server.port, 8654);
    assert.equal(config.server.host, '127.0.0.1');
    assert.equal(config.paths.configFile, path.join(dir, 'config.json'));
    assert.equal(config.stream.rtmpUrl, null);
    assert.equal(config.stream.quality, '1080p30');
    assert.equal(config.stream.micVolume, 1.5);
    assert.equal(config.stream.micGate, 0);
    assert.equal(config.stream.noiseSuppression, true);
    assert.match(config.log.file, /tms\.log$/);
  });
});

test('environment overrides the config file', () => {
  withDataDir((dir) => {
    fs.writeFileSync(
      path.join(dir, 'config.json'),
      JSON.stringify({ host: '0.0.0.0', port: 9001, log: 'debug' }),
    );
    const config = loadConfig({
      env: { TMS_DATA_DIR: dir, TMS_PORT: '8700', TMS_LOG_LEVEL: 'silent' },
    });
    assert.equal(config.server.port, 8700);
    assert.equal(config.log.level, 'silent');
    assert.equal(config.server.portFromEnv, true);
    assert.equal(config.server.host, '0.0.0.0');
  });
});

test('invalid config file values fail startup with ConfigError', () => {
  withDataDir((dir) => {
    fs.writeFileSync(path.join(dir, 'config.json'), JSON.stringify({ port: 'nope' }));
    assert.throws(() => loadConfig({ env: { TMS_DATA_DIR: dir } }), (err) => {
      assert.equal(err.name, 'ConfigError');
      return true;
    });

    fs.writeFileSync(path.join(dir, 'config.json'), JSON.stringify({ log: 'loud' }));
    assert.throws(() => loadConfig({ env: { TMS_DATA_DIR: dir } }), (err) => {
      assert.equal(err.code, 'CONFIG_ERROR');
      return true;
    });

    fs.writeFileSync(path.join(dir, 'config.json'), '{not json');
    assert.throws(() => loadConfig({ env: { TMS_DATA_DIR: dir } }));
  });
});

test('RTMP only: rtmp:// and rtmps:// pass, everything else is refused', () => {
  assert.equal(normalizeRtmpUrl('rtmp://a.rtmp.youtube.com/live2/KEY'), 'rtmp://a.rtmp.youtube.com/live2/KEY');
  assert.equal(normalizeRtmpUrl('  rtmps://ingest.example.com/app/key  '), 'rtmps://ingest.example.com/app/key');
  assert.equal(normalizeRtmpUrl(''), null);
  assert.equal(normalizeRtmpUrl(null), null);
  assert.equal(normalizeRtmpUrl(undefined), null);

  const schemes = ['http://host/app/key', 'rtsp://host/app', 'srt://host:9000', 'udp://1.2.3.4:1234', 'file:///tmp/x'];
  for (const url of schemes) {
    assert.throws(() => normalizeRtmpUrl(url), (err) => {
      assert.equal(err.code, 'RTMP_ONLY');
      return true;
    }, `expected ${url} to be refused`);
  }

  assert.throws(() => normalizeRtmpUrl('rtmp://'), (err) => err.code === 'RTMP_URL_INVALID');
  assert.throws(() => normalizeRtmpUrl('rtmp://host'), (err) => err.code === 'RTMP_URL_INVALID');
  assert.throws(() => normalizeRtmpUrl('not a url'), (err) => err.code === 'RTMP_URL_INVALID');
  assert.throws(() => normalizeRtmpUrl(42), (err) => err.code === 'VALIDATION_ERROR');
});

test('redactRtmpUrl keeps the app, drops the stream key', () => {
  assert.equal(redactRtmpUrl('rtmp://host/live2/SECRET'), 'rtmp://host/live2/****');
  assert.equal(redactRtmpUrl('rtmps://host:1935/app'), 'rtmps://host:1935/app/****');
  assert.equal(redactRtmpUrl(''), null);
  assert.equal(redactRtmpUrl(':::'), 'rtmp://invalid');
});

test('quality presets are validated by name', () => {
  assert.deepEqual(QUALITY_NAMES, ['1080p30', '1080p60']);
  assert.equal(normalizeQuality('1080p30'), '1080p30');
  assert.equal(normalizeQuality('1080p60'), '1080p60');
  assert.equal(normalizeQuality(undefined), '1080p30');
  assert.equal(normalizeQuality(''), '1080p30');
  assert.throws(() => normalizeQuality('4k120'), (err) => err.code === 'QUALITY_UNKNOWN');

  const preset = qualityPreset('1080p30');
  assert.equal(preset.width, 1920);
  assert.equal(preset.height, 1080);
  assert.equal(preset.fps, 30);
  assert.ok(preset.bitrateKbps > 0);
  assert.ok(Object.isFrozen(QUALITY_PRESETS['1080p30']));
  assert.equal(qualityPreset('1080p60').fps, 60);
  assert.equal(qualityPreset('1080p60').bitrateKbps, qualityPreset('1080p30').bitrateKbps);
});

test('mic volume is an input gain between 0 and 4', () => {
  assert.equal(normalizeMicVolume(0.5), 0.5);
  assert.equal(normalizeMicVolume('0.25'), 0.25);
  assert.equal(normalizeMicVolume(undefined), 1.5);
  assert.equal(normalizeMicVolume(4), 4);
  assert.throws(() => normalizeMicVolume(4.5), (err) => err.code === 'MIC_VOLUME_INVALID');
  assert.throws(() => normalizeMicVolume(-1), (err) => err.code === 'MIC_VOLUME_INVALID');
  assert.throws(() => normalizeMicVolume('loud'), (err) => err.code === 'MIC_VOLUME_INVALID');
});

test('noise suppression defaults on and only accepts a boolean', () => {
  assert.equal(normalizeNoiseSuppression(undefined), true);
  assert.equal(normalizeNoiseSuppression(null), true);
  assert.equal(normalizeNoiseSuppression(false), false);
  assert.equal(normalizeNoiseSuppression(true), true);
  assert.throws(() => normalizeNoiseSuppression('true'), (err) => {
    assert.equal(err.code, 'NOISE_SUPPRESSION_INVALID');
    return true;
  });
  assert.throws(() => normalizeNoiseSuppression(1), (err) => {
    assert.equal(err.code, 'NOISE_SUPPRESSION_INVALID');
    return true;
  });
});

test('sound gate is a meter percent where 0 means off', () => {
  assert.equal(normalizeMicGate(undefined), 0);
  assert.equal(normalizeMicGate(null), 0);
  assert.equal(normalizeMicGate(''), 0);
  assert.equal(normalizeMicGate(35), 35);
  assert.equal(normalizeMicGate('50'), 50);
  assert.equal(normalizeMicGate(100), 100);
  assert.throws(() => normalizeMicGate(101), (err) => err.code === 'MIC_GATE_INVALID');
  assert.throws(() => normalizeMicGate(-1), (err) => err.code === 'MIC_GATE_INVALID');
  assert.throws(() => normalizeMicGate('open'), (err) => err.code === 'MIC_GATE_INVALID');
});

test('stream settings round-trip through config.json', () => {
  withDataDir((dir) => {
    const config = loadConfig({ env: { TMS_DATA_DIR: dir } });

    const saved = writeStreamSettings(config, {
      rtmp: 'rtmp://example.com/live/KEY',
      quality: '1080p60',
      micVolume: 0.4,
      micGate: 30,
      nearVoice: 40,
      noiseSuppression: false,
    });
    assert.deepEqual(saved, {
      rtmpUrl: 'rtmp://example.com/live/KEY',
      quality: '1080p60',
      micVolume: 0.4,
      micGate: 30,
      nearVoice: 40,
      noiseSuppression: false,
    });

    assert.deepEqual(readStreamSettings(config), saved);
    assert.deepEqual(loadConfig({ env: { TMS_DATA_DIR: dir } }).stream, saved);

    // Unknown keys are refused, and the file is left as it was.
    assert.throws(() => writeStreamSettings(config, { output: 'srt://x' }), (err) => {
      assert.equal(err.code, 'SETTING_UNKNOWN');
      return true;
    });
    assert.throws(() => writeStreamSettings(config, { rtmp: 'http://nope' }), (err) => {
      assert.equal(err.code, 'RTMP_ONLY');
      return true;
    });
    assert.equal(readStreamSettings(config).rtmpUrl, 'rtmp://example.com/live/KEY');
  });
});

test('publicConfig exposes no secrets and lists the presets', () => {
  withDataDir((dir) => {
    const config = loadConfig({ env: { TMS_DATA_DIR: dir } });
    const view = publicConfig(config);
    assert.equal(view.name, 'TMS');
    assert.equal(view.version, config.version);
    assert.deepEqual(Object.keys(view.qualityPresets).sort(), [...QUALITY_NAMES].sort());
    const text = JSON.stringify(view);
    assert.ok(!text.includes('SECRET'));
  });
});
