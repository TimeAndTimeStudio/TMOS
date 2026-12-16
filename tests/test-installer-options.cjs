'use strict';

// Installer option and server-app payload guards. The installed image selects
// Intel Bluetooth and the optional TMGit entry at install time; the media
// ships TMSystem/TMGit archives without their runtime data directories.

const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const {execFileSync} = require('node:child_process');
const test = require('node:test');

const root = path.resolve(__dirname, '..');
const read = (...parts) => fs.readFileSync(path.join(root, ...parts), 'utf8');
const installer = read('installer', 'src', 'main.c');
const target = read('runtime', 'config', 'initrd-overlay', 'usr', 'libexec', 'tt-install-target');
const serverProfile = read('config', 'packages', 'server-profile.txt');
const gnomeProfile = read('config', 'packages', 'desktop-profile.txt');
const verify = read('build', 'verify-usb.sh');

test('the Intel GNOME installer asks about Bluetooth, defaulting to yes', () => {
  assert.match(installer, /tt_step_switch\("Intel Bluetooth support", "bluetooth",\s+"Off", "On"/);
  assert.match(installer, /snprintf\(settings->bluetooth, sizeof\(settings->bluetooth\), "on"\)/);
  assert.match(installer, /--bluetooth=%s/);
  assert.match(installer, /TT_INSTALL_BLUETOOTH/);
});

test('the server installer asks about TMGit, defaulting to no', () => {
  assert.match(installer, /tt_step_switch\("TMGit", "tmgit", "Off", "On"/);
  assert.match(installer, /snprintf\(settings->tmgit, sizeof\(settings->tmgit\), "off"\)/);
  assert.match(installer, /--tmgit=%s/);
  assert.match(installer, /TT_INSTALL_TMGIT/);
});

test('tt-install-target parses and validates both new options', () => {
  assert.match(target, /--bluetooth=on\|--bluetooth=off/);
  assert.match(target, /--tmgit=on\|--tmgit=off/);
  assert.match(target, /bluetooth_support=off/);
  assert.match(target, /tmgit_support=off/);
  assert.match(target, /\$# -ge 7 && \$# -le 11/);
  assert.match(target, /\$bluetooth_support == on \|\| \$bluetooth_support == off/);
  assert.match(target, /\$tmgit_support == on \|\| \$tmgit_support == off/);
  assert.match(target, /packages\+=\(nodejs tmux\)/);
  assert.doesNotMatch(serverProfile, /^openssh-server$/m);
  assert.match(target, /if \[\[ \$tmgit_support == on \]\]; then packages\+=\(git\); fi/);
});

test('Intel Bluetooth firmware is installed only for the Intel GNOME choice', () => {
  assert.match(target, /\$install_profile == gnome && \$install_gpu == intel && \$bluetooth_support == on/);
  assert.match(target, /packages\+=\(iwlbluetooth-firmware\)/);
  assert.match(target, /bluetooth_policy=intel/);
  assert.match(target, /"\$wifi_support" "\$gpu_firmware_policy" "\$bluetooth_policy"/);
  assert.match(target, /ibt-\*\.sfi/);
  assert.match(gnomeProfile, /^iwlbluetooth-firmware$/m);
});

test('the installed kernel command line hands the framebuffer to Plymouth', () => {
  assert.match(target, /vt\.handoff=7/);
});

test('server profile installs TMSystem always and seeds TMGit only when chosen', () => {
  assert.match(target, /step_header 'Installing the server applications'/);
  assert.match(target, /'Installing the server applications'\) current_step_id=server-apps/);
  assert.match(target, /run_tool chroot "\$target" chown -R "\$username:\$username"/);
  assert.match(target, /No live resolver configuration was found/);
  assert.match(target, /elif \[\[ \$install_profile == server \]\]; then\s+ids\+=\(server-apps\)/);
  assert.match(target, /if \[\[ \$server_id == tmgit && \$tmgit_support != on \]\]; then continue; fi/);
  assert.match(target, /enable tmsystem\.service/);
  assert.match(target, /\/etc\/systemd\/system\/tmsystem\.service/);
  assert.match(target, /"enabled": true/);
  assert.match(target, /env DATA_DIR=\/var\/lib\/tmos\/tmgit HOST=127\.0\.0\.1 PORT=8000 node server\/index\.js/);
  assert.match(target, /chmod 0600 "\$target\/var\/lib\/tmos\/tmsystem\/startup\.json"/);
  // TMGit must not add a systemd unit of its own.
  assert.doesNotMatch(target, /tmgit\.service/);
});

test('offline installation never contacts Fedora metalinks from the chroot', () => {
  // fedora-repos also writes /usr/share/dnf5/repos.d. Restricting reposdir in
  // the target's dnf.conf keeps chroot transactions on the file:// snapshot.
  assert.match(target, /reposdir=\/etc\/yum\.repos\.d/);
});

test('GNOME installs the runtime packages the bundled apps call', () => {
  for (const packageName of ['nss', 'parted', 'e2fsprogs', 'dosfstools',
    'exfatprogs', 'xdg-utils']) {
    assert.match(gnomeProfile, new RegExp(`^${packageName}$`, 'm'));
  }
  const gnomeInstall = read('runtime', 'config', 'install', 'gnome.sh');
  assert.match(gnomeInstall, /\n\s+nss\n\s+parted\n\s+e2fsprogs\n\s+dosfstools\n\s+exfatprogs\n\s+xdg-utils\n/);
});

test('the server profile ships the Node.js and Git runtime TMGit needs', () => {
  for (const packageName of ['nodejs', 'tmux', 'git']) {
    assert.match(serverProfile, new RegExp(`^${packageName}$`, 'm'));
  }
});

test('only GNOME selects a GPU and installs the graphics stack', () => {
  // The installer asks for the profile first, then asks about the GPU only
  // inside the GNOME branch. Minimal/server pass --gpu=none.
  const profileIndex = installer.indexOf('Installation type [');
  const gpuIndex = installer.indexOf('Graphics driver target');
  assert.ok(profileIndex >= 0 && gpuIndex > profileIndex, 'profile must be asked before the GPU');
  assert.match(installer, /snprintf\(settings->gpu, sizeof\(settings->gpu\), "none"\)/);
  assert.match(installer, /strcmp\(settings->profile, "gnome"\) == 0/);
  assert.match(installer, /case TT_STEP_GPU:\s+return strcmp\(settings->profile, "gnome"\) == 0;/);
  assert.match(installer, /2\) Intel N100\n  3\) VM \(virtual GPU\)/);
  assert.doesNotMatch(installer, /Older Intel GPUs such as the i5 3rd gen/);
  assert.match(target, /--gpu=amd\|--gpu=intel\|--gpu=vm\|--gpu=none\)/);
  assert.match(target, /graphics_enabled=off/);
  assert.match(target, /\[\[ \$install_profile == gnome \]\] && graphics_enabled=on/);
  assert.match(target, /The GNOME profile requires --gpu=amd, --gpu=intel, or --gpu=vm/);
  assert.match(target, /Minimal and server profiles do not install a graphics stack/);
  const graphicsGuard = target.indexOf('if [[ $graphics_enabled == on ]]; then');
  const mesaPackage = target.indexOf('packages+=("/run/install/media/repo/packages/$mesa_package.rpm")');
  const vulkan = target.indexOf('packages+=(vulkan-loader)');
  assert.ok(graphicsGuard >= 0 && mesaPackage > graphicsGuard && vulkan > graphicsGuard,
    'Mesa and Vulkan packages must sit behind the GNOME graphics guard');
  assert.ok(target.includes('if [[ $install_gpu == amd ]]; then packages+=(ocl-icd); fi'),
    'ocl-icd must be installed only for GNOME + AMD');
});

