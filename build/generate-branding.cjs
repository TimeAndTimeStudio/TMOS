#!/usr/bin/env node
'use strict';

const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const zlib = require('node:zlib');
const { spawnSync, spawn } = require('node:child_process');

const ROOT = path.resolve(__dirname, '..');
const WORK = process.env.TMOS_WORK_ROOT || path.join(path.dirname(ROOT), 'TMOS-data/work');
const OUTPUT = path.join(WORK, 'TMOS/branding-root');
const LIVE = path.join(process.env.TMOS_TMOS_OUTPUT_ROOT || path.join(path.dirname(ROOT), 'TMOS-data/output/TMOS'), 'iso/live-root');
const ASSETS = path.join(OUTPUT, 'usr/share/tmos/branding');
const MASTERS = path.join(ROOT, 'runtime/config/branding-assets');
const REF = path.join(WORK, 'TMOS/branding-original');
const LOGO = fs.readFileSync(path.join(ROOT, 'runtime/config/plymouth/tmos-installer/tmos-logo.svg'), 'utf8');
const OUTLINE = [[0,0],[534,0],[534,81],[307,81],[307,210],[534,210],[534,534],[0,534],[0,210],[227,210],[227,81],[0,81]];
const HOLES = [[81,291,146,163],[307,291,146,163]];
const pngCache = new Map();

