import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawnSync } from 'node:child_process';

const checker = path.resolve('App/TMS/scripts/check-ffmpeg-runtime.sh');
const tag = 'n8.1.3';
const commit = '1041abdc962f4cc4f394aa8de9dc5236c0c3b9e7';

function fixture() {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'tms-ffmpeg-runtime-'));
  const bin = path.join(root, 'bin');
  fs.mkdirSync(bin);
  const ffmpeg = path.join(root, 'ffmpeg');
  const media = path.join(root, 'tms-kms-media');
  const manifest = path.join(root, 'media-stack-versions.txt');
  fs.writeFileSync(ffmpeg, `#!/usr/bin/env bash
[[ "\${LD_LIBRARY_PATH:-}" == /usr/lib64:/usr/lib && ! -v LD_PRELOAD && ! -v LD_AUDIT && ! -v LD_ORIGIN_PATH ]] || exit 91
printf 'ffmpeg version %s\\n' "\${TMS_FIXTURE_FFMPEG_VERSION:-${tag}}"
`);
  fs.chmodSync(ffmpeg, 0o755);
  fs.writeFileSync(media, `#!/usr/bin/env bash
[[ "\${LD_LIBRARY_PATH:-}" == /usr/lib64:/usr/lib && ! -v LD_PRELOAD && ! -v LD_AUDIT && ! -v LD_ORIGIN_PATH ]] || exit 91
printf '%s\\n' "TMS_KMS_MEDIA_PROTOCOL=4 preview=\${TMS_FIXTURE_PREVIEW_PROTOCOL:-2} ffmpeg_tag=\${TMS_FIXTURE_MEDIA_TAG:-${tag}} ffmpeg_commit=\${TMS_FIXTURE_MEDIA_COMMIT:-${commit}} libavcodec=62 libavfilter=11 libavformat=62 gpu_abi=\${TMS_FIXTURE_GPU_ABI:-3}"
`);
  fs.chmodSync(media, 0o755);
  fs.writeFileSync(manifest, `FFmpeg: FFmpeg/FFmpeg ${tag} (${commit})\n`);
  const rpm = path.join(bin, 'rpm');
  fs.writeFileSync(rpm, `#!/usr/bin/env bash
case "$4" in
  */ffmpeg) printf '%s\\n' "\${TMS_FIXTURE_FFMPEG_OWNER:-tmos-ffmpeg}" ;;
  *) if [[ "$4" == "\${TMS_FIXTURE_BAD_LIBRARY:-}" ]]; then printf '%s\\n' ffmpeg-free; else printf '%s\\n' tmos-ffmpeg; fi ;;
esac
`);
  fs.chmodSync(rpm, 0o755);
  const ldd = path.join(bin, 'ldd');
  const library = name => path.join(root, name);
  fs.writeFileSync(ldd, `#!/usr/bin/env bash
[[ "\${LD_LIBRARY_PATH:-}" == /usr/lib64:/usr/lib && ! -v LD_PRELOAD && ! -v LD_AUDIT && ! -v LD_ORIGIN_PATH ]] || exit 91
cat <<'OUTPUT'
libavcodec.so.62 => ${library('libavcodec.so.62')} (0x0001)
libavfilter.so.11 => ${library('libavfilter.so.11')} (0x0002)
libavformat.so.62 => ${library('libavformat.so.62')} (0x0003)
libavutil.so.60 => ${library('libavutil.so.60')} (0x0004)
libswresample.so.6 => ${library('libswresample.so.6')} (0x0005)
libswscale.so.9 => ${library('libswscale.so.9')} (0x0006)
OUTPUT
`);
  fs.chmodSync(ldd, 0o755);
  for (const name of ['libavcodec.so.62', 'libavfilter.so.11', 'libavformat.so.62', 'libavutil.so.60', 'libswresample.so.6', 'libswscale.so.9'])
    fs.writeFileSync(path.join(root, name), 'fixture');
  const run = (extra = {}, gpuAbi = null) => spawnSync(checker, [ffmpeg, media, ...(gpuAbi === null ? [] : [gpuAbi])], {
    encoding: 'utf8', env: {
      ...process.env,
      TMS_RPM_QUERY: rpm,
      TMS_LDD: ldd,
      TMS_FFMPEG_MANIFEST: manifest,
      ...extra,
    },
  });
  return { root, run };
}