test('r re-enters only the current field and review has no restart', () => {
  // Every confirm reads [r] as "re-enter this value", so each step loops on
  // its own prompt instead of resetting the whole form.
  assert.match(installer, /\[Y\] next  \[r\] re-enter  \[b\] back/);
  assert.match(installer, /\[Y\] next  \[r\] re-enter: /);
  assert.match(installer, /\[Y\] install  \[b\] back to password/);
  assert.doesNotMatch(installer, /\[Y\] install  \[r\]/);
  assert.doesNotMatch(installer, /tt_settings_defaults\(&settings\);\n\s+step = TT_STEP_DISK;/);
  for (const step of ['tt_step_disk', 'tt_step_profile', 'tt_step_gpu',
    'tt_step_switch', 'tt_step_name', 'tt_step_username', 'tt_step_hostname',
    'tt_step_password']) {
    const start = installer.indexOf(`static enum tt_action ${step}(`);
    const end = installer.indexOf('\nstatic ', start + 1);
    assert.ok(start >= 0 && end > start, `${step} must be defined`);
    assert.match(installer.slice(start, end), /TT_ACTION_RESTART/,
      `${step} must handle restart`);
  }
});

test('b shows the stored value before re-asking', () => {
  // Back navigation turns on revisit mode, so each already-answered step
  // offers [Y] next / [r] re-enter / [b] back without re-asking first.
  assert.match(installer, /revisit_mode = true;/);
  for (const step of ['tt_step_disk', 'tt_step_profile', 'tt_step_gpu',
    'tt_step_name', 'tt_step_username', 'tt_step_hostname',
    'tt_step_password']) {
    assert.match(installer,
      new RegExp(`static enum tt_action ${step}\\(struct tt_install_settings \\*settings,\\s*bool revisit\\)`),
      `${step} must accept the revisit flag`);
  }
  assert.match(installer,
    /static enum tt_action tt_step_switch\([\s\S]*?bool revisit\)/);
  const start = installer.indexOf('static enum tt_action tt_step_password(');
  const end = installer.indexOf('\nstatic ', start + 1);
  assert.ok(start >= 0 && end > start, 'tt_step_password must be defined');
  const password = installer.slice(start, end);
  assert.ok(password.includes("if (revisit && settings->password[0] != '\\0')"),
    'password revisit must guard on a stored value');
  assert.match(password, /tt_confirm_step\("password", "\*{8}", true\)/);
  const dispatch = installer.slice(installer.indexOf('static int configure_installation(void)'));
  for (const step of ['tt_step_disk', 'tt_step_profile', 'tt_step_gpu',
    'tt_step_name', 'tt_step_username', 'tt_step_hostname',
    'tt_step_password']) {
    assert.match(dispatch, new RegExp(`${step}\\(&settings, revisit_mode\\)`),
      `${step} must receive revisit mode`);
  }
});

