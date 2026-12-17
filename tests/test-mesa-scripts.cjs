'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const crypto = require('node:crypto');
const { spawnSync } = require('node:child_process');

const ROOT = path.resolve(__dirname, '..');
const TEMP = fs.mkdtempSync(path.join(os.tmpdir(), 'tmos-mesa-test-'));
test.after(() => fs.rmSync(TEMP, { recursive: true, force: true }));

function run(command, args, options = {}) {
  const result = spawnSync(command, args, { encoding: 'utf8', ...options });
  if (result.error) throw result.error;
  return result;
}

test('Mesa version resolver selects the newest stable numeric release tag', () => {
  const bin = path.join(TEMP, 'bin');
  fs.mkdirSync(bin, { recursive: true });
  const fakeGit = path.join(bin, 'git');
  fs.writeFileSync(fakeGit, `#!/usr/bin/env bash
if [[ $1 == -c ]]; then
  [[ $2 == http.version=HTTP/1.1 ]] || exit 2
  shift 2
fi
[[ $1 == ls-remote ]] || exit 2
cat <<'TAGS'
111 refs/tags/mesa-26.1.5
222 refs/tags/mesa-26.2.5
333 refs/tags/mesa-27.0.0-rc1
444 refs/tags/mesa-26.10.1
TAGS
`);
  fs.chmodSync(fakeGit, 0o755);
  const result = run('bash', [path.join(ROOT, 'build/resolve-mesa-version.sh')], {
    env: { ...process.env, PATH: `${bin}:${process.env.PATH}`, TMOS_MESA_GIT_URL: 'fixture' },
  });
  assert.equal(result.status, 0, result.stderr);
  assert.equal(result.stdout.trim(), 'mesa-26.10.1');
});

test('AMD Mesa payload verifier checks AMD/Wayland manifest and file checksums', () => {
  const payload = path.join(TEMP, 'mesa payload');
  const files = [
    'lib64/libgbm.so.1', 'lib64/libEGL_mesa.so.0', 'lib64/libGLX_mesa.so.0', 'lib64/libgallium-26.2.5.so',
    'lib64/dri/radeonsi_dri.so', 'lib64/dri/radeonsi_drv_video.so',
    'lib64/libRusticlOpenCL.so', 'etc/OpenCL/vendors/tmos-rusticl.icd', 'lib64/clc22/gfx900-amdgcn-mesa-mesa3d.bc',
    'lib64/libvulkan_radeon.so', 'share/vulkan/icd.d/radeon_icd.x86_64.json',
    'share/glvnd/egl_vendor.d/50_mesa.json',
  ];
  for (const relative of files) {
    const destination = path.join(payload, relative);
    fs.mkdirSync(path.dirname(destination), { recursive: true });
    fs.writeFileSync(destination, `fixture:${relative}\n`);
  }
  const manifestPath = path.join(payload, 'share/tmos/mesa-build-manifest.json');
  fs.mkdirSync(path.dirname(manifestPath), { recursive: true });
  fs.writeFileSync(manifestPath, JSON.stringify({ version: '26.2.5', tag: 'mesa-26.2.5',
    gallium_drivers: 'radeonsi', vulkan_drivers: 'amd', platforms: 'wayland,x11',
    glx: 'dri', glvnd: 'enabled', opencl: 'rusticl', opencl_drivers: 'radeonsi',
    opencl_libclc_path: '/usr/lib64/clc22' }));
  fs.writeFileSync(path.join(payload, 'etc/OpenCL/vendors/tmos-rusticl.icd'), '/usr/lib64/libRusticlOpenCL.so');
  const checksumPath = path.join(payload, 'share/tmos/mesa-payload.sha256');
  const records = files.map((relative) => {
    const digest = crypto.createHash('sha256').update(fs.readFileSync(path.join(payload, relative))).digest('hex');
    return `${digest}  ${relative}`;
  });
  fs.writeFileSync(checksumPath, `${records.join('\n')}\n`);
  const verifier = path.join(ROOT, 'build/verify-amd-mesa-payload.sh');
  let result = run('bash', [verifier, payload]);
  assert.equal(result.status, 0, result.stderr);
  fs.writeFileSync(path.join(payload, 'etc/OpenCL/vendors/rusticl.icd'), 'libRusticlOpenCL.so.1\n');
  result = run('bash', [verifier, payload]);
  assert.notEqual(result.status, 0);
  assert.match(result.stderr, /duplicate OpenCL ICD registration/);
  fs.rmSync(path.join(payload, 'etc/OpenCL/vendors/rusticl.icd'));
  fs.appendFileSync(path.join(payload, files[0]), 'tampered\n');
  result = run('bash', [verifier, payload]);
  assert.notEqual(result.status, 0);
  assert.match(result.stderr, /checksum mismatch/);
  fs.writeFileSync(path.join(payload, files[0]), `fixture:${files[0]}\n`);
  const badManifest = JSON.parse(fs.readFileSync(manifestPath, 'utf8'));
  delete badManifest.glvnd;
  fs.writeFileSync(manifestPath, JSON.stringify(badManifest));
  result = run('bash', [verifier, payload]);
  assert.notEqual(result.status, 0);
  assert.match(result.stderr, /GLVND/);
  fs.writeFileSync(manifestPath, JSON.stringify({ version: '26.2.5', tag: 'mesa-26.2.5',
    gallium_drivers: 'radeonsi', vulkan_drivers: 'amd', platforms: 'wayland,x11',
    glx: 'dri', glvnd: 'enabled', opencl: 'rusticl', opencl_drivers: 'radeonsi',
    opencl_libclc_path: '/usr/lib64/clc22' }));
  fs.writeFileSync(path.join(payload, 'lib64/dri/swrast_dri.so'), 'fixture\n');
  result = run('bash', [verifier, payload]);
  assert.notEqual(result.status, 0);
  assert.match(result.stderr, /software DRI driver must not be shipped/);
});

