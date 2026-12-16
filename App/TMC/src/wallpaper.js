import crypto from 'node:crypto';
import os from 'node:os';
import path from 'node:path';
import { promises as fs } from 'node:fs';
import { createReadStream, createWriteStream } from 'node:fs';
import { spawn } from 'node:child_process';

const home = os.homedir();
const dataHome = process.env.XDG_DATA_HOME || path.join(home, '.local/share');
const configHome = process.env.XDG_CONFIG_HOME || path.join(home, '.config');
const library = path.join(dataHome, 'tmc/wallpapers');
const configFile = path.join(configHome, 'tmc/wallpaper.json');
const lockFile = path.join(configHome, 'tmc/wallpaper-lock.json');
const displaysFile = path.join(configHome, 'tmc/wallpaper-displays.json');
const appliedFile = path.join(configHome, 'tmc/wallpaper-applied.json');
const systemManifest = process.env.TMC_WALLPAPER_MANIFEST || '/usr/share/tmos/wallpapers.json';
const gdmHelper = '/usr/libexec/tmos-apply-gdm-wallpaper';
const maxUpload = 1024 * 1024 * 1024;
const maxSvg = 16 * 1024 * 1024;
const maxSourcePixels = 40_000_000;
const imageExts = new Set(['.png', '.jpg', '.jpeg', '.webp', '.avif', '.bmp', '.gif', '.tif', '.tiff', '.jxl', '.heic', '.heif', '.svg']);
const videoExts = new Set(['.mp4', '.m4v', '.webm', '.mkv', '.mov', '.avi', '.ogv', '.gif']);

function json(res, status, data) {
  const body = Buffer.from(JSON.stringify(data));
  res.writeHead(status, { 'Content-Type':'application/json; charset=utf-8', 'Content-Length':body.length, 'Cache-Control':'no-store', 'X-Content-Type-Options':'nosniff' });
  res.end(body);
}

function validOrigin(req) {
  const origin = req.headers.origin;
  return !origin || origin === `http://127.0.0.1:${Number(process.env.TMC_PORT || 8650)}`;
}

async function readJson(file, fallback) {
  try { return JSON.parse(await fs.readFile(file, 'utf8')); } catch { return fallback; }
}

function safeName(value) {
  const name = path.basename(String(value || 'wallpaper')).normalize('NFKC').replace(/[^\p{L}\p{N}._ -]/gu, '_').replace(/^\.+/, '').slice(0, 128);
  return name || 'wallpaper';
}

async function probe(file) {
  return await new Promise((resolve, reject) => {
    const child = spawn('/usr/bin/ffprobe', ['-v','error','-show_entries','format=duration:stream=codec_type,width,height','-of','json',file], { stdio:['ignore','pipe','ignore'] });
    let output = '';
    const timeout = setTimeout(() => { child.kill('SIGKILL'); reject(new Error('Media probe timed out')); }, 15000);
    child.stdout.setEncoding('utf8');
    child.stdout.on('data', (chunk) => { output += chunk; if (output.length > 128 * 1024) child.kill('SIGKILL'); });
    child.once('error', (error) => { clearTimeout(timeout); reject(error); });
    child.once('close', (code) => {
      clearTimeout(timeout);
      if (code !== 0) return reject(new Error('Unsupported or invalid wallpaper file'));
      try {
        const metadata = JSON.parse(output);
        const stream = metadata.streams?.find((item) => item.codec_type === 'video');
        if (!stream) return reject(new Error('File has no video or image stream'));
        if ((stream.width || 0) * (stream.height || 0) > maxSourcePixels) return reject(new Error('Wallpaper dimensions exceed 40 megapixels'));
        resolve({ kind: path.extname(file).toLowerCase() === '.gif' ? 'animated' : 'video', width:stream.width || 0, height:stream.height || 0, duration:Number(metadata.format?.duration) || null });
      } catch { reject(new Error('Could not read media metadata')); }
    });
  });
}

