'use strict';
const {test} = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const patcher = require('../App/TMA/scripts/patch-tmb-source.cjs');
const fixtures = {
  'third_party/blink/renderer/modules/mediastream/media_devices.cc': `
bool TransientActivationRequirementSatisfied(LocalDOMWindow* window) { return true; }
MediaStreamConstraints* ToMediaStreamConstraints(
    const DisplayMediaStreamOptions* source) { return nullptr; }
ScriptPromise<IDLSequence<MediaStream>> MediaDevices::getAllScreensMedia(
    ScriptState* script_state, ExceptionState& exception_state) {
  if (true) { SendUserMediaRequest(); }
  return promise;
}
ScriptPromise<MediaStream> MediaDevices::getDisplayMedia(
    ScriptState* script_state,
    const DisplayMediaStreamOptions* options,
    ExceptionState& exception_state) {
  if (true) { SendUserMediaRequest(); }
  return promise;
}
`,
  'chrome/browser/ui/views/page_info/page_info_main_view.cc': `
void PageInfoMainView::Init() {
  int link_text_id = 0;
  int tooltip_text_id = 0;
  if (ui_delegate_->ShouldShowSiteSettings(&link_text_id, &tooltip_text_id)) {
    site_settings_link_ = MakeButton();
  }
}
void PageInfoMainView::SetCookieInfo(const CookiesInfo& cookie_info) {
  if (cookie_button_ != nullptr) return;
  cookie_button_ = MakeButton();
}
`,
  'chrome/browser/ui/views/page_info/permission_toggle_row_view.cc': `
if (permission_.is_one_time ||
    permissions::PermissionUtil::DoesSupportTemporaryGrants(permission_.type) ||
    (permission_.type == ContentSettingsType::FILE_SYSTEM_WRITE_GUARD &&
     base::FeatureList::IsEnabled(
         features::kFileSystemAccessPersistentPermissions)) ||
    (permission_.type == ContentSettingsType::AUTO_PICTURE_IN_PICTURE &&
     base::FeatureList::IsEnabled(
         media::kAutoPictureInPicturePageInfoDetails))) {
  MakeSubpageArrow();
}
`,
  'content/public/browser/webui_config_map.cc': `
WebUIConfig* GetConfig(const GURL& url) {
  if (url.SchemeIs("tmb")) {
    const auto host = url.host();
    if (host != "settings") return nullptr;
  }
  return FindConfig(url);
}
`,
};

test('TMB disables screen capture and removes the requested site controls idempotently', () => {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'tmb-site-controls-'));
  try {
    for (const [name, contents] of Object.entries(fixtures)) {
      const target = path.join(root, name);
      fs.mkdirSync(path.dirname(target), {recursive: true});
      fs.writeFileSync(target, contents);
    }
    const run = action => patcher.actions[action](root);
    for (const action of ['screenCapture', 'pageInfo', 'settingsContent']) {
      assert.doesNotThrow(() => run(action), action);
    }
    const once = Object.keys(fixtures).map(name => fs.readFileSync(path.join(root, name), 'utf8'));
    for (const action of ['screenCapture', 'pageInfo', 'settingsContent']) {
      assert.doesNotThrow(() => run(action), `${action} repeat`);
    }
    assert.deepEqual(Object.keys(fixtures).map(name => fs.readFileSync(path.join(root, name), 'utf8')), once);
    const media = once[0];
    assert.equal((media.match(/Screen sharing is not supported in TMB\./g) || []).length, 4);
    assert.doesNotMatch(media, /SendUserMediaRequest/);
    assert.equal((media.match(/\[\[maybe_unused\]\]/g) || []).length, 2);
    assert.match(once[1], /TMB removes the Site settings button/);
    assert.match(once[1], /TMB removes the Cookies and site data row/);
    assert.doesNotMatch(once[1], /ShouldShowSiteSettings|MakeButton/);
    assert.match(once[2], /TMB hides the automatic PiP subpage arrow/);
    assert.doesNotMatch(once[2], /kAutoPictureInPicturePageInfoDetails/);
    assert.match(once[3], /url\.path\(\)\.compare\(0, 8, "\/content"\) == 0/);
  } finally {
    fs.rmSync(root, {recursive: true, force: true});
  }
});