test('AMD Mesa RPM includes the OpenCL ICD registration file from its payload', () => {
  const mesaBuilder = fs.readFileSync(path.join(ROOT, 'build/build-amd-mesa.sh'), 'utf8');
  const payloadVerifier = fs.readFileSync(path.join(ROOT, 'build/verify-amd-mesa-payload.sh'), 'utf8');
  const rpmBuilder = fs.readFileSync(path.join(ROOT, 'build/build-amd-mesa-rpm.sh'), 'utf8');
  assert.match(mesaBuilder, /rm -f -- "\$STAGE\/etc\/OpenCL\/vendors\/rusticl[.]icd"/);
  assert.match(payloadVerifier, /unexpected duplicate OpenCL ICD registration/);
  assert.ok(rpmBuilder.includes("find %{buildroot} \\( -type f -o -type l \\) -print | sed 's|^%{buildroot}||'"));
  assert.ok(!rpmBuilder.includes('find %{buildroot}/usr'));
});

test('Rusticl hardware smoke test isolates its ICD and verifies AMD vector-add execution', () => {
  const runner = fs.readFileSync(path.join(ROOT, 'tests/opencl/run-rusticl-smoke.sh'), 'utf8');
  const smoke = fs.readFileSync(path.join(ROOT, 'tests/opencl/rusticl-smoke.c'), 'utf8');
  assert.match(runner, /OCL_ICD_VENDORS="\$tmp\/vendors"/);
  assert.match(runner, /RUSTICL_ENABLE=radeonsi/);
  assert.match(runner, /\$payload\/lib64\/libRusticlOpenCL\.so/);
  assert.match(smoke, /strcasestr\(name, "rusticl"\)/);
  assert.match(smoke, /candidate_vendor == 0x1002/);
  assert.match(smoke, /clEnqueueNDRangeKernel/);
  assert.match(smoke, /vector-add mismatch/);
});

test('TMS KMS media builder expands pkg-config output into compiler flags', () => {
  const builder = fs.readFileSync(path.join(ROOT, 'App/TMS/scripts/build-kms-media.sh'), 'utf8');
  assert.match(builder, /\$\(PKG_CONFIG_PATH="\$FFMPEG_PKG_CONFIG_PATH" pkg-config --cflags egl glesv2 libdrm vulkan libva\)/);
  assert.match(builder, /\$\(PKG_CONFIG_PATH="\$FFMPEG_PKG_CONFIG_PATH" pkg-config --libs egl glesv2 libdrm vulkan libva\)/);
  assert.match(builder, /-Wl,-rpath-link,"\$FFMPEG_LIBS"/);
  assert.match(builder, /pkg-config --libs libavfilter libavformat libavcodec libavutil libswscale libswresample/);
  assert.doesNotMatch(builder, /^\s+PKG_CONFIG_PATH="\$FFMPEG_PKG_CONFIG_PATH" pkg-config --(?:cflags|libs)/m);
});