async function readCatalog() {
  let system = await readJson(systemManifest, []);
  if (!Array.isArray(system)) system = [];
  const own = await readJson(path.join(library, 'catalog.json'), []);
  return [...system.filter((item) => item && typeof item.id === 'string'), ...(Array.isArray(own) ? own : [])];
}

async function findItem(id) {
  if (typeof id !== 'string' || !/^[a-f0-9]{64}$/.test(id)) return null;
  const items = await readCatalog();
  return items.find((item) => item.id === id) || null;
}

async function isAllowedAsset(item) {
  if (typeof item?.file !== 'string' || !path.isAbsolute(item.file)) return false;
  try {
    const real = await fs.realpath(item.file);
    const stat = await fs.stat(real);
    const roots = [path.resolve(library), '/usr/share/backgrounds/tmos'];
    return stat.isFile() && roots.some((root) => real === root || real.startsWith(`${root}${path.sep}`));
  } catch { return false; }
}

function normalizeConfig(input, catalog) {
  if (!input || typeof input !== 'object' || !Array.isArray(input.assignments)) throw new Error('Invalid wallpaper configuration');
  const known = new Map(catalog.map((item) => [item.id, item]));
  const seen = new Set();
  const assignments = input.assignments.map((entry) => {
    if (!entry || typeof entry.displayId !== 'string' || !/^[a-zA-Z0-9:._-]{1,220}$/.test(entry.displayId) || seen.has(entry.displayId)) throw new Error('Invalid or duplicate display assignment');
    seen.add(entry.displayId);
    const item = known.get(entry.id);
    if (!item) throw new Error('Wallpaper not found in the local library');
    const fit = ['cover','contain','stretch'].includes(entry.fit) ? entry.fit : 'cover';
    return { displayId:entry.displayId, id:item.id, file:item.file, name:item.name, kind:item.kind, fit };
  });
  return { version:1, assignments };
}

async function saveUserConfig(input, catalog, targetFile = configFile) {
  const config = normalizeConfig(input, catalog);
  await fs.mkdir(path.dirname(targetFile), { recursive:true, mode:0o700 });
  const previous = await readJson(targetFile, {});
  config.revision = Number.isSafeInteger(previous.revision) ? previous.revision + 1 : Date.now();
  const temp = `${targetFile}.${process.pid}.tmp`;
  await fs.writeFile(temp, `${JSON.stringify(config, null, 2)}\n`, { mode:0o600 });
  await fs.rename(temp, targetFile);
  return config;
}

