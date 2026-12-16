#!/usr/bin/env node
// Keep only the artwork used by the TMOS GNOME and Minimal profiles.
const fs = require('node:fs');
const path = require('node:path');
const root = path.resolve(__dirname, '..');
const workRoot = process.env.TMOS_WORK_ROOT || path.join(path.dirname(root), 'TMOS-data/work');
const branding = path.join(workRoot, 'TMOS/branding-root');
const artwork = path.join(branding, 'usr/share/tmos/branding');
const manifest = path.join(branding, 'usr/share/tmos/remove-fedora-art.txt');
if (!fs.existsSync(artwork)) throw new Error('Generate the TMOS artwork first.');
const removed = new Set(fs.existsSync(manifest) ? fs.readFileSync(manifest, 'utf8').split('\n').filter(Boolean) : []);
function keep(name) {
  return name === '/etc/favicon.png' ||
    name === '/boot/grub2/tmos-grub.png' ||
    /^\/usr\/share\/pixmaps\/tmos-[^/]+\.(svg|png)$/.test(name) ||
    name === '/usr/share/pixmaps/system-logo-white.png' ||
    /^\/usr\/share\/icons\/hicolor\/[^/]+\/apps\/tmos-logo-icon(?:-symbolic)?\.(svg|png)$/.test(name) ||
    /^\/usr\/share\/icons\/hicolor\/[^/]+\/(apps|places)\/start-here\.(svg|png)$/.test(name);
}
function prune(directory) {
  for (const entry of fs.readdirSync(directory, {withFileTypes: true})) {
    const file = path.join(directory, entry.name);
    if (entry.isDirectory()) {
      prune(file);
      if (!fs.readdirSync(file).length) fs.rmdirSync(file);
    } else {
      const name = '/' + path.relative(artwork, file).split(path.sep).join('/');
      if (!keep(name)) { removed.add(name); fs.unlinkSync(file); }
    }
  }
}
prune(artwork);
const symbolic = path.join(artwork, 'usr/share/icons/hicolor/symbolic/apps/tmos-logo-icon-symbolic.svg');
fs.mkdirSync(path.dirname(symbolic), {recursive: true});
const svg = fs.readFileSync(path.join(artwork, 'usr/share/icons/hicolor/scalable/apps/tmos-logo-icon.svg'), 'utf8');
fs.writeFileSync(symbolic, svg.replace(/fill="#[0-9a-f]{3,8}"/gi, 'fill="#ffffff"'));
fs.writeFileSync(manifest, [...removed].sort().join('\n') + '\n');
console.log(`TMOS branding: removed ${removed.size} unused artwork paths; kept canonical TMOS icons.`);
