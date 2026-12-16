'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.resolve(__dirname, '..');
const controller = fs.readFileSync(path.join(ROOT, 'build/run-qemu-build.sh'), 'utf8');
const entrypoint = fs.readFileSync(path.join(ROOT, 'build.sh'), 'utf8');
const selector = fs.readFileSync(path.join(ROOT, 'build/select-build-versions.sh'), 'utf8');
const initramfs = fs.readFileSync(path.join(ROOT, 'build/build-initramfs.sh'), 'utf8');
const hostCheck = fs.readFileSync(path.join(ROOT, 'build/check-host.sh'), 'utf8');

test('image build dispatches to the KVM Fedora guest and has an explicit guest entry', () => {
  assert.match(entrypoint, /TMOS_BUILD_GUEST:-0\} != 1/);
  assert.match(entrypoint, /TMOS_BUILD_GUEST:-0\} == 1[\s\S]{0,120}TMOS_CLI_SUDO_POLICY=required/);
  assert.match(entrypoint, /build\/run-qemu-build\.sh/);
  assert.match(selector, /TMOS_BUILD_GUEST:-0\} == 1/);
  assert.match(controller, /-machine q35,accel=kvm/);
  assert.doesNotMatch(controller, /accel=tcg/);
  assert.match(controller, /KVM is unavailable[\s\S]{0,100}refusing to fall back to TCG/);
});

test('Fedora VM download verifies the signed checksum and pins the SSH host key', () => {
  assert.match(controller, /gpgv --keyring/);
  assert.match(controller, /sha256sum --check --status/);
  assert.match(controller, /rm -f -- "\$BUILD_DISK" "\$BUILD_DISK\.sha256"/);
  assert.match(controller, /mv -- "\$image_tmp" "\$BUILD_DISK"/);
  assert.match(controller, /StrictHostKeyChecking=yes/);
  assert.match(controller, /expected_host_fp/);
  assert.match(controller, /sudo dnf --setopt=install_weak_deps=False install -y nodejs/);
  assert.match(controller, /dl\.fedoraproject\.org\/pub\/fedora\/linux\/releases/);
  assert.match(controller, /dl\.fedoraproject\.org\/pub\/fedora\/linux\/updates/);
  assert.match(controller, /Node\.js is unavailable in the Fedora build guest/);
});

test('build guest reads one locked manifest and returns an atomic verified image', () => {
  assert.match(selector, /guest build requires the host selection manifest/);
  assert.match(selector, /guest manifest contains invalid locked versions/);
  assert.match(controller, /sourceSnapshotSha256/);
  assert.match(controller, /image checksum changed while copying from Fedora VM/);
  assert.match(controller, /mv -f -- "\$release_tmp" "\$release"/);
  assert.match(controller, /audit-chromium-shells\.cjs" snapshot/);
  assert.match(entrypoint, /audit-chromium-shells\.cjs" verify/);
  assert.doesNotMatch(entrypoint.slice(0, entrypoint.indexOf("tma_ui_bootstrap 'TMOS IMAGE BUILD'")), /audit-chromium-shells/);
  assert.match(hostCheck, /cmake meson ninja/);
  assert.match(hostCheck, /\[cmake\]=cmake/);
  assert.match(hostCheck, /nproc node\)/);
  assert.match(hostCheck, /rpm2cpio rpmbuild/);
  assert.match(hostCheck, /\[rpmbuild\]=rpm-build/);
  assert.match(hostCheck, /\[node\]=nodejs/);
  assert.match(hostCheck, /tma_tool_progress host-install[\s\S]{0,180}sudo dnf install -y/);
  assert.match(hostCheck, /storage_fs=.*stat -f -c %T/);
  assert.match(hostCheck, /storage_fs == btrfs && \$free_inodes == 0/);
});

test('guest reports stages to the host and initramfs keeps physical and virtual drivers', () => {
  assert.match(entrypoint, /TMOS_GUEST_PROGRESS_FILE/);
  assert.match(entrypoint, />>"\$TMOS_GUEST_PROGRESS_FILE"/);
  assert.match(controller, /while \(\( !unit_done \)\)/);
  assert.match(controller, /tail -n \+\$\(\(progress_lines \+ 1\)\)/);
  assert.match(controller, /systemd-run --unit=.*--uid=tmosbuild/);
  assert.doesNotMatch(controller, /systemd-run --unit=[^\n]*--wait/);
  assert.match(controller, /journalctl --follow --unit=/);
  assert.doesNotMatch(controller, /sudo systemd-run[^\n]*--pipe/);
  assert.match(initramfs, /--hostonly-mode sloppy/);
  assert.match(initramfs, /LIVE_RPM_ROOT=.*payload\/live-rpms/);
  assert.match(initramfs, /RPM_ROOT=.*payload\/rpms/);
  assert.match(initramfs, /for package_name in kernel-core kernel-modules-core kernel-modules; do/);
  assert.match(initramfs, /find "\$RPM_ROOT" .*"\$package_name-\*\.rpm"/);
  assert.match(initramfs, /sudo dnf install -y "\$\{kernel_rpms\[@\]\}"/);
  assert.match(initramfs, /sudo dnf install -y "\$\{plymouth_rpms\[@\]\}"/);
  for (const driver of ['amdgpu', 'i915', 'nvme', 'ahci', 'virtio_pci', 'virtio_blk', 'virtio_net']) {
    assert.ok(initramfs.includes(driver), `missing forced initramfs driver ${driver}`);
  }
});

test('visible QEMU console requires GTK support and VM cleanup is tied to the controller', () => {
  assert.match(controller, /qemu-ui-gtk/);
  assert.match(controller, /cloud-utils genisoimage/);
  assert.match(controller, /cloud-localds genisoimage/);
  assert.match(controller, /-display gtk,gl=off/);
  assert.match(controller, /trap stop_vm EXIT/);
  assert.match(controller, /kill -TERM "\$QEMU_PID"/);
});

test('unit polling ignores registration races and never trusts running-unit defaults', () => {
  // A unit that systemd-run has not registered yet must not be treated as
  // finished; an unknown unit reports LoadState=not-found/ActiveState=inactive.
  assert.match(controller, /unit_load == 'not-found'/);
  assert.match(controller, /unit_seen == 0/);
  assert.match(controller, /systemctl show -p LoadState -p ActiveState/);
  assert.match(controller, /RemainAfterExit=yes/);
  assert.match(controller, /SubState/);
  // While a unit runs, Result=success and ExecMainStatus=0 are defaults, so
  // completion is detected from SubState and the final check still requires
  // LoadState=loaded plus a successful Result/ExecMainStatus.
  assert.match(controller, /final_result != success/);
});

test('bootstrap SSH commands retry transport failures after package installs', () => {
  assert.match(controller, /^guest_ssh\(\) \{/m);
  assert.match(controller, /\(\( status == 255 \)\) \|\| return "\$status"/);
  // `$?` after a failed `if` without else is 0, which silently turned every
  // guest_ssh failure into success. The else branch keeps the real status.
  assert.match(controller,
    /if ssh "\$\{ssh_opts\[@\]\}" tmosbuild@127[.]0[.]0[.]1 "\$@"; then\n\s+return 0\n\s+else\n\s+status=\$\?\n\s+fi/);
  assert.match(controller, /guest_ssh "rpm -E '%\{fedora\}'"/);
  assert.match(controller, /guest_ssh 'sudo dnf --setopt=install_weak_deps=False install -y nodejs'/);
  assert.match(controller, /guest_ssh 'node --version' >\/dev\/null/);
});
