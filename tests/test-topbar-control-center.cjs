'use strict';

// Super+A opens the TMOS Control Center. Its clock tile is information only,
// and pressing Super+A a second time must close the popup instead of reopening
// it when the keybinding and the popup key handler both see the same press.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const ROOT = path.join(__dirname, '..');
const extension = fs.readFileSync(
    path.join(ROOT, 'Extension/topbar-appgrid@local/extension.js'), 'utf8');
const css = fs.readFileSync(
    path.join(ROOT, 'Extension/topbar-appgrid@local/stylesheet.css'), 'utf8');

test('the Control Center clock tile cannot be clicked or hovered', () => {
  const clock = extension.slice(
      extension.indexOf('if (!this._clockItem)'),
      extension.indexOf('_hookPowerMenu(menu) {'));
  assert.doesNotMatch(clock, /new St[.]Button/);
  assert.doesNotMatch(clock, /can_focus: true/);
  assert.match(clock, /reactive: false/);
  assert.match(clock, /can_focus: false/);
  assert.match(clock, /style_class: 'tmos-clock-toggle'/);
  assert.doesNotMatch(clock, /quick-toggle tmos-clock-toggle/);
  assert.match(css,
    /[.]tmos-control-center [.]tmos-clock-toggle:hover,[\s\S]*?background-color: #1a1a1e;/);
});

test('Super+A close does not reopen the popup', () => {
  const toggle = extension.slice(
      extension.indexOf('_toggleControlCenter() {'),
      extension.indexOf('_scheduleCenterControlCenter() {'));
  assert.match(toggle, /GLib[.]get_monotonic_time\(\) - this[.]_controlCenterClosedAt < 300000/);
  assert.match(toggle, /if \(menu[.]isOpen\) \{\n\s+menu[.]close\(\);/);
  assert.match(extension, /_controlCenterClosedAt = GLib[.]get_monotonic_time\(\)/);
  assert.match(extension, /const closeOnSuperA = \(_actor, event\) => \{/);
  assert.match(extension, /symbol !== Clutter[.]KEY_a && symbol !== Clutter[.]KEY_A/);
  assert.match(extension, /menu[.]box[?][.]connect\('key-press-event', closeOnSuperA\)/);
  assert.match(extension, /Main[.]wm[.]addKeybinding\(\n\s+'toggle-application-view'/);
});

test('the power menu opens as a fixed modal, not an inline submenu', () => {
  assert.match(extension, /_hookPowerMenu\(menu\)/);
  assert.match(extension, /actor[.]accessible_name === 'Power Off Menu'/);
  assert.match(extension, /actor[.]_systemActions && actor[.]menu/);
  assert.match(extension, /power[.]_menuManager[?][.]removeMenu[?][.]\(power[.]menu\)/);
  assert.match(extension, /power[.]menu[.]open = \(\) => this[.]_openPowerDialog\(\)/);
  assert.match(extension, /power[.]menu[.]toggle = \(\) => this[.]_openPowerDialog\(\)/);
  assert.match(extension, /new ModalDialog[.]ModalDialog\(\{/);
  assert.match(extension, /styleClass: 'tmos-power-dialog'/);
  assert.match(extension, /dialog[.]buttonLayout[.]hide\(\)/);
  assert.match(extension, /addAction\('Log Out', \(\) => SystemActions[.]getDefault\(\)[.]activateLogout\(\)\)/);
  assert.match(extension, /addAction\('Restart', \(\) => SystemActions[.]getDefault\(\)[.]activateRestart\(\)\)/);
  assert.match(extension, /addAction\('Power Off', \(\) => SystemActions[.]getDefault\(\)[.]activatePowerOff\(\)\)/);
  assert.match(extension, /styleClass = 'tmos-power-action'/);
  assert.match(extension, /style_class: styleClass/);
  assert.match(extension, /style_class: 'tmos-power-action-label'/);
  assert.match(extension, /addAction\('Cancel', \(\) => \{\}, 'tmos-power-action tmos-power-cancel'\)/);
  assert.match(css, /[.]tmos-power-cancel/);
  assert.match(css, /[.]tmos-power-dialog [.]tmos-power-action:hover/);
  assert.match(css, /[.]tmos-power-dialog \{\n\s+width: 380px;/);
  assert.match(css,
    /[.]tmos-power-dialog [.]modal-dialog-content-box \{\n\s+padding: 32px 24px 21px !important;/);
  const dialog = extension.slice(
      extension.indexOf('_openPowerDialog() {'),
      extension.indexOf('_updateClock() {'));
  assert.doesNotMatch(dialog, /tmos-power-title|tmos-power-body/);
  assert.doesNotMatch(dialog, /Log out, restart, or power off/);
});

test('the user-session panel is hidden before expensive extension setup', () => {
  const enable = extension.slice(
      extension.indexOf('enable() {'),
      extension.indexOf('_installPasswordStyling()'));
  assert.match(enable, /this[.]_panelBox = Main[.]layoutManager[.]panelBox/);
  assert.match(enable, /this[.]_panelBox[?][.]hide[(][)]/);
  assert.match(enable, /Main[.]panel[?][.]hide[?][.][(][)]/);
  assert.ok(enable.indexOf('this._panelBox?.hide()') <
      enable.indexOf('requireExtensionContracts('));
});

test('Control Center sliders suppress OSD and stay centered while dragging', () => {
  assert.match(extension, /_hookControlCenterSliders\(menu\)/);
  assert.match(extension, /actor[.]connect\('drag-begin'/);
  assert.match(extension, /actor[.]connect\('drag-end'/);
  assert.match(extension, /if \(ext[.]_controlCenterSliderDragging\)\s*return;/);
});