async function importFile(req, url) {
  await fs.mkdir(library, { recursive:true, mode:0o700 });
  const original = safeName(url.searchParams.get('name'));
  const ext = path.extname(original).toLowerCase();
  if (!imageExts.has(ext) && !videoExts.has(ext)) throw new Error('Supported formats: image, GIF, and common video files');
  const temp = path.join(library, `.upload-${process.pid}-${crypto.randomBytes(8).toString('hex')}`);
  let size = 0;
  try {
    const stream = createWriteStream(temp, { flags:'wx', mode:0o600 });
    for await (const chunk of req) {
      size += chunk.length;
      if (size > maxUpload) throw new Error('File is larger than the 1 GiB upload limit');
      if (!stream.write(chunk)) await new Promise((resolve) => stream.once('drain', resolve));
    }
    await new Promise((resolve, reject) => { stream.once('error', reject); stream.end(resolve); });
    if (!size) throw new Error('The selected file is empty');
    let media;
    if (videoExts.has(ext) || ext === '.gif') {
      media = await probe(temp);
      if (ext === '.gif') media.kind = 'animated';
    }
    else if (ext === '.svg') {
      if (size > maxSvg) throw new Error('SVG wallpaper is larger than the 16 MiB limit');
      const svg = await fs.readFile(temp, 'utf8');
      if (!/<svg[\s>]/i.test(svg.slice(0, 4096)) || /<script\b|<foreignObject\b|\bon[a-z]+\s*=|javascript:|@import|url\(\s*["']?(?!#|data:image\/)|\bhref\s*=\s*["'](?!#|data:image\/)/i.test(svg)) throw new Error('Unsafe or invalid SVG wallpaper');
      media = { kind:'image', width:0, height:0, duration:null };
    } else media = await probe(temp).then((result) => ({ ...result, kind:'image' }));
    const id = await new Promise((resolve, reject) => {
      const hash = crypto.createHash('sha256');
      const input = createReadStream(temp);
      input.on('data', (chunk) => hash.update(chunk));
      input.once('error', reject);
      input.once('end', () => resolve(hash.digest('hex')));
    });
    const filename = `${id}${ext}`;
    const file = path.join(library, filename);
    try { await fs.rename(temp, file); } catch (error) { if (error.code !== 'EEXIST') throw error; await fs.rm(temp, { force:true }); }
    const item = { id, name:path.basename(original, ext), file, source:'user', ...media, extension:ext, bytes:size };
    const catalogFile = path.join(library, 'catalog.json');
    const entries = await readJson(catalogFile, []);
    const next = [item, ...(Array.isArray(entries) ? entries.filter((entry) => entry.id !== id) : [])];
    const catalogTemp = `${catalogFile}.${process.pid}.tmp`;
    await fs.writeFile(catalogTemp, `${JSON.stringify(next, null, 2)}\n`, { mode:0o600 });
    await fs.rename(catalogTemp, catalogFile);
    return item;
  } catch (error) {
    await fs.rm(temp, { force:true });
    throw error;
  }
}

async function sendFile(req, res, item) {
  const file = await fs.realpath(item.file);
  const info = await fs.stat(file);
  const ext = path.extname(file).toLowerCase();
  const contentType = ({ '.svg':'image/svg+xml', '.png':'image/png', '.jpg':'image/jpeg', '.jpeg':'image/jpeg', '.webp':'image/webp', '.avif':'image/avif', '.gif':'image/gif', '.mp4':'video/mp4', '.m4v':'video/mp4', '.webm':'video/webm', '.mkv':'video/x-matroska', '.mov':'video/quicktime', '.avi':'video/x-msvideo', '.ogv':'video/ogg' })[ext] || 'application/octet-stream';
  let start = 0, end = info.size - 1, status = 200;
  const range = req.headers.range?.match(/^bytes=(\d*)-(\d*)$/);
  if (range) {
    if (!range[1] && !range[2]) { res.writeHead(416, { 'Content-Range':`bytes */${info.size}` }); return res.end(); }
    if (!range[1]) { const suffix = Number(range[2]); start = Math.max(0, info.size - suffix); }
    else { start = Number(range[1]); if (range[2]) end = Math.min(info.size - 1, Number(range[2])); }
    if (start > end || start >= info.size) { res.writeHead(416, { 'Content-Range':`bytes */${info.size}` }); return res.end(); }
    status = 206;
  }
  res.writeHead(status, { 'Content-Type':contentType, 'Content-Length':end-start+1, 'Accept-Ranges':'bytes', ...(status === 206 ? { 'Content-Range':`bytes ${start}-${end}/${info.size}` } : {}), 'Cache-Control':'no-store', 'X-Content-Type-Options':'nosniff' });
  if (req.method === 'HEAD') return res.end();
  createReadStream(file, { start, end }).pipe(res);
}

async function applyGdm(req) {
  const catalog = await readCatalog();
  const raw = await new Promise((resolve, reject) => {
    let body = ''; req.setEncoding('utf8');
    req.on('data', (chunk) => { body += chunk; if (body.length > 256 * 1024) reject(new Error('Configuration is too large')); });
    req.on('end', () => resolve(body)); req.on('error', reject);
  });
  const config = normalizeConfig(JSON.parse(raw || '{}'), catalog);
  return await new Promise((resolve, reject) => {
    const child = spawn('/usr/bin/pkexec', [gdmHelper], { stdio:['pipe','pipe','pipe'] });
    let stdout = '', stderr = '';
    child.stdout.setEncoding('utf8'); child.stderr.setEncoding('utf8');
    child.stdout.on('data', (data) => stdout += data); child.stderr.on('data', (data) => stderr += data);
    child.once('error', reject);
    child.once('close', (code) => code === 0 ? resolve({ ok:true, message:stdout.trim() || 'GDM wallpaper saved' }) : reject(new Error((stderr || stdout || `pkexec exited ${code}`).trim().slice(-1200))));
    child.stdin.end(JSON.stringify(config));
  });
}

export async function handleWallpaperRequest(req, res, url) {
  if (!url.pathname.startsWith('/api/wallpapers')) return false;
  if (!validOrigin(req)) { json(res, 403, { error:'Cross-origin request rejected' }); return true; }
  try {
    if (req.method === 'GET' && url.pathname === '/api/wallpapers') {
      const [items, config, displays, applied, gdm, lock] = await Promise.all([
        readCatalog(), readJson(configFile, { version:1, assignments:[] }),
        readJson(displaysFile, { displays:[] }), readJson(appliedFile, { revision:0, displays:[] }),
        readJson('/etc/tmos/wallpapers/gdm.json', { version:1, assignments:[] }),
        readJson(lockFile, { version:1, assignments:[] }),
      ]);
      json(res, 200, { items, config, displays:displays.displays || [], displayError:displays.error || null, applied, gdm, lock });
      return true;
    }
    if (req.method === 'POST' && url.pathname === '/api/wallpapers/import') {
      const item = await importFile(req, url);
      json(res, 201, { item });
      return true;
    }
    const fileMatch = url.pathname.match(/^\/api\/wallpapers\/file\/([a-f0-9]{64})$/);
    if ((req.method === 'GET' || req.method === 'HEAD') && fileMatch) {
      const item = await findItem(fileMatch[1]);
      if (!item || !await isAllowedAsset(item)) { json(res, 404, { error:'Wallpaper not found' }); return true; }
      await sendFile(req, res, item);
      return true;
    }
    if (req.method === 'POST' && url.pathname === '/api/wallpapers/desktop') {
      const raw = await new Promise((resolve, reject) => {
        let body = ''; req.setEncoding('utf8');
        req.on('data', (chunk) => { body += chunk; if (body.length > 256 * 1024) reject(new Error('Configuration is too large')); });
        req.on('end', () => resolve(body)); req.on('error', reject);
      });
      const body = JSON.parse(raw || '{}');
      const config = await saveUserConfig(body, await readCatalog());
      json(res, 200, { ok:true, config });
      return true;
    }
    if (req.method === 'POST' && url.pathname === '/api/wallpapers/gdm') {
      const result = await applyGdm(req);
      json(res, 200, result);
      return true;
    }
    if (req.method === 'POST' && url.pathname === '/api/wallpapers/lock') {
      const raw = await new Promise((resolve, reject) => {
        let body = ''; req.setEncoding('utf8');
        req.on('data', (chunk) => { body += chunk; if (body.length > 256 * 1024) reject(new Error('Configuration is too large')); });
        req.on('end', () => resolve(body)); req.on('error', reject);
      });
      const body = JSON.parse(raw || '{}');
      const config = await saveUserConfig(body, await readCatalog(), lockFile);
      json(res, 200, { ok:true, lock:config });
      return true;
    }
    json(res, 404, { error:'Not found' });
  } catch (error) {
    if (!res.headersSent && !res.writableEnded)
      json(res, 400, { error:error.message || 'Wallpaper request failed' });
    else if (!res.destroyed)
      res.destroy(error);
  }
  return true;
}
