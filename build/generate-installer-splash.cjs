#!/usr/bin/env node
'use strict';

const fs = require('node:fs');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

const ROOT = path.resolve(__dirname, '..');
const WORK = process.env.TMOS_WORK_ROOT || path.join(path.dirname(ROOT), 'TMOS-data/work');
const ARTWORK = path.join(WORK, 'TMOS/installer-artwork');
const SOURCE_THEME = path.join(ROOT, 'runtime/config/plymouth/tmos-installer');
const THEME = path.join(ARTWORK, 'tmos-installer');
const INSTALLED_THEME = path.join(ARTWORK, 'tmos');
const SERVER_THEME = path.join(ARTWORK, 'tmos-server');
const BGRT_THEME = path.join(ARTWORK, 'tmos-bgrt');
const BGRT_SERVER_THEME = path.join(ARTWORK, 'tmos-server-bgrt');
const BGRT_INSTALLER_THEME = path.join(ARTWORK, 'tmos-installer-bgrt');
const ORANGE = '#ff6e14';
const OUTLINE = [[0,0],[534,0],[534,81],[307,81],[307,210],[534,210],[534,534],[0,534],[0,210],[227,210],[227,81],[0,81]];
const HOLES = [[81,291,146,163],[307,291,146,163]];

function run(program, args) {
  const result = spawnSync(program, args, { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] });
  if (result.error) throw result.error;
  if (result.status !== 0) throw new Error(`${program} failed: ${(result.stderr || result.stdout || '').trim()}`);
}
function xml(value) { return String(value).replaceAll('&', '&amp;').replaceAll('<', '&lt;').replaceAll('>', '&gt;').replaceAll('"', '&quot;'); }
function logoPath() {
  let value = `M${OUTLINE.map((point) => point.join(' ')).join(' L')} Z`;
  for (const [x,y,w,h] of HOLES) value += ` M${x} ${y} h${w} v${h} h${-w} Z`;
  return value;
}
function svg(width, height, body, viewBox = `0 0 ${width} ${height}`) {
  return `<svg xmlns="http://www.w3.org/2000/svg" width="${width}" height="${height}" viewBox="${viewBox}">${body}</svg>\n`;
}
function markSvg(width, height) {
  return svg(width, height, `<path fill="${ORANGE}" fill-rule="evenodd" d="${logoPath()}"/>`, '0 0 534 534');
}
function render(name, width, height, content, viewBox) {
  const output = path.join(THEME, name);
  const temp = `${output}.svg`;
  fs.writeFileSync(temp, svg(width, height, content, viewBox));
  try { run('rsvg-convert', ['--width', String(width), '--height', String(height), '--output', output, temp]); }
  finally { fs.rmSync(temp, { force: true }); }
}
fs.mkdirSync(THEME, { recursive: true });
fs.mkdirSync(INSTALLED_THEME, { recursive: true });
fs.mkdirSync(SERVER_THEME, { recursive: true });
fs.mkdirSync(BGRT_THEME, { recursive: true });
fs.mkdirSync(BGRT_SERVER_THEME, { recursive: true });
fs.mkdirSync(BGRT_INSTALLER_THEME, { recursive: true });
for (const directory of [THEME, INSTALLED_THEME, SERVER_THEME]) {
  for (const name of fs.readdirSync(directory)) {
    if (/^(creator|wordmark|loader-[0-9]+|haze)\.png$/.test(name)) fs.rmSync(path.join(directory, name), { force: true });
  }
}

const pathData = logoPath();
for (const name of ['tmos-installer.plymouth','tmos-installer.script']) {
  fs.copyFileSync(path.join(SOURCE_THEME, name), path.join(THEME, name));
}
if (!fs.existsSync(path.join(SOURCE_THEME, 'tmos-logo.svg'))) {
  throw new Error(`Canonical logo source is missing: ${path.join(SOURCE_THEME, 'tmos-logo.svg')}`);
}
fs.copyFileSync(path.join(SOURCE_THEME, 'tmos-logo.svg'), path.join(THEME, 'tmos-logo.svg'));
render('logo.png', 112, 112, `<g transform="scale(${112 / 534})"><path fill="${ORANGE}" fill-rule="evenodd" d="${pathData}"/></g>`);
fs.rmSync(path.join(THEME, 'caption.png'), { force: true });
function stageTheme(directory, name, isServer) {
  for (const asset of ['logo.png', 'haze.png', 'caption.png']) fs.rmSync(path.join(directory, asset), { force: true });
  for (const name of fs.readdirSync(directory)) {
    if (/^(loader-[0-9]+|creator|wordmark)\.png$/.test(name)) {
      fs.rmSync(path.join(directory, name), { force: true });
    }
  }
  fs.copyFileSync(path.join(THEME, 'logo.png'), path.join(directory, 'watermark.png'));
  const config = `[Plymouth Theme]\nName=TMOS${isServer ? ' Server' : ''}\nDescription=Static TMOS ${isServer ? 'server' : 'workstation'} splash\nModuleName=script\n\n[script]\nImageDir=/usr/share/plymouth/themes/${name}\nScriptFile=/usr/share/plymouth/themes/${name}/${name}.script\n`;
  fs.writeFileSync(path.join(directory, `${name}.plymouth`), config);
  const scriptTemplate = isServer
    ? path.join(ROOT, 'runtime/config/plymouth/tmos-server/tmos-server.script')
    : path.join(ROOT, 'runtime/config/plymouth/tmos/tmos.script');
  fs.copyFileSync(scriptTemplate, path.join(directory, `${name}.script`));
}
stageTheme(INSTALLED_THEME, 'tmos', false);
stageTheme(SERVER_THEME, 'tmos-server', true);

