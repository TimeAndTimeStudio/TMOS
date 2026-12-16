'use strict';
const {test} = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const {spawnSync} = require('node:child_process');

test('TMB removes the redirect-loop Google help link idempotently', () => {
  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'tmb-redirect-link-'));
  try {
    const rel = 'components/error_page/common/localized_error.cc';
    const file = path.join(root, rel);
    fs.mkdirSync(path.dirname(file), {recursive: true});
    fs.writeFileSync(file, `
static const char kRedirectLoopLearnMoreUrl[] =
    "https://support.google.com/chrome?p=rl_error";
enum NAV_SUGGESTIONS {
  SUGGEST_NONE = 0,
  SUGGEST_LEARNMORE = 1 << 6,
};
const LocalizedErrorMap net_error_options[] = {
  {net::ERR_TOO_MANY_REDIRECTS,
   IDS_ERRORPAGES_HEADING_PAGE_NOT_WORKING,
   IDS_ERRORPAGES_SUMMARY_TOO_MANY_REDIRECTS,
   SUGGEST_LEARNMORE,
   SHOW_BUTTON_RELOAD,
  },
};
void AddLinkedSuggestionToList(const int error_code,
                               const std::string& locale,
                               base::ListValue& suggestions_summary_list) {
  GURL learn_more_url(kRedirectLoopLearnMoreUrl);
  CHECK_EQ(error_code, net::ERR_TOO_MANY_REDIRECTS);
  suggestions_summary_list.Append(IDS_ERRORPAGES_SUGGESTION_DELETE_COOKIES_SUMMARY);
}

// Check if a suggestion is in the bitmap of suggestions.
bool IsSuggested(int suggestions, int suggestion) { return !!(suggestions & suggestion); }
void BuildSuggestions(int suggestions, bool is_kiosk_mode) {
  if (IsOnlySuggestion(suggestions, SUGGEST_LEARNMORE)) {
    AddLinkedSuggestionToList(1, "en", list);
    return;
  }
  if (IsSuggested(suggestions, SUGGEST_LEARNMORE)) {
    AddLinkedSuggestionToList(1, "en", list);
  }
  if (is_kiosk_mode) {
    options.suggestions &= ~SUGGEST_LEARNMORE;
  }
}
`);
    const stringsFile = path.join(root, 'components/error_page_strings.grdp');
    fs.writeFileSync(stringsFile, `<grit-part>
  <message name="IDS_ERRORPAGES_SUGGESTION_DELETE_COOKIES_SUMMARY" desc="redirect loop cookies">
    <ph name="BEGIN_LINK">&lt;a href="$1"&gt;</ph>Try deleting your cookies<ph name="END_LINK">&lt;/a&gt;</ph>
  </message>
</grit-part>
`);
    const translationFile = path.join(root, 'components/strings/components_strings_en-GB.xtb');
    fs.mkdirSync(path.dirname(translationFile), {recursive: true});
    fs.writeFileSync(translationFile, `<translation id="8009460986924589054"><ph name="BEGIN_LINK" />Try deleting your cookies<ph name="END_LINK" /></translation>
`);
    const patcher = path.resolve(__dirname, '../App/TMA/scripts/remove_redirect_loop_google_link_tmb.cjs');
    for (let i = 0; i < 2; i += 1) {
      const result = spawnSync(process.execPath, [patcher, root], {encoding: 'utf8'});
      assert.equal(result.status, 0, result.stderr);
    }
    const patched = fs.readFileSync(file, 'utf8');
    assert.match(patched, /TMB removes the Google redirect-loop help link/);
    for (const text of [
      'support.google.com/chrome?p=rl_error', 'Try deleting your cookies',
      'IDS_ERRORPAGES_SUGGESTION_DELETE_COOKIES_SUMMARY', 'SUGGEST_LEARNMORE',
      'AddLinkedSuggestionToList',
    ]) assert.equal(patched.includes(text), false, `${text} remains`);
    assert.match(patched, /SUGGEST_NONE,/);
    const resources = fs.readFileSync(stringsFile, 'utf8');
    assert.match(resources, /TMB removes the Google redirect-loop cookie suggestion/);
    assert.equal(resources.includes('Try deleting your cookies'), false);
    const translated = fs.readFileSync(translationFile, 'utf8');
    assert.match(translated, /TMB removes the unused redirect-loop cookie translation/);
    assert.equal(translated.includes('Try deleting your cookies'), false);
  } finally {
    fs.rmSync(root, {recursive: true, force: true});
  }
});
