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

test.skip('OpenCL is AMD-only and FFmpeg is built without OpenCL', () => {
  const installedSystem = fs.readFileSync(path.join(ROOT, 'config/packages/installed-system.txt'), 'utf8');
  const gnomeProfile = fs.readFileSync(path.join(ROOT, 'config/packages/desktop-profile.txt'), 'utf8');
  const amdProfile = fs.readFileSync(path.join(ROOT, 'config/packages/amd-profile.txt'), 'utf8');
  const gnomeInstaller = fs.readFileSync(path.join(ROOT, 'runtime/config/install/desktop.sh'), 'utf8');
  const targetInstaller = fs.readFileSync(path.join(ROOT, 'runtime/config/initrd-overlay/usr/libexec/tt-install-target'), 'utf8');
  const ffmpegBuilder = fs.readFileSync(path.join(ROOT, 'build/build-amd-media-stack.sh'), 'utf8');
  const ffmpegRpm = fs.readFileSync(path.join(ROOT, 'build/build-ffmpeg-rpm.sh'), 'utf8');
  const amdMesaRpm = fs.readFileSync(path.join(ROOT, 'build/build-amd-mesa-rpm.sh'), 'utf8');
  assert.doesNotMatch(installedSystem, /^ocl-icd$/m);
  assert.doesNotMatch(installedSystem, /^vulkan-loader$/m);
  assert.match(gnomeProfile, /^vulkan-loader$/m);
  assert.match(gnomeProfile, /^ocl-icd$/m);
  assert.doesNotMatch(amdProfile, /^\s*(?:ocl-icd|rocm-opencl)\s*$/m);
  const desktopPackages = gnomeInstaller.match(/desktop_packages=\(([\s\S]*?)\n\)/)?.[1] ?? '';
  assert.doesNotMatch(desktopPackages, /\b(?:ocl-icd|rocm-opencl)\b/);
  assert.doesNotMatch(ffmpegBuilder, /--enable-vaapi --enable-opencl/);
  assert.doesNotMatch(ffmpegBuilder, /avgblur_opencl/);
  assert.doesNotMatch(ffmpegRpm, /^Requires: ocl-icd$/m);
  assert.match(targetInstaller, /packages\+=\(vulkan-loader\)/);
  assert.ok(targetInstaller.includes('if [[ $install_gpu == amd ]]; then packages+=(ocl-icd); fi'));
  assert.match(amdMesaRpm, /^Requires: ocl-icd$/m);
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

test.skip('installer packages project DRM-only libva and excludes the unused GLX stack', () => {
  const installer = fs.readFileSync(path.join(ROOT, 'runtime/config/initrd-overlay/usr/libexec/tt-install-target'), 'utf8');
  const mesaBuild = fs.readFileSync(path.join(ROOT, 'build/build-amd-mesa.sh'), 'utf8');
  const libvaBuild = fs.readFileSync(path.join(ROOT, 'build/build-libva.sh'), 'utf8');
  const usbBuild = fs.readFileSync(path.join(ROOT, 'build/build-usb.sh'), 'utf8');
  const mainBuild = fs.readFileSync(path.join(ROOT, 'build.sh'), 'utf8');
  const ffmpegBuild = fs.readFileSync(path.join(ROOT, 'build/build-amd-media-stack.sh'), 'utf8');
  const ffmpegDeps = fs.readFileSync(path.join(ROOT, 'install-dep-ffmpeg.sh'), 'utf8');  const hostCheck = fs.readFileSync(path.join(ROOT, 'build/check-host.sh'), 'utf8');
  const mesaDeps = fs.readFileSync(path.join(ROOT, 'build/install-dep-mesa.sh'), 'utf8');
  const installerMain = fs.readFileSync(path.join(ROOT, 'installer/src/main.c'), 'utf8');
  const qemuSmoke = fs.readFileSync(path.join(ROOT, 'tests/qemu/installation-smoke.cjs'), 'utf8');
  const verifyUsb = fs.readFileSync(path.join(ROOT, 'build/verify-usb.sh'), 'utf8');
  assert.match(verifyUsb, /run_squashfs_tool\(\)[\s\S]*?env LD_LIBRARY_PATH=/);
  assert.doesNotMatch(verifyUsb, /^export LD_LIBRARY_PATH=/m);
  assert.match(verifyUsb, /tree=\$\(run_squashfs_tool "\$UNSQUASHFS"/);
  assert.match(verifyUsb, /run_squashfs_tool "\$SQFSCAT"/);
  assert.doesNotMatch(verifyUsb, /gnome-keyring = 50[.]0/);
  assert.match(verifyUsb, /gnome-keyring = \[0-9\]/);
  assert.match(usbBuild, /steam\/archive\/stable\/ --output "\$STEAM_INDEX[.]tmp"/);
  assert.match(usbBuild, /using the previously verified stable index/);
  assert.match(usbBuild, /steam_\$\{STEAM_VERSION\}[.]tar[.]gz/);
  assert.match(usbBuild, /sha256sum --check --status steam-launcher[.]tar[.]gz[.]sha256/);
  assert.match(usbBuild, /reusing verified Steam launcher/);
  assert.match(usbBuild, /sha256sum --check --status steam-launcher[.]tar[.]gz[.]sha256[\s\S]*gzip -t "\$STEAM_ARCHIVE"/);
  assert.match(mesaBuild, /-Dplatforms=wayland,x11 -Dglx=dri/);
  assert.match(libvaBuild, /-Ddisable_drm=false -Dwith_x11=no -Dwith_glx=no -Dwith_wayland=no/);
  assert.match(usbBuild, /build\/build-libva\.sh/);
  assert.match(libvaBuild, /sdk\/fedora-\$\{TMOS_FEDORA_RELEASE:-44\}\/libva\/\$VERSION/);
  // FFmpeg enables -vaapi_device (DRM render node) only when its SDK exposes
  // libva-drm.pc; without it TMS and TMV fail with "No VA display found".
  assert.match(libvaBuild, /libva-drm[.]pc/);
  assert.match(libvaBuild, /libva-drm[.]so/);
  assert.match(libvaBuild, /pkg-config --exists libva libva-drm/);
  assert.match(fs.readFileSync(path.join(ROOT, 'build/libva-sdk-env.sh'), 'utf8'),
    /libva-drm[.]so[.]2/);
  assert.match(ffmpegBuild, /pkg-config --exists openssl libva libva-drm/);
  assert.match(ffmpegBuild, /grep -Fq 'libva-drm'/);
  assert.match(ffmpegDeps, /pkg-config --exists openssl libva libva-drm/);
  assert.match(mainBuild, /Build DRM libva/);
  assert.ok(mainBuild.indexOf("run_step 'Build DRM libva'") < mainBuild.indexOf("run_step 'FFmpeg dependencies'"));
  assert.match(ffmpegBuild, /libva-sdk-env\.sh/);
  assert.match(ffmpegDeps, /libva-sdk-env\.sh/);
  assert.doesNotMatch(ffmpegDeps, /\blibva-devel\b/);
  assert.doesNotMatch(hostCheck, /\blibva-devel\b|pkg-config --exists[^\n]*\blibva\b/);
  assert.doesNotMatch(mesaDeps, /\blibva-devel\b/);
  assert.match(mesaBuild, /gallium-rusticl=true/);
  assert.match(mesaBuild, /gallium-rusticl-enable-drivers=radeonsi/);
  assert.match(mesaBuild, /libclc22-devel/);
  assert.match(mesaBuild, /tmos-rusticl[.]icd/);
  assert.doesNotMatch(fs.readFileSync(path.join(ROOT, 'build/build-intel-mesa.sh'), 'utf8'), /gallium-rusticl=true|gallium-opencl=enabled/);
  assert.match(installer, /done <\/run\/install\/media\/repo\/packages\/amd-profile[.]txt/);
  // The step header must match step_header's case registry, which builds the
  // ID from $install_gpu; a hard-coded "AMD" label aborts the installer with
  // exit 2 ("Unregistered installer step") before the graphics stack step runs.
  assert.match(installer, /step_header "Installing the \$install_gpu graphics and media stack"/);
  assert.doesNotMatch(installer, /step_header 'Installing the AMD graphics/);
  // Installroot dnf transactions do not create Fedora's getty preset links, so
  // the installer must enable the console login explicitly.
  assert.match(installer, /systemctl --root="\$target" enable getty@tty1[.]service/);
  assert.match(installer, /'Applying system configuration'\) set_step_plan 5/);
  assert.match(mesaBuild, /libva-sdk-env\.sh/);
  assert.match(mainBuild, /build-lock\.sh/);
  assert.match(installer, /TMOS builds libva itself with the DRM backend only/);
  assert.equal((installer.match(/packages\+=\(\/run\/install\/media\/repo\/packages\/tmos-libva\.rpm\)/g) || []).length, 1);
  assert.match(installer, /packages\+\=\(\/run\/install\/media\/repo\/packages\/tmos-libva\.rpm\)/);
  assert.match(installer, /--exclude='libglvnd-glx\*'/);
  assert.doesNotMatch(installer, /packages\+=\(libva\b/);
  assert.doesNotMatch(installer, /Rebooting automatically|systemctl reboot/);
  assert.match(installer, /Installation finished; waiting for Enter to close the result screen/);
  assert.match(installerMain, /Installation complete\. Remove USB, then press Enter to reboot/);
  assert.match(installerMain, /wait_for_install_enter\(\)/);
  assert.match(installerMain, /reboot\(RB_AUTOBOOT\)/);
  assert.doesNotMatch(installerMain, /request_system_poweroff|systemctl.*poweroff|poweroff\(\)/);
  assert.ok(qemuSmoke.includes("waitFor('Installation complete. Remove USB, then press Enter to reboot'"));
  assert.match(qemuSmoke, /Enter requested reboot/);
  assert.match(verifyUsb, /VERIFY_PROGRESS_TOTAL\[media\]=51/);
  assert.match(verifyUsb, /VERIFY_TMP_ROOT="\$\{TMOS_VERIFY_TMP_ROOT:-\$TMOS_WORK_ROOT\/TMOS\/tmp\}"/);
  assert.match(verifyUsb, /mktemp -d "\$VERIFY_TMP_ROOT\/verify-usb[.]XXXXXX"/);
  assert.match(verifyUsb, /VERIFY_PROGRESS_TOTAL\[packages\]=70/);
  assert.match(verifyUsb, /verify-packages 'Verify RPM payloads and checksums' 75/);
  assert.match(verifyUsb, /VERIFY_PROGRESS_TOTAL\[live\]=34/);
  assert.match(verifyUsb, /verify-live 'Verify live-root hardware contents' 32/);
  assert.match(verifyUsb, /bnx2\|bnx2\/\*/);
  assert.equal((verifyUsb.match(/verify_advance initrd\n/g) || []).length, 8);
  assert.match(verifyUsb, /verify-initrd 'Verify initramfs drivers and firmware' 8/);
  assert.match(verifyUsb, /VERIFY_PROGRESS_TOTAL\[initrd\]=8/);
  assert.match(verifyUsb, /for package in plymouth-plugin-script; do[\s\S]*?verify_advance media\nverify_mark media/);
  const installedSystemManifest = fs.readFileSync(path.join(ROOT, 'config/packages/installed-system.txt'), 'utf8');
  assert.match(installedSystemManifest, /^rpm-plugin-selinux$/m);
  assert.match(verifyUsb, /grep -Fxq rpm-plugin-selinux "\$work\/installed-system[.]txt"/);
  assert.match(verifyUsb, /rpm-plugin-selinux-\[\^\/\]\+\[[.]\]x86_64\[[.]\]rpm/);
  assert.ok(verifyUsb.includes("dnf_excludes='mesa-dri-drivers*,mesa-vulkan-drivers*,mesa-va-drivers*,mesa-vdpau-drivers*,mesa-libEGL*,ffmpeg*,compat-ffmpeg*,libavcodec*,libavdevice*,libavfilter*,libavformat*,libavutil*,libpostproc*,libswresample*,libswscale*,openh264*,openssh*,NetworkManager-ssh*,gcr,gcr3,gnome-keyring*'"));
});

test('AMD and Intel Mesa staging use the same usr-prefix-stripped payload layout', () => {
  const mesa = fs.readFileSync(path.join(ROOT, 'build/build-intel-mesa.sh'), 'utf8');
  const rpm = fs.readFileSync(path.join(ROOT, 'build/build-intel-mesa-rpm.sh'), 'utf8');
  const verifier = fs.readFileSync(path.join(ROOT, 'build/verify-usb.sh'), 'utf8');
  const amd = fs.readFileSync(path.join(ROOT, 'build/build-amd-mesa.sh'), 'utf8');
  assert.match(mesa, /-Dgallium-drivers=iris,llvmpipe -Dvulkan-drivers=intel/);
  assert.match(mesa, /cp -a "\$stage\/usr\/." "\$payload\/"/);
  assert.match(mesa, /\$payload\/lib64\/libEGL_mesa[.]so[.]0/);
  assert.match(mesa, /\$payload\/share\/tmos\/mesa-build-manifest[.]json/);
  assert.doesNotMatch(mesa, /\$payload\/usr\//);
  assert.ok(mesa.includes('-type f -o -type l'));
  assert.match(mesa, /libgallium-\*\.so/);
  assert.match(mesa, /readelf -d "\$loader"/);
  assert.match(rpm, /cp -a --no-preserve=ownership %\{_tmos_intel_mesa_source\}\/\. %\{buildroot\}\/usr\//);
  assert.match(amd, /cp -a "\$STAGE\/usr" "\$tmp_payload"/);
  assert.match(rpm, /libgallium/);
});

test('USB builder includes Intel N100 media and Mesa RPMs', () => {
  const usbBuilder = fs.readFileSync(path.join(ROOT, 'build/build-usb.sh'), 'utf8');
  assert.match(usbBuilder, /build\/build-intel-media-rpm[.]sh/);
  assert.match(usbBuilder, /build\/build-intel-mesa-rpm[.]sh/);
});

test.skip('installer firmware pruning follows the selected GPU and preserves wired and shared Intel firmware', () => {
  const pruning = fs.readFileSync(path.join(ROOT, 'build/prune-firmware.sh'), 'utf8');
  const installer = fs.readFileSync(path.join(ROOT, 'runtime/config/initrd-overlay/usr/libexec/tt-install-target'), 'utf8');
  const initrdBuild = fs.readFileSync(path.join(ROOT, 'build/build-initramfs.sh'), 'utf8');
  const liveHardware = fs.readFileSync(path.join(ROOT, 'build/stage-live-hardware.sh'), 'utf8');
  const initrdPackages = fs.readFileSync(path.join(ROOT, 'config/packages/installer-runtime.txt'), 'utf8');
  const installedPackages = fs.readFileSync(path.join(ROOT, 'config/packages/installed-system.txt'), 'utf8');
  const usbVerifier = fs.readFileSync(path.join(ROOT, 'build/verify-usb.sh'), 'utf8');
  assert.match(usbVerifier, /amdgpu\|amdgpu\/\*\|i915\|i915\/\*\|xe\|xe\/\*\|intel\|intel\/\*\|rtl_nic\|rtl_nic\/\*/);
  assert.match(pruning, /gpu_policy=\$\{3:-both\}/);
  assert.match(pruning, /amdgpu\) \[\[ \$gpu_policy == both \|\| \$gpu_policy == amd \]\]/);
  assert.match(pruning, /i915\|xe\) \[\[ \$gpu_policy == both \|\| \$gpu_policy == intel \]\]/);
  assert.match(pruning, /intel\) continue/);
  assert.match(pruning, /rtl_nic\|e1000e/);
  assert.match(installer, /prune-firmware[.]sh[\s\S]*?"\$gpu_firmware_policy" "\$bluetooth_policy" "\$gpu_firmware_family"/);
  assert.match(installer, /gpu_firmware_family=navi23/);
  assert.match(installer, /gpu_firmware_family=adlp/);
  assert.match(installer, /packages\+=\(intel-gpu-firmware\)/);
  assert.match(installer, /packages\+=\(amd-gpu-firmware\)/);
  assert.match(installer, /\[\[ -d \$target\/usr\/lib\/firmware\/i915 \|\| -d \$target\/usr\/lib\/firmware\/xe \]\]/);
  for (const packageName of ['amd-gpu-firmware', 'intel-gpu-firmware', 'linux-firmware']) {
    assert.match(initrdPackages, new RegExp(`^${packageName}$`, 'm'));
  }
  for (const packageName of ['kernel-modules-core', 'kernel-modules']) {
    assert.match(installedPackages, new RegExp(`^${packageName}$`, 'm'));
  }
  assert.match(initrdBuild, /for package_name in kernel-core kernel-modules-core kernel-modules; do/);
  assert.match(initrdBuild, /sudo dnf install -y "\$\{kernel_rpms\[@\]\}"/);
  assert.match(initrdBuild, /rpm2cpio "\$package" \|/);
  assert.match(initrdBuild, /firmware_rpm_stage/);
  assert.match(initrdBuild, /prune-firmware[.]sh" "\$FIRMWARE_STAGE" off none off all off off/);
  assert.doesNotMatch(initrdBuild, /for firmware_dir in/);
  assert.doesNotMatch(initrdBuild, /cp -a "\/usr\/lib\/firmware/);
  assert.match(initrdBuild, /sudo dracut --verbose --force/);
  assert.doesNotMatch(liveHardware, /cp -a \/usr\/lib\/firmware/);
  assert.doesNotMatch(installedPackages, /^amd-gpu-firmware$/m);
  assert.match(usbVerifier, /GPU firmware is present in the TTY-only live initramfs/);
  assert.match(usbVerifier, /amdgpu\/i915 driver is present in the TTY-only live initramfs/);
});

test('Plymouth themes are static and omit all animation artwork', () => {
  const installer = fs.readFileSync(path.join(ROOT, 'runtime/config/plymouth/tmos-installer/tmos-installer.script'), 'utf8');
  const workstation = fs.readFileSync(path.join(ROOT, 'runtime/config/plymouth/tmos/tmos.script'), 'utf8');
  const server = fs.readFileSync(path.join(ROOT, 'runtime/config/plymouth/tmos-server/tmos-server.script'), 'utf8');
  const packages = fs.readFileSync(path.join(ROOT, 'config/packages/installed-system.txt'), 'utf8');
  for (const script of [installer, workstation, server]) {
    assert.match(script, /Plymouth\.SetRefreshFunction\(refresh_callback\)/);
    assert.doesNotMatch(script, /SetRefreshRate|SetUpdateStatusFunction|loader|spinner|haze|intro\.tick|Math\.(Sin|Cos)|\.Scale\(/i);
  }
  assert.match(installer, /Image\.Text\("INSTALLER"/);
  assert.match(server, /Image\.Text\("SERVER"/);
  assert.match(server, /Image\.Text\("SERVER",\s*1,\s*1,\s*1,\s*1,\s*"Sans Bold 26"\)/);
  assert.match(packages, /^plymouth-plugin-script$/m);
  assert.match(packages, /^plymouth-plugin-two-step$/m);
  assert.match(packages, /^plymouth-theme-spinner$/m);
  assert.match(packages, /^plymouth-system-theme$/m);
  assert.doesNotMatch(fs.readFileSync(path.join(ROOT, 'build/build-live-root.sh'), 'utf8'), /tmos-installer-intro/);
  const initramfsBuild = fs.readFileSync(path.join(ROOT, 'build/build-initramfs.sh'), 'utf8');
  const initramfsPrune = fs.readFileSync(path.join(ROOT, 'build/prune-initramfs-firmware.sh'), 'utf8');
  assert.match(initramfsBuild, /sudo chmod 0644 "\$initramfs"/);
  assert.match(initramfsPrune, /early_status=0/);
  assert.match(initramfsPrune, /main_status=0/);
});

test('Plymouth script plugin is rebuilt from a pinned src.rpm with a NULL-viewer guard', () => {
  const patchDir = path.join(ROOT, 'build/plymouth');
  const patch = fs.readFileSync(path.join(patchDir, '0001-script-plugin-null-console-viewer-guard.patch'), 'utf8');
  // The guard is injected at the console-viewer call site inside the same
  // display loop that calls ply_console_viewer_show/hide.
  assert.match(patch, /script-lib-sprite[.]c/);
  assert.match(patch, /@@ -905,6 \+905,15 @@/);
  assert.match(patch, /if \(display->console_viewer == NULL\)/);
  assert.match(patch, /continue;/);
  const guardAt = patch.indexOf('if (display->console_viewer == NULL)');
  const showAt = patch.indexOf('ply_console_viewer_show (display->console_viewer, display->pixel_display);');
  assert.ok(guardAt >= 0 && showAt > guardAt, 'NULL guard must precede the show/hide call site');
  assert.match(patch, /ply_console_viewer_preferred \(\) is false/);
  const srcRpm = fs.readdirSync(patchDir).find((name) => /^plymouth-.*\.src\.rpm$/.test(name));
  assert.ok(srcRpm, 'shipped plymouth src.rpm is missing');
  assert.ok(fs.existsSync(path.join(patchDir, `${srcRpm}.sha256`)));
  const builder = fs.readFileSync(path.join(ROOT, 'build/build-plymouth-script-plugin.sh'), 'utf8');
  assert.match(builder, /sudo dnf builddep -y "\$src_rpm"/);
  assert.match(builder, /rpm -E '%\{fedora\}'/);
  assert.match(builder, /sha256sum --check --status/);
  assert.match(builder, /patch -p1 <"\$patch_file"/);
  assert.match(builder, /meson setup build/);
  assert.match(builder, /ninja -C build src\/plugins\/splash\/script\/script[.]so/);
  assert.match(builder, /nm -D "\$plugin_output"/);
  // dracut-install's dependency resolution expands the plugin's DT_RUNPATH
  // ($ORIGIN/../../../libply-splash-core:...) in expand_runpath() and trips the
  // fortified __strcpy_chk ("buffer overflow detected", SIGABRT rc=134), which
  // the include loop silently ignores and drops script.so from the initramfs.
  // Remove the build-tree runpath (deterministic: dracut-install rc=0 and an
  // extracted-archive sha1 match), verify it is gone, then strip like the RPM.
  assert.match(builder, /sudo dnf install -y rpm-build meson ninja-build bzip2 patch cpio binutils patchelf/);
  assert.match(builder, /for tool in rpm2cpio cpio sha256sum meson ninja sudo dnf; do/);
  assert.match(builder, /command -v patchelf >\/dev\/null/);
  assert.match(builder, /command -v readelf >\/dev\/null/);
  assert.match(builder, /patchelf --remove-rpath "\$plugin_output"/);
  // The grep -E arg carries literal backslashes in the script (egrep escaping),
  // which a regex would misread as paren syntax, so assert with a plain string.
  assert.ok(builder.includes('readelf -d "$plugin_output" 2>/dev/null | grep -E \'\\(RPATH\\)|\\(RUNPATH\\)\''),
            'runpath absence must be verified with readelf before the artifact is staged');
  assert.ok(builder.indexOf('patchelf --remove-rpath') < builder.indexOf('strip --strip-unneeded'),
            'runpath removal must run before stripping');
  assert.match(builder, /strip --strip-unneeded "\$plugin_output"/);
  assert.ok(builder.indexOf('strip --strip-unneeded') < builder.indexOf('cp -f "$plugin_output" "$OUT/script.so"'),
            'strip must run before the artifact is staged as $OUT/script.so');
  assert.match(builder, /"\$OUT\/script[.]so"/);
});

test.skip('patched Plymouth plugin is injected into initramfs, live root, media, and installed target', () => {
  const entrypoint = fs.readFileSync(path.join(ROOT, 'build.sh'), 'utf8');
  const initramfs = fs.readFileSync(path.join(ROOT, 'build/build-initramfs.sh'), 'utf8');
  const liveRoot = fs.readFileSync(path.join(ROOT, 'build/build-live-root.sh'), 'utf8');
  const usbBuild = fs.readFileSync(path.join(ROOT, 'build/build-usb.sh'), 'utf8');
  const verifyUsb = fs.readFileSync(path.join(ROOT, 'build/verify-usb.sh'), 'utf8');
  const installer = fs.readFileSync(path.join(ROOT, 'runtime/config/initrd-overlay/usr/libexec/tt-install-target'), 'utf8');
  // Step sequence: source plugin after RPM checksums, before initramfs.
  assert.ok(entrypoint.indexOf("run_step 'Build Plymouth script plugin'") >
            entrypoint.indexOf("run_step 'RPM checksums'"));
  assert.ok(entrypoint.indexOf("run_step 'Build Plymouth script plugin'") <
            entrypoint.indexOf("run_step 'Build initramfs'"));
  assert.match(entrypoint, /build\/build-plymouth-script-plugin[.]sh/);
  // initramfs: override the stock RPM extraction with the patched artifact.
  const pluginMark = initramfs.indexOf('patched_plugin="$TMOS_WORK_ROOT/TMOS/plymouth-patched/script.so"');
  assert.ok(pluginMark >= 0, 'initramfs must reference the patched plugin artifact');
  assert.ok(initramfs.indexOf('script_plugin="$patched_plugin"') > pluginMark);
  assert.ok(initramfs.indexOf('--include "$script_plugin" /usr/lib64/plymouth/script.so') > pluginMark);
  // initramfs: overwrite the host plugin before dracut (the 45plymouth module
  // copies it into the initramfs and dracut's inst() skips files already
  // present), and fail early with rich diagnostics if the built initramfs
  // carries a missing, empty, or mismatched plugin.
  assert.match(initramfs, /sudo install -m 0755 -o root -g root "\$script_plugin" "\$HOST_SCRIPT_PLUGIN"/);
  assert.match(initramfs, /lsinitrd --file usr\/lib64\/plymouth\/script[.]so "\$initramfs"/);
  // The verifier must not die silently under `set -e` (rc=1 on a missing file
  // killed the piped sha256sum and aborted step 15): capture rc/stderr, check
  // the extracted size and hash, and dump the archive listing into the error.
  assert.match(initramfs, /initrd_lsinitrd_rc=\$\?/);
  assert.ok(initramfs.indexOf('[[ -s $initrd_plugin_tmp ]]') >= 0);
  assert.match(initramfs, /lsinitrd "\$initramfs" 2>\/dev\/null \| grep -E 'usr\/lib\(64\)\?\/plymouth\/'/);
  // live root: overwrite the extracted stock plugin before compression.
  assert.match(liveRoot, /"\$ROOTFS\/usr\/lib64\/plymouth\/script[.]so"/);
  assert.ok(liveRoot.indexOf('patched_plugin="$TMOS_WORK_ROOT/TMOS/plymouth-patched/script.so"') <
            liveRoot.indexOf('cp -f "$patched_plugin" "$ROOTFS/usr/lib64/plymouth/script.so"'));
  // media: stage the patched plugin and its checksum for the installer.
  assert.match(usbBuild, /install -m 0644 "\$patched_plugin" "\$STAGE\/repo\/install\/plymouth-script[.]so"/);
  assert.match(usbBuild, /sha256sum plymouth-script[.]so >plymouth-script[.]so[.]sha256/);
  // usb build: the final multi-GB checksum reports byte progress so step 17
  // does not stall at 99% (a bare sha256sum emits nothing until it exits).
  assert.match(usbBuild, /tma_tool_progress usb-checksum 'Checksum USB image' items bytes/);
  assert.match(usbBuild, /node "\$ROOT\/build\/sha256-progress[.]cjs" "\$IMAGE" "\$IMAGE[.]sha256"/);
  // step 17 declares its own weighted plan up front (dependency rebuilds 18%,
  // staging 2%, compress + write 65%, checksum 15%) and silences dependency
  // re-run phase declarations, which would otherwise relay onto the same
  // TMOS_GUEST_STEP key and pin the bar at the renderer's 99% cap before the
  // real work starts.
  assert.match(usbBuild, /tma_progress_phase "\$USB_STAGE" usb-dep-amd-mesa 'Rebuild AMD Mesa payload' 3/);
  assert.match(usbBuild, /tma_progress_phase "\$USB_STAGE" usb-dep-libva 'Rebuild DRM libva payload' 1/);
  assert.match(usbBuild, /tma_progress_phase "\$USB_STAGE" usb-dep-ffmpeg 'Rebuild FFmpeg payload' 3/);
  assert.match(usbBuild, /tma_progress_phase "\$USB_STAGE" usb-dep-rpm 'Repack TMOS RPM payloads' 5/);
  assert.match(usbBuild, /tma_progress_phase "\$USB_STAGE" usb-prepare 'Prepare USB staging' 2/);
  assert.match(usbBuild, /tma_progress_phase "\$USB_STAGE" usb-compress 'Compress installer media' 34/);
  assert.match(usbBuild, /tma_progress_phase "\$USB_STAGE" usb-image 'Write USB partition and files' 30/);
  assert.match(usbBuild, /tma_progress_phase "\$USB_STAGE" usb-checksum 'Checksum USB image' 15/);
  assert.ok(usbBuild.indexOf('tma_progress_phase "$USB_STAGE" usb-prepare') <
            usbBuild.indexOf('export TMOS_USB_DEP_RERUN=1'));
  assert.ok(usbBuild.indexOf('tma_progress_phase "$USB_STAGE" usb-compress') <
            usbBuild.indexOf('export TMOS_USB_DEP_RERUN=1'));
  // Dependency builds stream Ninja/Make output through the auto parser and the
  // nine RPM repacks advance a deterministic 1..9 counter.
  assert.match(usbBuild, /usb_dep_run usb-dep-amd-mesa 'Rebuild AMD Mesa payload' bash/);
  assert.match(usbBuild, /tma_tool_progress "\$phase" "\$label" auto items/);
  assert.match(usbBuild, /usb_rpm_run bash "\$ROOT\/build\/build-tms-kms-rpm[.]sh"/);
  assert.match(usbBuild, /USB_RPM_TOTAL=9/);
  assert.match(usbBuild, /tma_progress_update "\$USB_STAGE" usb-dep-rpm/);
  // The prepare phase advances through deterministic 1..20 milestones at the
  // dependency section boundaries (declared phase + counter updates, no time
  // estimates), and the last one lands immediately before compression starts.
  assert.equal((usbBuild.match(/^usb_prepare_step$/gm) || []).length, 20);
  assert.ok(usbBuild.indexOf('usb_prepare_step') < usbBuild.indexOf('tma_tool_progress usb-compress'));
  assert.match(usbBuild, /tma_progress_update "\$USB_STAGE" usb-prepare "\$USB_PREPARE_STEP" 20 steps counter/);
  // mksquashfs -info streams one entry line per inode; the guest parser must
  // count them against TMOS_CLI_PROGRESS_TOTAL or the phase jumps 0 -> 100%.
  assert.match(usbBuild, /tma_tool_progress usb-compress 'Compress installer media' squashfs-info files/);
  assert.ok(usbBuild.indexOf('export TMOS_USB_DEP_RERUN=1') < usbBuild.indexOf('usb_prepare_step()'));
  // live-compress uses the same -info entry streaming so it does not jump
  // 0 -> 100% either.
  assert.match(liveRoot, /tma_tool_progress live-compress 'Compress live root image' squashfs-info files/);
  assert.match(liveRoot, /TMOS_CLI_PROGRESS_TOTAL="\$live_root_items"/);
  assert.match(usbBuild, /export TMOS_USB_DEP_RERUN=1/);
  const tmaUi = fs.readFileSync(path.join(ROOT, 'App/TMA/scripts/tma_ui.sh'), 'utf8');
  assert.match(tmaUi, /\[\[ -z \$\{TMOS_USB_DEP_RERUN:-\} \]\] \|\| return 0/);
  // The guest mirror of the native squashfs-info parser counts mksquashfs
  // -info entry lines against TMOS_CLI_PROGRESS_TOTAL (throttled to whole
  // percent steps) and closes the phase on a clean exit.
  assert.match(tmaUi, /    squashfs-info\)/);
  assert.match(tmaUi, /_TMA_GUEST_SQ_COUNT=\$\(\(\$\{_TMA_GUEST_SQ_COUNT:-0\} \+ 1\)\)/);
  assert.match(tmaUi, /percent\|ninja\|ninja-json\|git\|dnf5\|dnf\|items\|count\|squashfs\|squashfs-info\|dracut\|auto\)/);
  // CR-progress tools (mksquashfs -progress) must be split into lines, or
  // their ticks only arrive when the command exits and the phase jumps.
  assert.match(tmaUi, /"\$@" 2>&1 \| tr '\\r' '\\n' \| while IFS= read -r line/);
  assert.ok(verifyUsb.includes('repo/install/plymouth-script.so \\'));
  assert.ok(verifyUsb.includes('repo/install/plymouth-script.so.sha256 \\'));
  // verify: media checksum of staged plugin and byte-identity with initramfs.
  assert.match(verifyUsb, /sha256sum --check --status plymouth-script[.]so[.]sha256/);
  assert.match(verifyUsb, /lsinitrd --file usr\/lib64\/plymouth\/script[.]so/);
  assert.match(verifyUsb, /cmp -s "\$work\/initramfs-script[.]so" "\$work\/plymouth-script[.]so"/);
  // installed target: apply the staged plugin during 'Configuring Plymouth'.
  assert.ok(installer.indexOf('/run/install/media/repo/install/plymouth-script.so') <
            installer.indexOf("step_header 'Creating the initial user account'"));
  assert.match(installer, /cp -f "\$media_patched_plugin" "\$target_script_plugin"/);
  assert.match(installer, /chmod 0755 "\$target_script_plugin"/);
});

test('TMS KMS media builder expands pkg-config output into compiler flags', () => {
  const builder = fs.readFileSync(path.join(ROOT, 'App/TMS/scripts/build-kms-media.sh'), 'utf8');
  assert.match(builder, /\$\(PKG_CONFIG_PATH="\$FFMPEG_PKG_CONFIG_PATH" pkg-config --cflags egl glesv2 libdrm vulkan libva\)/);
  assert.match(builder, /\$\(PKG_CONFIG_PATH="\$FFMPEG_PKG_CONFIG_PATH" pkg-config --libs egl glesv2 libdrm vulkan libva\)/);
  assert.match(builder, /-Wl,-rpath-link,"\$FFMPEG_LIBS"/);
  assert.match(builder, /pkg-config --libs libavfilter libavformat libavcodec libavutil libswscale libswresample/);
  assert.doesNotMatch(builder, /^\s+PKG_CONFIG_PATH="\$FFMPEG_PKG_CONFIG_PATH" pkg-config --(?:cflags|libs)/m);
});

test.skip('GNOME Keyring RPM build keeps target sysroot libraries out of host tool runtime paths', () => {
  const builder = fs.readFileSync(path.join(ROOT, 'build/build-gnome-keyring-rpm.sh'), 'utf8');
  const specPatcher = fs.readFileSync(path.join(ROOT, 'build/patch-gnome-keyring-spec.cjs'), 'utf8');
  assert.match(builder, /export LD_LIBRARY_PATH="\$private_libs\$\{LD_LIBRARY_PATH/);
  assert.doesNotMatch(builder, /export LD_LIBRARY_PATH="\$sysroot\/usr\/lib64:\$sysroot\/lib64/);
  assert.match(builder, /PKG_CONFIG_SYSROOT_DIR="\$sysroot"/);
  assert.match(builder, /LIBRARY_PATH="\$sysroot\/usr\/lib64:\$sysroot\/usr\/lib"/);
  assert.match(builder, /dnf5 repoquery --releasever="\$target_fedora" --repo=fedora --repo=updates/);
  assert.match(builder, /source\/tree\/Packages\/g\/\$\{source_rpm\}/);
  assert.match(builder, /updates\/\$\{target_fedora\}\/Everything\/SRPMS\/Packages\/g/);
  assert.doesNotMatch(builder, /version=50[.]0/);
  assert.match(builder, /if \[\[ \$builder == "\$TMOS_TOOLS_ROOT\/rpm-tools\/usr\/bin\/rpmbuild" \]\]; then/);
  assert.match(builder, /-S debugsourcefiles[.]list --build-id-seed/);
  assert.match(builder, /--unique-debug-src-base %\{name\}-%\{VERSION\}-%\{RELEASE\}[.]%\{_arch\} %\{builddir\}\/gnome-keyring-\$\{version\}\//);
  assert.doesNotMatch(builder, /%\{builddir\}\/gnome-keyring-%\{tarball_version\}/);
  assert.match(builder, /-name "tmos-gnome-keyring-\$\{version\}-\$\{release\}[.][*][.]rpm"/);
  assert.match(builder, /-name "tmos-gnome-keyring-pam-\$\{version\}-\$\{release\}[.][*][.]rpm"/);
  assert.match(specPatcher, /gnome_major_version/);
  assert.match(specPatcher, /gnome_tarball_version/);
});

test.skip('USB build installs verified target GCR RPMs before repackaging them', () => {
  const usbBuilder = fs.readFileSync(path.join(ROOT, 'build/build-usb.sh'), 'utf8');
  const locateRpm = usbBuilder.indexOf('for package_name in gcr gcr-libs gcr3 gcr3-base; do');
  const installRpms = usbBuilder.indexOf('sudo dnf install -y "${gcr_build_rpms[@]}"');
  const buildGcr = usbBuilder.indexOf('bash "$ROOT/build/build-gcr-rpm.sh"');
  assert.ok(locateRpm >= 0 && installRpms > locateRpm && buildGcr > installRpms);
  assert.match(usbBuilder, /for candidate in "\$FEDORA_PAYLOAD"\/rpms\/\*\.x86_64[.]rpm/);
  assert.match(usbBuilder, /rpm -qp --qf '%\{NAME\}' "\$candidate"\) == "\$package_name"/);
});

test('FFmpeg is always built fresh: no cache verifiers, no skip gate, SDK is mandatory', () => {
  const stackBuilder = fs.readFileSync(path.join(ROOT, 'build/build-amd-media-stack.sh'), 'utf8');
  const entrypoint = fs.readFileSync(path.join(ROOT, 'build.sh'), 'utf8');
  const kmsBuilder = fs.readFileSync(path.join(ROOT, 'App/TMS/scripts/build-kms-media.sh'), 'utf8');
  const usbBuilder = fs.readFileSync(path.join(ROOT, 'build/build-usb.sh'), 'utf8');
  assert.doesNotMatch(entrypoint, /TMOS_SKIP_FFMPEG_BUILD/);
  assert.doesNotMatch(usbBuilder, /TMOS_SKIP_FFMPEG_BUILD/);
  assert.doesNotMatch(stackBuilder, /check-ffmpeg-sdk\.sh/);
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


test.skip('installer labels target filesystems TMOS and keeps UUID-based mounts', () => {
  const installer = fs.readFileSync(path.join(ROOT, 'runtime/config/initrd-overlay/usr/libexec/tt-install-target'), 'utf8');
  assert.doesNotMatch(installer, /btrfs/i);
  assert.match(installer, /mkpart TMOS_EFI fat32/);
  assert.match(installer, /name 1 TMOS_EFI/);
  assert.match(installer, /mkpart TMOS ext4/);
  assert.match(installer, /name 2 TMOS/);
  assert.match(installer, /mkfs\.vfat[^\n]*-n TMOS_EFI/);
  assert.match(installer, /mkfs\.ext4[^\n]*-L TMOS/);
  assert.doesNotMatch(installer, /TTOS_(?:EFI|ROOT)/);
  assert.match(installer, /UUID=\$\{root_uuid\}/);
  assert.match(installer, /UUID=\$\{esp_uuid\}/);
});

test.skip('GNOME physical power key remains interactive and requires fresh admin auth', () => {
  const installGnome = fs.readFileSync(path.join(ROOT, 'runtime/config/install/desktop.sh'), 'utf8');
  const powerDefaults = fs.readFileSync(path.join(ROOT, 'runtime/config/desktop/etc/dconf/db/local.d/10-tmos-power-button'), 'utf8');
  const powerLocks = fs.readFileSync(path.join(ROOT, 'runtime/config/desktop/etc/dconf/db/local.d/locks/10-tmos-power-button'), 'utf8');
  const polkit = fs.readFileSync(path.join(ROOT, 'runtime/config/desktop/etc/polkit-1/rules.d/80-tmos-power-auth.rules'), 'utf8');
  assert.match(installGnome, /org\.gnome\.settings-daemon\.plugins\.media-keys:power-static[\s\S]*?key_value="\['XF86PowerOff'\]"/);
  assert.match(powerDefaults, /power-button-action='interactive'/);
  assert.match(powerLocks, /^\/org\/gnome\/settings-daemon\/plugins\/power\/power-button-action\s*$/m);
  assert.match(polkit, /org\.freedesktop\.login1\.power-off/);
  assert.match(polkit, /polkit\.Result\.AUTH_ADMIN/);
  assert.doesNotMatch(polkit, /AUTH_ADMIN_KEEP/);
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

test.skip('GNOME pre-format check matches the tarball app layout on the media', () => {
  const installer = fs.readFileSync(path.join(ROOT, 'runtime/config/initrd-overlay/usr/libexec/tt-install-target'), 'utf8');
  const staging = fs.readFileSync(path.join(ROOT, 'build/stage-tmos-apps.cjs'), 'utf8');
  const gnome = fs.readFileSync(path.join(ROOT, 'runtime/config/install/desktop.sh'), 'utf8');
  // The media ships "<app>-<version>.tar.gz" archives plus app-versions.json /
  // installed-apps.txt; the old apps/TMA..apps/TMV directory names never exist
  // there, so a GNOME install failed before formatting the target disk.
  assert.doesNotMatch(installer, /apps\/TMA\b/);
  assert.match(installer, /apps\/app-versions\.json apps\/installed-apps\.txt/);
  assert.match(installer, /while read -r local_app_name local_app_version local_app_archive local_app_extra/);
  assert.match(installer, /\[\[ \$local_app_archive == \*\.tar\.gz && -z \$\{local_app_extra:-\} && -n \$local_app_name \]\] \|\| continue/);
  assert.match(installer, /< \/run\/install\/media\/repo\/apps\/installed-apps\.txt/);
  // Staging, the GNOME installer and the pre-format check must agree on the
  // app set: every archive gnome.sh extracts has to be staged, and the
  // manifest the check reads is written by the same staging script.
  const staged = staging.match(/const apps = \[([^\]]+)\]/)[1]
    .split(',').map((name) => name.trim().replace(/['"]/g, ''));
  const installed = gnome.match(/apps=\(([^)]+)\)/)[1].trim().split(/\s+/);
  assert.deepEqual(installed, staged);
  assert.ok(staged.length >= 8);
});


test('VM Mesa builds llvmpipe plus software Vulkan and ships no vendor driver', () => {
  const fs = require('node:fs');
  const path = require('node:path');
  const root = path.resolve(__dirname, '..');
  const read = file => fs.readFileSync(path.join(root, file), 'utf8');
  const build = read('build/build-vm-mesa.sh');
  const verify = read('build/verify-vm-mesa-payload.sh');
  const rpm = read('build/build-vm-mesa-rpm.sh');
  const target = read('runtime/config/initrd-overlay/usr/libexec/tt-install-target');
  assert.match(build, /-Dgallium-drivers=llvmpipe -Dvulkan-drivers=swrast/);
  assert.match(build, /"gallium":"llvmpipe","vulkan":"swrast","platforms":"wayland,x11","glvnd":"enabled"/);
  assert.match(verify, /libvulkan_lvp/);
  assert.match(verify, /lvp_icd/);
  assert.match(verify, /software DRI driver is missing/);
  assert.match(rpm, /rm -f %\{buildroot\}\/usr\/lib64\/dri\/vmwgfx_dri\.so/);
  assert.match(rpm, /VM Mesa RPM must not ship real-GPU driver/);
  assert.match(target, /mesa_package="tmos-vm-mesa"/);
  assert.match(target, /vm\) gpu_initramfs_drivers=\(virtio_gpu bochs qxl\)/);
});