// Firmware-background (BGRT) themes. two-step keeps the OEM logo from the
// UEFI Boot Graphics Resource Table while TMOS adds its watermark.
function bgrtConfig(name, title) {
  return `[Plymouth Theme]\nName=${title}\nDescription=TMOS splash\nModuleName=two-step\n\n[two-step]\nFont=Cantarell 12\nTitleFont=Cantarell Light 30\nImageDir=/usr/share/plymouth/themes/${name}\nDialogHorizontalAlignment=.5\nDialogVerticalAlignment=.382\nTitleHorizontalAlignment=.5\nTitleVerticalAlignment=.382\nHorizontalAlignment=.5\nVerticalAlignment=.7\nWatermarkHorizontalAlignment=.5\nWatermarkVerticalAlignment=.50\nTransition=none\nTransitionDuration=0.0\nBackgroundStartColor=0x000000\nBackgroundEndColor=0x000000\nProgressBarBackgroundColor=0x606060\nProgressBarForegroundColor=0xffffff\nDialogClearsFirmwareBackground=false\nMessageBelowAnimation=true\n\n[boot-up]\nUseAnimation=false\nUseFirmwareBackground=false\n\n[shutdown]\nUseAnimation=false\nUseFirmwareBackground=false\n\n[reboot]\nUseAnimation=false\nUseFirmwareBackground=false\n`;
}
function stageBgrt(directory, name, title, watermark) {
  for (const entry of fs.readdirSync(directory)) {
    if (/^(animation-[0-9]+[.]png|throbber-[0-9]+[.]png|watermark[.]png|.*[.]plymouth)$/.test(entry))
      fs.rmSync(path.join(directory, entry), { force: true });
  }
  // two-step loads animation-####.png and throbber-####.png from ImageDir.
  // Fedora's bgrt theme reuses the spinner package for those; ship transparent
  // frames instead so the installed theme does not depend on the build host
  // having plymouth-theme-spinner and the splash stays static (no spinner).
  const frame = Buffer.from(
    'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR4AWNgYGBgAAAABQABV4bGsgAAAABJRU5ErkJggg==',
    'base64');
  for (let index = 1; index <= 36; index++) {
    const suffix = String(index).padStart(4, '0');
    fs.writeFileSync(path.join(directory, `animation-${suffix}.png`), frame);
    fs.writeFileSync(path.join(directory, `throbber-${suffix}.png`), frame);
  }
  // two-step unconditionally loads lock.png (and dialog assets) during
  // show_splash_screen() and aborts with ENOENT if missing, falling back to
  // the 3-dot text splash. Ship transparent placeholders so BGRT always shows.
  for (const asset of [
    'lock.png', 'box.png', 'bullet.png', 'entry.png',
    'capslock.png', 'keyboard.png', 'keymap-render.png',
  ]) {
    fs.writeFileSync(path.join(directory, asset), frame);
  }
  fs.copyFileSync(watermark, path.join(directory, 'watermark.png'));
  fs.writeFileSync(path.join(directory, `${name}.plymouth`), bgrtConfig(name, title));
}
stageBgrt(BGRT_THEME, 'tmos-bgrt', 'TMOS', path.join(THEME, 'logo.png'));
// Server watermark: the TMOS mark with SERVER underneath, transparent.
const serverSvg = svg(160, 190,
  `<g transform="translate(24 0) scale(${112 / 534})"><path fill="${ORANGE}" fill-rule="evenodd" d="${pathData}"/></g>` +
  `<text x="80" y="154" text-anchor="middle" fill="#ffffff" font-family="Sans" font-size="26" font-weight="bold">SERVER</text>`,
  '0 0 160 190');
const serverPng = path.join(BGRT_SERVER_THEME, 'server-watermark.png');
fs.writeFileSync(serverPng + '.svg', serverSvg);
try { run('rsvg-convert', ['--width', '160', '--height', '190', '--output', serverPng, serverPng + '.svg']); }
finally { fs.rmSync(serverPng + '.svg', { force: true }); }
stageBgrt(BGRT_SERVER_THEME, 'tmos-server-bgrt', 'TMOS Server', serverPng);
fs.rmSync(serverPng, { force: true });
// Installer watermark: the TMOS mark with INSTALLER underneath, transparent.
// The live USB keeps the OEM/firmware logo from BGRT and draws this over it,
// so the firmware logo grows into the TMOS installer splash with no black
// frame in between.
const installerSvg = svg(200, 196,
  `<g transform="translate(44 0) scale(${112 / 534})"><path fill="${ORANGE}" fill-rule="evenodd" d="${pathData}"/></g>` +
  `<text x="100" y="150" text-anchor="middle" fill="#ffffff" font-family="Sans" font-size="24" font-weight="bold">INSTALLER</text>`,
  '0 0 200 196');
const installerPng = path.join(BGRT_INSTALLER_THEME, 'installer-watermark.png');
fs.writeFileSync(installerPng + '.svg', installerSvg);
try { run('rsvg-convert', ['--width', '200', '--height', '196', '--output', installerPng, installerPng + '.svg']); }
finally { fs.rmSync(installerPng + '.svg', { force: true }); }
stageBgrt(BGRT_INSTALLER_THEME, 'tmos-installer-bgrt', 'TMOS Installer', installerPng);
fs.rmSync(installerPng, { force: true });

process.stdout.write(`Rendered the TMOS installer, installer-BGRT, workstation, server, and BGRT splash assets in ${ARTWORK}\n`);
