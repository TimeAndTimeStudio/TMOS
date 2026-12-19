'use strict';
const {test} = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const {spawnSync} = require('node:child_process');
const patch = path.resolve(__dirname, '../App/TMB/scripts/reload_only_tmb.cjs');
const chromium = '/home/timeandtime/chromium/src';
test('TMB reload is locked while loading; only Ctrl+Shift+R remains and unused groups are removed', () => {
 const root = fs.mkdtempSync(path.join(os.tmpdir(), 'tmb-reload-'));
 try {
  const files = ['chrome/browser/ui/views/toolbar/reload_button.cc', 'chrome/browser/ui/accelerator_table.cc', 'chrome/browser/ui/browser_command_controller.cc'];
  for (const file of files) { fs.mkdirSync(path.dirname(path.join(root,file)), {recursive:true}); fs.copyFileSync(path.join(chromium,file),path.join(root,file)); }
  const run = () => spawnSync(process.execPath,[patch,root],{encoding:'utf8'});
  let r=run(); assert.equal(r.status,0,r.stderr);
  const once=files.map(file=>fs.readFileSync(path.join(root,file),'utf8'));
  r=run(); assert.equal(r.status,0,r.stderr);
  assert.deepEqual(files.map(file=>fs.readFileSync(path.join(root,file),'utf8')),once);
  assert.match(once[0], /intended_mode_ = mode;/);
  assert.match(once[0], /SetEnabled\(mode == Mode::kReload\)/);
  const button=once[0].split('void ReloadButton::ButtonPressed(')[1].split('void ReloadButton::ExecuteBrowserCommand(')[0];
  assert.doesNotMatch(button,/IDC_STOP|if \(!double_click_timer_/);
  assert.match(button,/ExecuteBrowserCommand\(command, flags\)/);
  assert.match(button,/if \(intended_mode_ == Mode::kStop\) return;/);
  assert.match(once[2],/contents && contents->IsLoading\(\)\) return;/);
  assert.equal((once[1].match(/IDC_RELOAD_BYPASSING_CACHE/g) || []).length, 1);
  assert.doesNotMatch(once[1],/\bIDC_RELOAD\b|IDC_SHOW_AVATAR_MENU|IDC_SHOW_READING_MODE_KEYBOARD|IDC_TAB_SEARCH/);
  assert.match(once[1],/EF_SHIFT_DOWN \| ui::EF_PLATFORM_ACCELERATOR,\n     IDC_RELOAD_BYPASSING_CACHE/);
  fs.writeFileSync(path.join(root,files[1]),'missing anchors');
  fs.writeFileSync(path.join(root,files[0]),fs.readFileSync(path.join(chromium,files[0])));
  const before=fs.readFileSync(path.join(root,files[0]),'utf8');
  assert.notEqual(run().status,0);
  assert.equal(fs.readFileSync(path.join(root,files[0]),'utf8'),before);
 } finally {fs.rmSync(root,{recursive:true,force:true});}
});

test('the previous repeat-reload patch migrates without retaining its force-reload behavior', () => {
 const root=fs.mkdtempSync(path.join(os.tmpdir(),'tmb-reload-migrate-'));
 try {
  const toolbar='chrome/browser/ui/views/toolbar/reload_button.cc';
  const keys='chrome/browser/ui/accelerator_table.cc';
  for (const file of [toolbar,keys,'chrome/browser/ui/browser_command_controller.cc']) {
   fs.mkdirSync(path.dirname(path.join(root,file)),{recursive:true});
   fs.copyFileSync(path.join(chromium,file),path.join(root,file));
  }
  let source=fs.readFileSync(path.join(root,toolbar),'utf8');
  source=source.replace('void ReloadButton::ChangeMode(Mode mode, bool force) {',
   'void ReloadButton::ChangeMode(Mode mode, bool force) {\n  // TMB: keep the toolbar reload-only, including while loading.\n  mode = Mode::kReload;\n  force = true;');
  fs.writeFileSync(path.join(root,toolbar),source);
  fs.appendFileSync(path.join(root,keys),'\n    {ui::VKEY_R, ui::EF_CONTROL_DOWN | ui::EF_ALT_DOWN,\n     IDC_RELOAD_BYPASSING_CACHE},\n');
  const result=spawnSync(process.execPath,[patch,root],{encoding:'utf8'});
  assert.equal(result.status,0,result.stderr);
  source=fs.readFileSync(path.join(root,toolbar),'utf8');
  assert.doesNotMatch(source,/mode = Mode::kReload;\n  force = true;/);
  assert.match(source,/SetEnabled\(mode == Mode::kReload\)/);
  assert.doesNotMatch(fs.readFileSync(path.join(root,keys),'utf8'),/EF_CONTROL_DOWN \| ui::EF_ALT_DOWN,\n     IDC_RELOAD_BYPASSING_CACHE/);
 } finally {fs.rmSync(root,{recursive:true,force:true});}
});