function run(program, args, options = {}) {
  const result = spawnSync(program, args, { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'], ...options });
  if (result.error) throw result.error;
  if (result.status !== 0) throw new Error(`${program} failed: ${(result.stderr || result.stdout || '').trim()}`);
  return result.stdout || '';
}
function pipelineRpm(rpm) {
  return new Promise((resolve, reject) => {
    const unpack = spawn('rpm2cpio', [rpm], { stdio: ['ignore', 'pipe', 'pipe'] });
    const extract = spawn('cpio', ['-idm', '--quiet', '--no-absolute-filenames'], { cwd: REF, stdio: ['pipe', 'ignore', 'pipe'] });
    let error = '';
    unpack.stderr.on('data', (chunk) => { error += chunk; });
    extract.stderr.on('data', (chunk) => { error += chunk; });
    unpack.stdout.pipe(extract.stdin);
    extract.on('error', reject);
    unpack.on('error', reject);
    extract.on('close', (code) => {
      if (code !== 0) reject(new Error(`Could not extract Fedora logo RPM: ${error.trim()}`));
      else resolve();
    });
    unpack.on('close', (code) => { if (code !== 0) reject(new Error(`rpm2cpio failed (${code}): ${error.trim()}`)); });
  });
}
function xmlEscape(value) { return String(value).replaceAll('&','&amp;').replaceAll('<','&lt;').replaceAll('>','&gt;').replaceAll('"','&quot;'); }
function makeLogoPath() {
  let d = `M${OUTLINE.map((point) => point.join(' ')).join(' L')} Z`;
  for (const [x,y,w,h] of HOLES) d += ` M${x} ${y} h${w} v${h} h${-w} Z`;
  return d;
}
function wordmarkSvg(width, height, light = false) {
  return `<svg xmlns="http://www.w3.org/2000/svg" width="${width}" height="${height}" viewBox="0 0 386 112"><path fill="#ff6e14" fill-rule="evenodd" d="${makeLogoPath()}" transform="scale(${112/534})"/><text x="128" y="85" font-family="DejaVu Sans,sans-serif" font-size="88" fill="${light ? '#ffffff' : '#ff6e14'}">TMOS</text></svg>\n`;
}
function sizedSvg(source, width, height) {
  return source.replace(/<svg\b([^>]*)>/, (_all, attrs) => {
    let updated = attrs.replace(/\s(?:width|height|viewBox)="[^"]*"/g, '');
    return `<svg${updated} width="${width}" height="${height}" viewBox="0 0 386 112">`;
  });
}
function renderPng(width, height, wordmark = false, light = false) {
  const key = `${width}x${height}:${wordmark}:${light}`;
  if (!pngCache.has(key)) {
    const content = wordmark ? wordmarkSvg(width, height, light) : LOGO.replace(/<svg\b[^>]*>/, `<svg xmlns="http://www.w3.org/2000/svg" width="${width}" height="${height}" viewBox="0 0 534 534">`);
    const result = spawnSync('rsvg-convert', ['--format', 'png', '--width', String(width), '--height', String(height), '-'], {
      input: content, encoding: null, maxBuffer: 16 * 1024 * 1024, stdio: ['pipe', 'pipe', 'pipe'],
    });
    if (result.error) throw result.error;
    if (result.status !== 0) throw new Error(`rsvg-convert failed: ${result.stderr.toString('utf8').trim()}`);
    pngCache.set(key, result.stdout);
  }
  return pngCache.get(key);
}
function renderGrubBackground(width, height, logoSize) {
  const body = LOGO.replace(/^[\s\S]*?<svg\b[^>]*>/, '').replace(/<\/svg\s*>\s*$/, '');
  const x = (width - logoSize) / 2;
  const y = (height - logoSize) / 2;
  const scale = logoSize / 534;
  const svg = `<svg xmlns="http://www.w3.org/2000/svg" width="${width}" height="${height}" viewBox="0 0 ${width} ${height}">`
    + `<rect width="${width}" height="${height}" fill="#000000"/>`
    + `<g transform="translate(${x} ${y}) scale(${scale})">${body}</g></svg>`;
  const result = spawnSync('rsvg-convert', ['--format', 'png', '--width', String(width), '--height', String(height), '-'], {
    input: svg, encoding: null, maxBuffer: 16 * 1024 * 1024, stdio: ['pipe', 'pipe', 'pipe'],
  });
  if (result.error) throw result.error;
  if (result.status !== 0) throw new Error(`rsvg-convert failed: ${result.stderr.toString('utf8').trim()}`);
  return result.stdout;
}
function xpm() {
  const size = 32;
  const rows = [];
  for (let y = 0; y < size; y++) {
    let row = '';
    for (let x = 0; x < size; x++) {
      const xx = (x + 0.5) * 534 / size, yy = (y + 0.5) * 534 / size;
      let filled = yy < 81 || (xx >= 227 && xx < 307 && yy < 210) || yy >= 210;
      for (const [hx,hy,hw,hh] of HOLES) if (hx <= xx && xx < hx + hw && hy <= yy && yy < hy + hh) filled = false;
      row += filled ? 'T' : '.';
    }
    rows.push(`"${row}"`);
  }
  return Buffer.from(`/* XPM */\nstatic char *tmos_logo[] = {\n"32 32 2 1",\n". c None",\n"T c #ff6e14",\n${rows.join(',\n')}\n};\n`);
}
function ico() {
  const sizes = [16,32,48,256];
  const images = sizes.map((size) => renderPng(size, size));
  const header = Buffer.alloc(6 + sizes.length * 16);
  header.writeUInt16LE(0,0); header.writeUInt16LE(1,2); header.writeUInt16LE(sizes.length,4);
  let offset = header.length;
  sizes.forEach((size,index) => {
    const at = 6 + index * 16;
    header.writeUInt8(size % 256, at); header.writeUInt8(size % 256, at + 1);
    header.writeUInt16LE(1, at + 4); header.writeUInt16LE(32, at + 6);
    header.writeUInt32LE(images[index].length, at + 8); header.writeUInt32LE(offset, at + 12);
    offset += images[index].length;
  });
  return Buffer.concat([header, ...images]);
}
function icns() {
  const chunks = [[Buffer.from('ic07'),128],[Buffer.from('ic08'),256],[Buffer.from('ic09'),512]].map(([tag,size]) => {
    const image = renderPng(size,size);
    const header = Buffer.alloc(8); tag.copy(header,0); header.writeUInt32BE(image.length + 8,4);
    return Buffer.concat([header,image]);
  });
  const body = Buffer.concat(chunks), header = Buffer.alloc(8);
  header.write('icns',0); header.writeUInt32BE(body.length + 8,4);
  return Buffer.concat([header,body]);
}
function tarOne(name, data) {
  const header = Buffer.alloc(512);
  header.write(name, 0, 100, 'utf8');
  header.write('0000644\0', 100, 8, 'ascii'); header.write('0000000\0',108,8,'ascii');
  header.write('0000000\0',116,8,'ascii'); header.write(`${data.length.toString(8).padStart(11,'0')}\0`,124,12,'ascii');
  header.write('00000000000\0',136,12,'ascii'); header.fill(0x20,148,156);
  header.write('0',156,1,'ascii'); header.write('ustar\0',257,6,'ascii'); header.write('00',263,2,'ascii');
  const checksum = header.reduce((sum, byte) => sum + byte, 0);
  header.write(`${checksum.toString(8).padStart(6,'0')}\0 `,148,8,'ascii');
  const padding = Buffer.alloc((512 - data.length % 512) % 512);
  return Buffer.concat([header,data,padding]);
}
function xpmTarGz() {
  const data = xpm();
  const tar = Buffer.concat(['linux.xpm','linux_fedora.xpm','linux_fedora_logo.xpm'].map((name) => tarOne(name,data)).concat([Buffer.alloc(1024)]));
  return zlib.gzipSync(tar, { level: 9, mtime: 0 });
}
function dimensions(source) {
  const opening = source.match(/<svg\b[^>]*>/i)?.[0] || '';
  const viewBox = opening.match(/\bviewBox="([^"]+)"/i)?.[1]?.trim().split(/[ ,]+/);
  if (viewBox?.length === 4 && Number(viewBox[2]) > 0 && Number(viewBox[3]) > 0) return [Number(viewBox[2]),Number(viewBox[3])];
  const length = (key) => Number(opening.match(new RegExp(`\\b${key}="([0-9.]+)(?:px)?"`, 'i'))?.[1]);
  const width = length('width'), height = length('height');
  return width > 0 && height > 0 ? [width,height] : [1,1];
}
function write(name, data) {
  const destination = path.join(ASSETS, name.replace(/^\//, ''));
  fs.mkdirSync(path.dirname(destination), { recursive: true });
  fs.writeFileSync(destination,data);
}

async function main() {
  const rpmDirectory = path.join(WORK, 'TMOS', `fedora-${process.env.TMOS_FEDORA_RELEASE || '44'}`, 'payload/rpms');
  const rpmName = fs.readdirSync(rpmDirectory).find((name) => /^fedora-logos-.*\.rpm$/.test(name));
  if (!rpmName) throw new Error(`No fedora-logos RPM found under ${rpmDirectory}.`);
  const rpm = path.join(rpmDirectory, rpmName);
  if (!fs.statSync(rpm,{throwIfNoEntry:false})?.isFile()) throw new Error('No fedora-logos RPM found under out/payload/rpms.');
  const logos = run('rpm', ['-qpl', rpm]).trim().split('\n');
  fs.rmSync(OUTPUT,{recursive:true,force:true}); fs.mkdirSync(ASSETS,{recursive:true});
  fs.rmSync(REF,{recursive:true,force:true}); fs.mkdirSync(REF,{recursive:true});
  await pipelineRpm(rpm);
  fs.mkdirSync(MASTERS,{recursive:true});
  const normal = wordmarkSvg(386,112,false), light = wordmarkSvg(386,112,true);
  fs.writeFileSync(path.join(MASTERS,'tmos-wordmark.svg'),normal);
  fs.writeFileSync(path.join(MASTERS,'tmos-wordmark-light.svg'),light);
  fs.writeFileSync(path.join(MASTERS,'tmos-gdm-logo.svg'),sizedSvg(light,149,43));
  const names = [...new Set([...logos,'/etc/favicon.png'])];
  let count = 0; const removed = [];
  for (const name of names) {
    let source = path.join(REF,name.replace(/^\//,''));
    if (!fs.statSync(source,{throwIfNoEntry:false})?.isFile()) source = path.join(LIVE,name.replace(/^\//,''));
    if (!fs.statSync(source,{throwIfNoEntry:false})?.isFile() || name.includes('/licenses/')) continue;
    let data = null;
    if (name.endsWith('.png')) {
      const header = Buffer.alloc(24); const fd = fs.openSync(source,'r'); fs.readSync(fd,header,0,24,0); fs.closeSync(fd);
      if (header.toString('ascii',1,4) !== 'PNG') continue;
      const width = header.readUInt32BE(16), height = header.readUInt32BE(20);
      const wordmark = width / height > 1.7 && (path.basename(source).includes('logo') || path.basename(source) === 'watermark.png' || path.basename(source).includes('header'));
      const isLight = ['gdm','white','darkbackground','watermark','sidebar-logo','header'].some((token) => name.includes(token));
      data = renderPng(width,height,wordmark,isLight);
    } else if (name.endsWith('.svg')) {
      const sourceText = fs.readFileSync(source,'utf8'); const [width,height] = dimensions(sourceText);
      if (width / height > 1.7 && (name.includes('/fedora-logos/') || name.includes('whitelogo'))) {
        const isLight = name.includes('white') || name.includes('darkbackground');
        data = sizedSvg(isLight ? light : normal,width,height);
      } else data = LOGO;
    } else if (name.endsWith('.xpm')) data = xpm();
    else if (name.endsWith('.ico')) data = ico();
    else if (name.endsWith('.icns')) data = icns();
    else if (name.endsWith('.tar.gz')) data = xpmTarGz();
    else if (name.endsWith('.vol') || name.endsWith('.lss')) { removed.push(name); }
    if (data !== null) { write(name,data); count++; }
  }
  for (const size of [16,22,24,32,36,48,96,128,256,512]) write(`/usr/share/icons/hicolor/${size}x${size}/apps/tmos-logo-icon.png`,renderPng(size,size));
  for (const name of ['/usr/share/icons/hicolor/scalable/apps/tmos-logo-icon.svg','/usr/share/pixmaps/tmos-logo.svg']) write(name,LOGO);
  for (const name of ['tmos-wordmark.svg','tmos-wordmark-light.svg','tmos-gdm-logo.svg']) write(`/usr/share/pixmaps/${name}`,fs.readFileSync(path.join(MASTERS,name)));
  // GRUB shows this while it loads the kernel/initramfs, so the black screen
  // between firmware and Plymouth becomes a continuous TMOS logo.
  write('/boot/grub2/tmos-grub.png', renderGrubBackground(1920, 1080, 256));
  write('/usr/share/pixmaps/tmos-gdm-logo.png',renderPng(149,43,true,true));
  fs.writeFileSync(path.join(OUTPUT,'usr/share/tmos/remove-fedora-art.txt'),`${removed.join('\n')}\n`);
  process.stdout.write(`Generated TMOS replacements for ${count} Fedora artwork files in ${OUTPUT}.\n`);
}

main().catch((error) => { console.error(`generate-branding: ${error.message}`); process.exitCode = 1; });
