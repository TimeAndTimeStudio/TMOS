'use strict';
const { test } = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const scripts = path.resolve(__dirname, '../App/TMB/scripts');
const checkout = process.env.TMB_SRC || path.join(os.homedir(), 'chromium-tmb/src');
// Integration fixture uses real pinned Chromium sources; no checkout mutations,
// app launch, D-Bus requests, or access to browser profile data.
const files = [
  'chrome/browser/external_protocol/external_protocol_handler.cc',
  'chrome/browser/external_protocol/BUILD.gn',
  'chrome/browser/platform_util_linux.cc',
  'ui/linux/dark_mode_manager_linux.cc',
  'ui/base/idle/idle_linux.cc',
  'services/device/wake_lock/power_save_blocker/power_save_blocker_linux.cc',
  'components/system_media_controls/linux/system_media_controls_linux.cc',
  'chrome/browser/notifications/notification_platform_bridge_linux.cc',
  'services/device/geolocation/location_provider_linux_portal.cc',
  'services/device/geolocation/wifi_data_provider_linux.cc',
  'components/os_crypt/async/browser/secret_portal_key_provider.cc',
  'components/os_crypt/async/browser/freedesktop_secret_key_provider.cc',
  'ui/base/accelerators/global_accelerator_listener/global_accelerator_listener_linux.cc',
  'chrome/browser/ui/views/eye_dropper/eye_dropper_portal.cc',
  'chrome/browser/web_applications/os_integration/dynamic_launcher_portal.cc',
  'chrome/browser/shell_integration_linux.cc',
  'chrome/browser/ui/views/status_icons/status_tray_linux.cc',
];
test('TMB isolation preserves file handling, is repeatable, and validates before writing',
  { skip: !files.every(file => fs.existsSync(path.join(checkout, file))) }, () => {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), 'tmb-desktop-test-'));
    try {
      for (const file of files) {
        fs.mkdirSync(path.dirname(path.join(root, file)), { recursive: true });
        fs.copyFileSync(path.join(checkout, file), path.join(root, file));
      }
      const run = name => spawnSync(process.execPath, [path.join(scripts, name), root], { encoding: 'utf8' });
      assert.equal(run('mailto_notice_tmb.cjs').status, 0);
      const platform = path.join(root, 'chrome/browser/platform_util_linux.cc');
      const before = fs.readFileSync(platform, 'utf8');
      const fileMethods = before.slice(0, before.lastIndexOf('\nvoid OpenExternal(const GURL& url) {'));
      let result = run('disable_desktop_handoffs_tmb.cjs');
      assert.equal(result.status, 0, result.stderr);
      const after = fs.readFileSync(platform, 'utf8');
      assert.ok(after.startsWith(fileMethods), 'All file/portal implementation must remain byte-identical');
      assert.match(after, /if \(!url\.SchemeIsFile\(\)\) return;/);
      const protocol = fs.readFileSync(path.join(root, files[0]), 'utf8');
      assert.equal((protocol.match(/!url\.SchemeIsFile\(\) && !url\.SchemeIs\("mailto"\)/g) || []).length, 2);
      assert.equal((protocol.match(/Opening external apps is not supported in TMB\./g) || []).length, 1);
      for (const [signature, downstream] of [
        ['void ExternalProtocolHandler::LaunchUrl(', 'GetBlockStateWithDelegate('],
        ['void ExternalProtocolHandler::LaunchUrlWithoutSecurityCheck(', 'LaunchUrlWithoutSecurityCheckWithDelegate('],
      ]) {
        const start = protocol.indexOf(signature);
        const end = protocol.indexOf('\n}\n', start);
        const entrypoint = protocol.slice(start, end);
        const gate = entrypoint.indexOf('TMB desktop isolation: non-file external protocols.');
        assert.ok(gate >= 0);
        assert.ok(entrypoint.indexOf('ShowExternalAppUnsupportedMessage(') > gate);
        assert.ok(entrypoint.indexOf('return;') > gate);
        assert.ok(entrypoint.indexOf('return;') < entrypoint.indexOf(downstream),
          'External app requests must stop before handler lookup or dispatch');
      }
      const schemes = ['appstream://org.kde.dolphin.desktop', 'apt://install', 'snap://install',
        'market://details', 'steam://open', 'tel:+1', 'magnet:?xt=test'];
      for (const uri of schemes) {
        const scheme = new URL(uri).protocol.slice(0, -1).toLowerCase();
        assert.notEqual(scheme, 'file');
        assert.notEqual(scheme, 'mailto');
        assert.match(protocol, /!url\.SchemeIsFile\(\) && !url\.SchemeIs\("mailto"\)/,
          `${uri} must take the blocked non-file branch`);
      }
      assert.match(protocol, /url\.SchemeIs\("mailto"\)[\s\S]*send the email yourself/,
        'mailto must keep its local notice behavior');
      assert.match(protocol, /g_accept_requests = false;[\s\S]*Opening external apps is not supported in TMB\./,
        'Repeated page requests must be limited by Chromium anti-flood state');
      const media = fs.readFileSync(path.join(root, files[6]), 'utf8');
      for (const id of ['next', 'previous', 'play-pause', 'seek', 'playback', 'thumbnail', 'metadata', 'position', 'position-timer']) {
        assert.ok(media.includes('mpris-safe-' + id + '.'), 'Missing null-safe media method: ' + id);
      }
      const secretPortal = fs.readFileSync(path.join(root, files[10]), 'utf8');
      const secretService = fs.readFileSync(path.join(root, files[11]), 'utf8');
      assert.match(secretPortal, /Run\(\s*"tmb-secret-portal-disabled",/,
        'Disabled portal key providers still need a nonempty Chromium key tag');
      assert.match(secretService, /Run\(\s*"tmb-desktop-keyrings-disabled",/,
        'Disabled desktop key providers still need a nonempty Chromium key tag');
      assert.doesNotMatch(secretPortal + secretService, /Run\(\s*std::string\(\),\s*base::unexpected/,
        'An empty OSCrypt tag triggers CHECK in OSCryptAsync::HandleKey');
      const tray = fs.readFileSync(path.join(root, files[16]), 'utf8');
      assert.match(tray, /TMB desktop isolation: status-tray\.[\s\S]*return nullptr;/,
        'Status tray creation must not register with the desktop session');
      const snapshot = files.map(file => fs.readFileSync(path.join(root, file), 'utf8'));
      result = run('disable_desktop_handoffs_tmb.cjs');
      assert.equal(result.status, 0, result.stderr);
      files.forEach((file, index) => assert.equal(fs.readFileSync(path.join(root, file), 'utf8'), snapshot[index]));
      // Missing source anchors must fail before any earlier file is rewritten.
      fs.writeFileSync(path.join(root, files.at(-1)), 'incompatible Chromium source');
      const platformUnpatched = before.replaceAll('// TMB desktop isolation:', '// Unapplied test marker:');
      fs.writeFileSync(platform, platformUnpatched);
      result = run('disable_desktop_handoffs_tmb.cjs');
      assert.notEqual(result.status, 0);
      assert.equal(fs.readFileSync(platform, 'utf8'), platformUnpatched);
    } finally { fs.rmSync(root, { recursive: true, force: true }); }
  });