test('only end of input cancels; empty Enter and overlong input re-prompt', () => {
  assert.match(installer, /static int tt_read_wizard_line\(/);
  assert.match(installer, /That value is too long; enter a shorter one\./);
  const bodyOf = (name) => {
    const start = installer.indexOf(`static enum tt_action ${name}(`);
    const end = installer.indexOf('\nstatic ', start + 1);
    assert.ok(start >= 0 && end > start, `${name} must be defined`);
    return installer.slice(start, end);
  };
  const review = bodyOf('tt_step_review');
  assert.doesNotMatch(review, /answer\[0\] == '\\\\0'/);
  assert.match(review, /strcasecmp\(answer, "y"\) == 0/);
  const password = bodyOf('tt_step_password');
  assert.match(password, /Enter a password with at least 8 characters/);
  assert.match(password, /continue;/);
});

test('the disk prompt repeats instead of cancelling on an empty answer', () => {
  assert.match(installer, /Disk number \[%zu\] \(Enter keeps\)/);
  assert.match(installer,
    /Enter a number from 1 to %zu\.\\n", disk_count\);\s+continue;/);
  assert.doesNotMatch(installer, /Disk number \(Enter cancels\)/);
  assert.doesNotMatch(installer, /Disk selection cancelled/);
  // No disk attached: offer a rescan loop instead of cancelling immediately.
  assert.match(installer, /Press Enter to rescan: /);
  assert.match(installer, /No eligible installation disks were detected\./);
  assert.doesNotMatch(installer,
    /No eligible installation disks were detected\.\\n"\);\s+return TT_ACTION_CANCEL;/);
});

test('Ctrl+C and Ctrl+D are ignored during the setup form', () => {
  assert.match(installer,
    /ignore_int\.sa_handler = SIG_IGN;\s+\(void\)sigemptyset\(&ignore_int\.sa_mask\);\s+\(void\)sigaction\(SIGINT, &ignore_int, NULL\);/);
  assert.match(installer, /Ctrl\+D is disabled; finish the form to continue\./);
  assert.match(installer, /if \(!isatty\(STDIN_FILENO\)\) \{\s+return 1;/);
  assert.match(installer, /clearerr\(stdin\);/);
  assert.doesNotMatch(installer, /Ctrl\+D cancels/);
});

test('verify-usb covers the new options instead of the removed comps group', () => {
  assert.doesNotMatch(verify, /run_dnf group-install/);
  assert.match(verify, /vt\.handoff=7/);
  assert.match(verify, /--bluetooth=on\|--bluetooth=off/);
  assert.match(verify, /--tmgit=on\|--tmgit=off/);
  assert.match(verify, /iwlbluetooth-firmware/);
  assert.match(verify, /server-apps\/server-apps[.]json/);
  assert.match(verify, /Unexpected visible application entries/);
});

test('the server app packer excludes runtime state and records checksums', (t) => {
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'tmos-server-apps-'));
  t.after(() => fs.rmSync(temp, {recursive: true, force: true}));
  const serverRoot = path.join(temp, 'Server App');
  for (const [app, version] of [['TMSystem', '1.2.3'], ['TMGit', '4.5.6']]) {
    const dir = path.join(serverRoot, app);
    fs.mkdirSync(path.join(dir, 'server'), {recursive: true});
    fs.mkdirSync(path.join(dir, 'data'), {recursive: true});
    fs.mkdirSync(path.join(dir, 'node_modules'), {recursive: true});
    fs.writeFileSync(path.join(dir, 'package.json'), JSON.stringify({name: app, version}));
    fs.writeFileSync(path.join(dir, 'server', 'index.js'), '// app\n');
    fs.writeFileSync(path.join(dir, 'data', 'state.db'), 'must not ship');
    fs.writeFileSync(path.join(dir, 'node_modules', 'dep.js'), 'must not ship');
  }
  const output = path.join(temp, 'out');
  execFileSync(process.execPath, [path.join(root, 'build', 'stage-server-apps.cjs'), serverRoot, output], {stdio: 'pipe'});

  const manifest = JSON.parse(fs.readFileSync(path.join(output, 'server-apps.json'), 'utf8'));
  assert.equal(manifest.tmsystem.version, '1.2.3');
  assert.equal(manifest.tmgit.version, '4.5.6');
  for (const app of ['tmsystem', 'tmgit']) {
    const archive = path.join(output, manifest[app].archive);
    assert.ok(fs.existsSync(`${archive}.sha256`));
    const listing = execFileSync('tar', ['-tzf', archive], {encoding: 'utf8'});
    assert.match(listing, /server\/index[.]js/);
    assert.doesNotMatch(listing, /(^|\/)data\//);
    assert.doesNotMatch(listing, /node_modules/);
  }
});

test('VM GPU target installs hypervisor DRM drivers without vendor firmware', () => {
  assert.match(installer, /3\) VM \(virtual GPU\)/);
  assert.match(installer, /strcmp\(answer, "3"\) == 0 \|\| strcmp\(answer, "vm"\) == 0/);
  assert.match(installer, /strncmp\(vendor, "0x1234", 6U\) == 0/);
  assert.match(installer, /strncmp\(vendor, "0x1af4", 6U\) == 0/);
  assert.doesNotMatch(installer, /strncmp\(vendor, "0x15ad", 6U\) == 0/);
  assert.doesNotMatch(installer, /strncmp\(vendor, "0x80ee", 6U\) == 0/);
  assert.match(target, /--gpu=amd\|--gpu=intel\|--gpu=vm\|--gpu=none\)/);
  assert.match(target, /vm\) gpu_firmware_policy=none; gpu_firmware_family=all/);
  assert.match(target, /vm\) gpu_initramfs_drivers=\(virtio_gpu bochs qxl\)/);
  assert.match(target, /dracut_omit_drivers="nouveau radeon amdgpu i915 xe/);
  assert.match(target, /mesa_package="tmos-vm-mesa"/);
  assert.match(target, /VM graphics target selected; skipping vendor GPU firmware/);
  const vmPolicy = read('runtime', 'config', 'gpu-policy', 'vm', 'etc', 'modprobe.d', 'tmos-gpu-policy.conf');
  assert.match(vmPolicy, /blacklist amdgpu/);
  assert.match(vmPolicy, /blacklist i915/);
  assert.match(vmPolicy, /blacklist vmwgfx/);
  assert.doesNotMatch(vmPolicy, /blacklist virtio_gpu/);
  assert.doesNotMatch(vmPolicy, /blacklist bochs/);
  assert.match(verify, /repo\/gpu-policy\/vm\/etc\/modprobe\.d\/tmos-gpu-policy\.conf/);
  assert.match(target, /sed 's\/_\/\[-_\]\/g'/);
});