test('FFmpeg is built fresh unless the locked host media cache supplies it', () => {
  const stackBuilder = fs.readFileSync(path.join(ROOT, 'build/build-amd-media-stack.sh'), 'utf8');
  const entrypoint = fs.readFileSync(path.join(ROOT, 'build.sh'), 'utf8');
  const kmsBuilder = fs.readFileSync(path.join(ROOT, 'App/TMS/scripts/build-kms-media.sh'), 'utf8');
  const usbBuilder = fs.readFileSync(path.join(ROOT, 'build/build-usb.sh'), 'utf8');
  assert.doesNotMatch(entrypoint, /TMOS_SKIP_FFMPEG_BUILD/);
  assert.doesNotMatch(usbBuilder, /TMOS_SKIP_FFMPEG_BUILD/);
  assert.doesNotMatch(stackBuilder, /check-ffmpeg-sdk\.sh/);
  // The only accepted shortcut is the lock-keyed host cache. There is no
  // hand-set skip variable, and the cache flag alone is not enough: the RPMs
  // must exist too (see the media_from_cache check in build-usb.sh).
  assert.match(entrypoint, /TMOS_MEDIA_FROM_CACHE/);
  assert.match(usbBuilder, /media_from_cache/);
  // The payload/SDK are (re)built every round; cache verifier scripts are gone.
  assert.ok(!fs.existsSync(path.join(ROOT, 'build/check-ffmpeg-payload.sh')));
  assert.ok(!fs.existsSync(path.join(ROOT, 'build/check-ffmpeg-sdk.sh')));
  // build-amd-media-stack.sh must still produce a matching SDK/VERSION manifest
  // for the native TMS media engine, and build-kms-media.sh must require it.
  assert.match(stackBuilder, />"\$SDK\/VERSION"/);
  assert.match(kmsBuilder, /FFmpeg SDK is missing at \$SDK/);
  assert.doesNotMatch(kmsBuilder, /build cache exists/);
  assert.match(kmsBuilder, /no build cache fallback/);
});


test('offline TMC config repair uses target numeric UID/GID and restores read-only mount', () => {
  const repair = fs.readFileSync(path.join(ROOT, 'build/repair-mounted-system.sh'), 'utf8');
  const ownerRepair = fs.readFileSync(path.join(ROOT, 'build/repair-mounted-tmc-config-owner.sh'), 'utf8');
  for (const source of [repair, ownerRepair]) {
    assert.match(source, /06952941-9f98-4e97-a203-cc1a642fd89a/);
    assert.match(source, /\$3 >= 1000 && \$3 < 60000/);
    assert.match(source, /chown -R "\$user_uid:\$user_gid"/);
    assert.match(source, /restorecon -RF/);
  }
  assert.match(ownerRepair, /findmnt -n -o OPTIONS[\s\S]*grep -qw ro/);
  assert.match(ownerRepair, /mount -o remount,rw/);
  assert.match(ownerRepair, /mount -o remount,ro/);
  assert.match(ownerRepair, /TMC config directory has the wrong owner/);
  assert.match(ownerRepair, /\[\[ \$target != \/ \]\]/);
});

test('managed-app build dry-run contains only TMS then TMV and no aggregate argument', () => {
  const result = run('bash', [path.join(ROOT, 'build-all-apps.sh'), '--dry-run']);
  assert.equal(result.status, 0, result.stderr);
  assert.deepEqual(result.stdout.trim().split('\n').map((line) => line.match(/\[(.*?)\]/)?.[1]), ['TMS', 'TMV']);
  assert.doesNotMatch(result.stdout, /build\.sh\s+all\b/);
  const listed = run('bash', [path.join(ROOT, 'build-all-apps.sh'), '--list']);
  assert.equal(listed.status, 0, listed.stderr);
  assert.match(listed.stdout, /TMS: .*App\/TMS\/build\.sh[\s\S]*TMV: .*App\/TMV\/build\.sh/);
  assert.doesNotMatch(listed.stdout, /TML| all\b/);
});