test('runtime guard accepts matching TMOS FFmpeg executable, manifest, and native libraries with sanitized loader paths', () => {
  const f = fixture();
  try {
    const result = f.run({ LD_LIBRARY_PATH: '/untrusted/ffmpeg', LD_PRELOAD: '/unused/preload.so', LD_AUDIT: '/unused/audit.so', LD_ORIGIN_PATH: '/untrusted/origin' });
    assert.equal(result.status, 0, result.stderr);
    assert.match(result.stdout, /n8\.1\.3/);
    assert.match(result.stdout, new RegExp(commit));
  } finally { fs.rmSync(f.root, { recursive: true, force: true }); }
});

test('runtime guard rejects a non-TMOS ffmpeg executable package', () => {
  const f = fixture();
  try {
    const result = f.run({ TMS_FIXTURE_FFMPEG_OWNER: 'ffmpeg-free' });
    assert.notEqual(result.status, 0);
    assert.match(result.stderr, /expected tmos-ffmpeg/);
  } finally { fs.rmSync(f.root, { recursive: true, force: true }); }
});

test('runtime guard rejects a media engine built against another FFmpeg tag', () => {
  const f = fixture();
  try {
    const result = f.run({ TMS_FIXTURE_MEDIA_TAG: 'n8.1.2' });
    assert.notEqual(result.status, 0);
    assert.match(result.stderr, /but the media engine was built for n8\.1\.2/);
  } finally { fs.rmSync(f.root, { recursive: true, force: true }); }
});

test('runtime guard rejects an FFmpeg package manifest from another source commit', () => {
  const f = fixture();
  try {
    const result = f.run({ TMS_FIXTURE_MEDIA_COMMIT: 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa' });
    assert.notEqual(result.status, 0);
    assert.match(result.stderr, /build identity does not match media engine/);
  } finally { fs.rmSync(f.root, { recursive: true, force: true }); }
});

test('runtime guard rejects a libav library loaded from another package', () => {
  const f = fixture();
  try {
    const result = f.run({ TMS_FIXTURE_BAD_LIBRARY: path.join(f.root, 'libavfilter.so.11') });
    assert.notEqual(result.status, 0);
    assert.match(result.stderr, /expected tmos-ffmpeg/);
  } finally { fs.rmSync(f.root, { recursive: true, force: true }); }
});

test('runtime guard also rejects a transitive libav library loaded from another package', () => {
  const f = fixture();
  try {
    const result = f.run({ TMS_FIXTURE_BAD_LIBRARY: path.join(f.root, 'libswscale.so.9') });
    assert.notEqual(result.status, 0);
    assert.match(result.stderr, /libswscale\.so\.9.*expected tmos-ffmpeg/);
  } finally { fs.rmSync(f.root, { recursive: true, force: true }); }
});


test('runtime guard rejects stale compositor code even when the FFmpeg identity matches', () => {
  const f = fixture();
  try {
    assert.equal(f.run({}, '3').status, 0);
    const stale = f.run({ TMS_FIXTURE_GPU_ABI: '2' }, '3');
    assert.notEqual(stale.status, 0);
    assert.match(stale.stderr, /compositor ABI is incompatible/);
  } finally { fs.rmSync(f.root, { recursive: true, force: true }); }
});


test('runtime guard rejects an old preview wire protocol with a matching GPU ABI', () => {
  const f = fixture();
  try {
    const stale = f.run({ TMS_FIXTURE_PREVIEW_PROTOCOL: '1' }, '3');
    assert.notEqual(stale.status, 0);
    assert.match(stale.stderr, /preview protocol is incompatible/);
  } finally { fs.rmSync(f.root, { recursive: true, force: true }); }
});