test('zero-progress build steps emit real per-phase counters', () => {
  const read = (rel) => fs.readFileSync(path.join(ROOT, rel), 'utf8');
  const intelMesa = read('build/build-intel-mesa.sh');
  assert.match(intelMesa, /tma_progress_phase "\$INTEL_MESA_STAGE" "\$INTEL_MESA_SETUP" 'Configure Intel Mesa' 3/);
  assert.match(intelMesa, /tma_progress_phase "\$INTEL_MESA_STAGE" "\$INTEL_MESA_BUILD" 'Compile Intel Mesa' 95/);
  assert.match(intelMesa, /tma_tool_progress "\$INTEL_MESA_BUILD" 'Compile Intel Mesa' ninja items/);
  const libva = read('build/build-libva.sh');
  assert.match(libva, /tma_tool_progress "\$LIBVA_BUILD" 'Compile DRM libva' ninja items/);
  const initramfs = read('build/build-initramfs.sh');
  assert.match(initramfs, /TMOS_CLI_PROGRESS_TOTAL="\$dracut_modules"/);
  assert.match(initramfs, /tma_tool_progress initrd-dracut 'Generate installer initramfs' dracut items/);
  const ui = read('App/TMA/scripts/tma_ui.sh');
  assert.match(ui, /^    dracut\)$/m);
  assert.match(ui, /squashfs-info\|dracut\|auto\)/);
  const cli = read('build/tmos-cli.c');
  assert.match(cli, /strcmp\(parser, "dracut"\) == 0/);
  assert.match(cli, /strstr\(line, "\*\*\* Including module:"\)/);
  assert.match(cli, /TMOS_CLI_SMOOTH_PROGRESS/);
  const buildMain = read('build.sh');
  assert.match(buildMain, /export TMOS_CLI_SMOOTH_PROGRESS=1/);
  assert.match(ui, /== \*'\*\*\* Including module:'\*/);
  const installerMain = read('installer/src/main.c');
  assert.match(installerMain, /display_percent\[TT_MAX_STEPS\]/);
  const installer = read('runtime/config/initrd-overlay/usr/libexec/tt-install-target');
  assert.match(installer, /install_progress_run initramfs-dracut 'Generate installed-system initramfs' 15 dracut/);
  assert.match(installer, /install_progress_run initramfs-relabel 'Apply SELinux labels[^']*' 10 relabel/);
  assert.match(installer, /emit_phase initramfs-dracut 15/);
  assert.match(installer, /emit_phase initramfs-relabel 10/);
  // The installed initramfs keeps Fedora's hostonly default; the logo handoff
  // is fixed by the firmware-background (BGRT) Plymouth theme.
  assert.match(installer, /dracut_args=\(--force --hostonly --add plymouth/);
  assert.doesNotMatch(installer, /--no-hostonly/);
});


test('VM Mesa falls back to the pinned source archive when git is rate-limited', () => {
  const vm = fs.readFileSync(path.join(ROOT, 'build/build-vm-mesa.sh'), 'utf8');
  assert.match(vm, /Mesa source clone attempt/);
  assert.match(vm, /-\/archive\/\$tag\/mesa-\$tag[.]tar[.]gz/);
  assert.match(vm, /TMOS-SOURCE-TAG/);
  assert.match(vm, /archive:\$tag/);
  assert.match(vm, /\[\[ \$\(<"\$source\/VERSION"\) == "\$\{tag#mesa-\}" \]\]/);
});

test('cached builds stage the FFmpeg SDK the KMS media broker links against', () => {
  const prepare = fs.readFileSync(path.join(ROOT, 'build/media-prepare.sh'), 'utf8');
  const entry = fs.readFileSync(path.join(ROOT, 'build.sh'), 'utf8');
  assert.match(prepare, /tmos-ffmpeg-sdk[.]tar[.]zst/);
  assert.match(entry, /cached FFmpeg SDK for the KMS media broker/);
  assert.match(entry, /tar --zstd -xf "\$media_pkgs\/tmos-ffmpeg-sdk[.]tar[.]zst"/);
});
