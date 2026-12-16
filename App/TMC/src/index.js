#!/usr/bin/env node
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import process from 'node:process';
import { readdirSync, promises as fs } from 'node:fs';
import { spawn, spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { handleWallpaperRequest } from './wallpaper.js';
import { handleDnfMirrorRequest } from './mirrors.js';
import { getAppServices, planStopApp, planCloseWindow, executeStopPlan } from './services.js';

const PORT = Number(process.env.TMC_PORT || 8650);
const HOST = '127.0.0.1';
const DATA_DIR = process.env.TMC_DATA_DIR || path.join(process.env.XDG_CONFIG_HOME || path.join(os.homedir(), '.config'), 'tmc');
const BLACKLIST_FILE = path.join(DATA_DIR, 'blacklist.json');
const WEB_DIR = path.resolve(new URL('../web/', import.meta.url).pathname);
const iconCache = new Map();
const PROCESS_HELPER = fileURLToPath(new URL('./app-process.cjs', import.meta.url));
let iconThemePreferencePromise;
const launchingManagedApps = new Set();

// TMC's server runs as a systemd user unit. That unit starts before (or
// without) the graphical session environment, so process.env can miss
// WAYLAND_DISPLAY even though the user has a live Wayland session. Resolve the
// session socket from XDG_RUNTIME_DIR before spawning any desktop app.
function desktopEnvironment() {
  const uid = typeof process.getuid === 'function' ? process.getuid() : 0;
  const runtime = process.env.XDG_RUNTIME_DIR || `/run/user/${uid}`;
  const env = {
    ...process.env,
    XDG_RUNTIME_DIR: runtime,
    XDG_SESSION_TYPE: process.env.XDG_SESSION_TYPE || 'wayland',
  };
  if (!env.WAYLAND_DISPLAY) {
    try {
      const sockets = readdirSync(runtime)
        .filter((name) => /^wayland-\d+$/.test(name))
        .sort();
      if (sockets.length)
        env.WAYLAND_DISPLAY = sockets[0];
    } catch {
    }
  }
  if (!env.DBUS_SESSION_BUS_ADDRESS && env.WAYLAND_DISPLAY)
    env.DBUS_SESSION_BUS_ADDRESS = `unix:path=${runtime}/bus`;
  return env;
}
function launchDesktopCommand(command, args, options) {
  return new Promise((resolve, reject) => {
    const child = spawn(command, args, { ...options, detached:true, stdio:['ignore', 'ignore', 'pipe'], shell:false });
    let stderr = '';
    let settled = false;
    let startupTimer;
    const stopCapture = () => {
      child.stderr?.removeListener('data', capture);
      child.stderr?.resume();
    };
    const capture = (chunk) => {
      if (stderr.length < 32 * 1024) stderr += chunk.toString('utf8').slice(0, 32 * 1024 - stderr.length);
    };
    const cleanup = () => {
      clearTimeout(startupTimer);
      child.removeListener('spawn', onSpawn);
      child.removeListener('error', onError);
      child.removeListener('exit', onExit);
      stopCapture();
    };
    const onError = (error) => {
      if (settled) return;
      settled = true;
      cleanup();
      reject(error);
    };
    const onExit = (code, signal) => {
      if (settled || (code === 0 && !signal)) return;
      settled = true;
      cleanup();
      const detail = stderr.trim();
      const result = signal ? `terminated by ${signal}` : `exited with code ${code}`;
      reject(new Error(`${result}${detail ? `: ${detail}` : ''}`));
    };
    const onSpawn = () => {
      child.unref();
      startupTimer = setTimeout(() => {
        if (settled) return;
        settled = true;
        cleanup();
        resolve(child.pid);
      }, 2000);
    };
    child.stderr?.on('data', capture);
    child.once('spawn', onSpawn);
    child.once('error', onError);
    child.once('exit', onExit);
  });
}
const managedIds = ['tmc', 'tmf', 'tmg', 'tml', 'tms', 'tmt', 'tmssh', 'tmv'];
const SYSTEMD_UNITS = Object.fromEntries(managedIds.map(id => [id, `tmos-${id}-server.service`]));

function appDirectories() {
  const dataHome = process.env.XDG_DATA_HOME || path.join(os.homedir(), '.local/share');
  const dataDirs = (process.env.XDG_DATA_DIRS || '/usr/local/share:/usr/share').split(':').filter(Boolean);
  return [...new Set([dataHome, ...dataDirs].map((d) => path.resolve(d, 'applications')))];
}
function unescapeValue(v) { return v.replace(/\\([snrt\\])/g, (_, c) => ({ s:' ', n:'\n', r:'\r', t:'\t', '\\':'\\' }[c])); }
function parseDesktop(text, file, id) {
  let inEntry = false;
  const values = {};
  for (const raw of text.split(/\r?\n/)) {
    const line = raw.trim();
    if (line.startsWith('[')) { inEntry = line === '[Desktop Entry]'; continue; }
    if (!inEntry || !line || line.startsWith('#')) continue;
    const i = line.indexOf('=');
    if (i < 1) continue;
    values[line.slice(0, i)] = unescapeValue(line.slice(i + 1));
  }
  if ((values.Type || 'Application') !== 'Application' || values.Hidden === 'true' || values.NoDisplay === 'true') return null;
  const locale = (process.env.LC_MESSAGES || process.env.LANG || 'en').split('.')[0].split('_')[0];
  const name = values[`Name[${locale}]`] || values.Name;
  if (!name) return null;
  const only = (values.OnlyShowIn || '').split(';').filter(Boolean);
  const not = (values.NotShowIn || '').split(';').filter(Boolean);
  const desktops = (process.env.XDG_CURRENT_DESKTOP || '').split(':').filter(Boolean);
  if (only.length && desktops.length && !only.some((d) => desktops.includes(d))) return null;
  if (not.some((d) => desktops.includes(d))) return null;
    return { id, name, comment: values[`Comment[${locale}]`] || values.Comment || '', icon: values.Icon || '', file, exec: values.Exec || '', workingDirectory: values.Path || '', terminal: values.Terminal === 'true', categories: (values.Categories || '').split(';').filter(Boolean) };
}
async function listDesktopFiles(root, base = root, depth = 0) {
  if (depth > 12) return [];
  let entries;
  try { entries = await fs.readdir(root, { withFileTypes: true }); } catch { return []; }
  const found = [];
  for (const entry of entries) {
    const full = path.join(root, entry.name);
    if (entry.isDirectory()) found.push(...await listDesktopFiles(full, base, depth + 1));
    else if (entry.isFile() && entry.name.endsWith('.desktop')) found.push({ file: full, id: path.relative(base, full).split(path.sep).join('/') });
  }
  return found;
}
async function discover() {
  const byId = new Map();
  for (const dir of appDirectories()) {
    for (const item of await listDesktopFiles(dir)) {
      if (byId.has(item.id)) continue;
      try {
        const app = parseDesktop(await fs.readFile(item.file, 'utf8'), item.file, item.id);
        if (app) byId.set(item.id, app);
      } catch { /* broken entries do not prevent other apps from appearing */ }
    }
  }
  return [...byId.values()].sort((a, b) => a.name.localeCompare(b.name, undefined, { sensitivity: 'base' }));
}
async function readBlacklist() {
  try {
    const data = JSON.parse(await fs.readFile(BLACKLIST_FILE, 'utf8'));
    return Array.isArray(data) ? data.filter((x) => typeof x === 'string') : [];
  } catch { return []; }
}
async function iconThemePreference() {
  if (process.env.TMC_ICON_THEME) return process.env.TMC_ICON_THEME;
  if (!iconThemePreferencePromise) iconThemePreferencePromise = (async () => {
    const configHome = process.env.XDG_CONFIG_HOME || path.join(os.homedir(), '.config');
    for (const file of [path.join(configHome, 'gtk-4.0/settings.ini'), path.join(configHome, 'gtk-3.0/settings.ini')]) {
      try {
        const text = await fs.readFile(file, 'utf8');
        const match = text.match(/^\s*gtk-icon-theme-name\s*=\s*["']?([^"'\r\n#]+)["']?\s*$/m);
        if (match) return match[1].trim();
      } catch { /* try the next desktop setting file */ }
    }
    try {
      const text = await fs.readFile(path.join(configHome, 'kdeglobals'), 'utf8');
      const section = text.match(/^\[Icons\]([\s\S]*?)(?:^\[|$)/m)?.[1] || '';
      return section.match(/^\s*Theme\s*=\s*(.+)\s*$/m)?.[1]?.trim() || '';
    } catch { return ''; }
  })();
  return iconThemePreferencePromise;
}
async function findIcon(app) {
  const value = String(app.icon || '').trim();
  if (!value) return null;
  if (iconCache.has(value)) return iconCache.get(value);
  const extensions = ['.svg', '.png', '.xpm', '.webp', '.jpg', '.jpeg', '.ico'];
  // Desktop entries commonly use dotted themed icon names such as
  // org.gnome.Nautilus; path.extname() mistakes `.Nautilus` for an extension.
  const explicitExtension = extensions.find((extension) => value.toLowerCase().endsWith(extension)) || '';
  if (path.isAbsolute(value) && path.extname(value) && !explicitExtension) {
    iconCache.set(value, null);
    return null;
  }
  const candidates = [];
  if (path.isAbsolute(value)) {
    candidates.push(value);
    if (!explicitExtension) for (const ext of extensions) candidates.push(`${value}${ext}`);
  } else {
    const name = explicitExtension ? path.basename(value, explicitExtension) : path.basename(value);
    const names = explicitExtension ? [path.basename(value)] : extensions.map((ext) => `${name}${ext}`);
    const dataHome = process.env.XDG_DATA_HOME || path.join(os.homedir(), '.local/share');
    const dataRoots = [dataHome, ...(process.env.XDG_DATA_DIRS || '/usr/local/share:/usr/share').split(':').filter(Boolean)];
    const preferred = await iconThemePreference();
    for (const root of dataRoots) {
      if (value.includes('/')) candidates.push(path.resolve(path.dirname(app.file), value));
      let themeEntries = [];
      try { themeEntries = await fs.readdir(path.join(root, 'icons'), { withFileTypes:true }); } catch { /* icon theme directory is optional */ }
      const themes = themeEntries.filter((entry) => entry.isDirectory()).map((entry) => entry.name);
      themes.sort((a, b) => {
        const rank = (theme) => theme === preferred ? 0 : theme === 'hicolor' ? 1 : 2;
        return rank(a) - rank(b) || a.localeCompare(b);
      });
      for (const theme of themes) {
        const themePath = path.join(root, 'icons', theme);
        let sizeEntries = [];
        try { sizeEntries = await fs.readdir(themePath, { withFileTypes:true }); } catch { continue; }
        const sizeDirs = sizeEntries.filter((entry) => entry.isDirectory()).map((entry) => entry.name);
        const sizeRank = (size) => {
          if (size === 'scalable' || size === 'symbolic') return 0;
          const dimension = Number(size.match(/^(\d+)x\d+/)?.[1]);
          return Number.isFinite(dimension) ? Math.abs(dimension - 64) + 1 : 1000;
        };
        sizeDirs.sort((a, b) => sizeRank(a) - sizeRank(b) || a.localeCompare(b));
        for (const size of sizeDirs) {
          const sizePath = path.join(themePath, size);
          let groupEntries = [];
          try { groupEntries = await fs.readdir(sizePath, { withFileTypes:true }); } catch { continue; }
          const groups = groupEntries.filter((entry) => entry.isDirectory()).map((entry) => entry.name);
          groups.sort((a, b) => (a === 'apps' ? -1 : b === 'apps' ? 1 : a.localeCompare(b)));
          for (const group of groups) for (const fileName of names) {
            candidates.push(path.join(sizePath, group, fileName));
          }
        }
      }
      for (const fileName of names) candidates.push(path.join(root, 'pixmaps', fileName));
    }
  }
  let result = null;
  for (const candidate of candidates) {
    try { if ((await fs.stat(candidate)).isFile()) { result = candidate; break; } } catch { /* try the next icon theme path */ }
  }
  iconCache.set(value, result);
  return result;
}
function parseExec(exec, app) {
  // Desktop Entry Exec is an argv description, never a shell command. Parse quotes
  // and backslashes, then expand/drop the standard field codes before spawn().
  const words = [];
  let word = '', quote = false, escape = false, started = false;
  for (const ch of exec) {
    if (escape) { word += ch; escape = false; started = true; continue; }
    if (ch === '\\' && quote) { escape = true; continue; }
    if (ch === '"') { quote = !quote; started = true; continue; }
    if (/\s/.test(ch) && !quote) { if (started) { words.push(word); word = ''; started = false; } continue; }
    word += ch; started = true;
  }
  if (escape || quote) throw new Error('Invalid quoting in desktop entry');
  if (started) words.push(word);
  const expanded = [];
  for (let token of words) {
    token = token.replace(/%%/g, '\0');
    if (token === '%i') { if (app.icon) expanded.push('--icon', app.icon); continue; }
    if (/^%[fFuUdDnNckvm]/.test(token)) continue;
    token = token.replace(/%c/g, app.name).replace(/%k/g, app.file).replace(/\0/g, '%');
    expanded.push(token);
  }
  const clean = expanded;
  if (!clean.length || !clean[0]) throw new Error('Desktop entry has no executable');
  return clean;
}
function resolveManagedAppId(app) {
  if (app.terminal) return null;
  try {
    const executable = parseExec(app.exec, app)[0];
    return managedIds.find((id) => path.basename(executable) === `run-${id}.sh`
      && /(?:^|[\\/])(?:app|apps)[\\/]/i.test(executable)
      && executable.toLowerCase().includes(`/` + id + `/`)) || null;
  } catch { return null; }
}
function send(res, status, body) {
  const data = JSON.stringify(body);
  res.writeHead(status, { 'Content-Type':'application/json; charset=utf-8', 'Content-Length':Buffer.byteLength(data), 'Cache-Control':'no-store', 'X-Content-Type-Options':'nosniff' });
  res.end(data);
}
async function handle(req, res) {
  const url = new URL(req.url || '/', `http://${HOST}:${PORT}`);
  if (await handleDnfMirrorRequest(req, res, url)) return;
  if (await handleWallpaperRequest(req, res, url)) return;
  if (req.method === 'GET' || req.method === 'HEAD') {
    const pathname = url.pathname === '/' ? '/index.html' : decodeURIComponent(url.pathname);
    const file = path.resolve(WEB_DIR, `.${pathname}`);
    if (!file.startsWith(`${WEB_DIR}${path.sep}`)) return send(res, 400, { error:'Invalid path' });
    try {
      const contents = await fs.readFile(file);
      const type = ({ '.html':'text/html; charset=utf-8', '.js':'text/javascript; charset=utf-8', '.css':'text/css; charset=utf-8', '.svg':'image/svg+xml', '.ttf':'font/ttf' })[path.extname(file)] || 'application/octet-stream';
      res.writeHead(200, { 'Content-Type':type, 'Content-Length':contents.length, 'X-Content-Type-Options':'nosniff', 'Cache-Control':'no-store', 'Content-Security-Policy':"default-src 'self'; img-src 'self' data:; media-src 'self'; style-src 'self' 'sha256-D9vx7F2VwawoWN5dfE81UD5DTQah4OAEhu4WFaPNV20='; script-src 'self'; object-src 'none'; base-uri 'none'; frame-ancestors 'none'" });
      return req.method === 'HEAD' ? res.end() : res.end(contents);
    } catch { /* let API routes report JSON errors below */ }
  }
  if (req.method === 'GET' && url.pathname === '/api/apps') {
    const [apps, blacklist] = await Promise.all([discover(), readBlacklist()]);
    const visible = apps.filter((app) => !blacklist.includes(app.id));
    const listed = await Promise.all(visible.map(async ({ exec, file, ...app }) => ({
      ...app,
      managedAppId: resolveManagedAppId({ ...app, exec, file }),
      singleInstance: Boolean(resolveManagedAppId({ ...app, exec, file })),
      iconUrl: await findIcon(app) ? `/api/icons/${encodeURIComponent(app.id)}` : null,
    })));
    return send(res, 200, { apps:listed });
  }
  if (req.method === 'GET' && url.pathname === '/api/services') {
    const apps = await getAppServices();
    return send(res, 200, { apps: apps.map(({ stopPids, ...app }) => app) });
  }
  if (req.method === 'POST' && url.pathname === '/api/services/stop') {
    const origin = req.headers.origin;
    if (origin && origin !== `http://${HOST}:${PORT}`) return send(res, 403, { error: 'Cross-origin stop requests are not allowed' });
    if (!String(req.headers['content-type'] || '').toLowerCase().startsWith('application/json')) {
      return send(res, 415, { error: 'A JSON request is required' });
    }
    let body = {};
    try {
      body = await new Promise((resolve, reject) => {
        let raw = '';
        req.on('data', (chunk) => {
          raw += chunk;
          if (raw.length > 8192) reject(new Error('request body too large'));
        });
        req.on('end', () => {
          try { resolve(JSON.parse(raw || '{}')); } catch (error) { reject(error); }
        });
      });
    } catch {
      return send(res, 400, { error: 'Invalid request' });
    }
    const plan = await planStopApp(body.appId);
    if (!plan) return send(res, 404, { error: 'Unknown app' });
    if (!plan.pids.length) return send(res, 409, { error: 'No matching app server or window is running' });
    // Stop the systemd-owned backend first so Restart=on-failure cannot bring
    // it back after the window helper kills the process.
    const unit = SYSTEMD_UNITS[plan.appId];
    if (unit)
      spawnSync('systemctl', ['--user', 'stop', unit], { stdio:'ignore' });
    let stopper;
    try {
      stopper = spawn(process.execPath, [PROCESS_HELPER, 'stop-delayed', plan.appId], {
        detached: true,
        stdio: 'ignore',
        env: process.env,
        shell: false,
      });
      await new Promise((resolve, reject) => {
        stopper.once('spawn', resolve);
        stopper.once('error', reject);
      });
    } catch (error) {
      return send(res, 500, { error: 'Could not start the app shutdown helper: ' + error.message });
    }
    send(res, 202, { ok: true, appId: plan.appId, targets: plan.pids.length });
    stopper.unref();
    return;
  }
  if (req.method === 'POST' && url.pathname === '/api/services/close') {
    const origin = req.headers.origin;
    if (origin && origin !== `http://${HOST}:${PORT}`) return send(res, 403, { error: 'Cross-origin close requests are not allowed' });
    if (!String(req.headers['content-type'] || '').toLowerCase().startsWith('application/json')) {
      return send(res, 415, { error: 'A JSON request is required' });
    }
    let body = {};
    try {
      body = await new Promise((resolve, reject) => {
        let raw = '';
        req.on('data', (chunk) => {
          raw += chunk;
          if (raw.length > 8192) reject(new Error('request body too large'));
        });
        req.on('end', () => {
          try { resolve(JSON.parse(raw || '{}')); } catch (error) { reject(error); }
        });
      });
    } catch {
      return send(res, 400, { error: 'Invalid request' });
    }
    const plan = await planCloseWindow(body.appId);
    if (!plan) return send(res, 404, { error: 'Unknown app' });
    if (!plan.pids.length) return send(res, 409, { error: 'No app window is open' });
    const stopped = await executeStopPlan(plan, 5000);
    return send(res, 202, { ok: true, appId: plan.appId, targets: stopped.signalled });
  }
  const iconMatch = url.pathname.match(/^\/api\/icons\/(.+)$/);
  if (req.method === 'GET' && iconMatch) {
    const id = decodeURIComponent(iconMatch[1]);
    const [app, blacklist] = await Promise.all([
      discover().then((items) => items.find((item) => item.id === id)),
      readBlacklist(),
    ]);
    if (!app || blacklist.includes(id)) return send(res, 404, { error:'Icon not found' });
    const iconPath = await findIcon(app);
    if (!iconPath) return send(res, 404, { error:'Icon not found' });
    try {
      const data = await fs.readFile(iconPath);
      const type = ({ '.svg':'image/svg+xml', '.png':'image/png', '.xpm':'image/x-xpixmap', '.webp':'image/webp', '.jpg':'image/jpeg', '.jpeg':'image/jpeg', '.ico':'image/vnd.microsoft.icon' })[path.extname(iconPath).toLowerCase()] || 'application/octet-stream';
      res.writeHead(200, { 'Content-Type':type, 'Content-Length':data.length, 'Cache-Control':'public, max-age=3600', 'X-Content-Type-Options':'nosniff' });
      return res.end(data);
    } catch { return send(res, 404, { error:'Icon not found' }); }
  }
  if (req.method === 'POST' && url.pathname === '/api/launch') {
    let body = {}; try { body = await new Promise((resolve, reject) => { let raw=''; req.on('data', (c) => { raw += c; if (raw.length > 32768) reject(new Error('body too large')); }); req.on('end', () => { try { resolve(JSON.parse(raw || '{}')); } catch (e) { reject(e); } }); }); } catch { return send(res, 400, { error:'Invalid request' }); }
    const app = (await discover()).find((x) => x.id === body.id);
    if (!app) return send(res, 404, { error:'Application not found' });
    if ((await readBlacklist()).includes(app.id)) return send(res, 403, { error:'Application is hidden by the blacklist' });
    const managedAppId = resolveManagedAppId(app);
    if (managedAppId) {
      if (launchingManagedApps.has(managedAppId)) {
        return send(res, 200, { ok:true, alreadyRunning:true, starting:true, managedAppId });
      }
      launchingManagedApps.add(managedAppId);
      try {
        const services = await getAppServices();
        const current = services.find((item) => item.id === managedAppId);
        if (current?.uiRunning || current?.launcherRunning) {
          launchingManagedApps.delete(managedAppId);
          return send(res, 200, { ok:true, alreadyRunning:true, managedAppId });
        }
      } catch (error) {
        launchingManagedApps.delete(managedAppId);
        return send(res, 503, { error:'Could not verify whether ' + managedAppId.toUpperCase() + ' is already running' });
      }
    }
    try {
      const argv = parseExec(app.exec, app);
      const command = app.terminal ? (process.env.TERMINAL || 'x-terminal-emulator') : argv[0];
      const args = app.terminal ? ['-e', argv[0], ...argv.slice(1)] : argv.slice(1);
      const cwd = app.workingDirectory ? path.resolve(path.dirname(app.file), app.workingDirectory) : undefined;
      await launchDesktopCommand(command, args, { env:desktopEnvironment(), ...(cwd ? { cwd } : {}) });
      return send(res, managedAppId ? 200 : 202, { ok:true, name:app.name, ...(managedAppId ? { managedAppId, starting:true } : {}) });
    } catch (e) { return send(res, 422, { error:e.message }); }
    finally { if (managedAppId) launchingManagedApps.delete(managedAppId); }
  }
  return send(res, 404, { error:'Not found' });
}
const server = http.createServer((req, res) => {
  handle(req, res).catch((e) => {
    console.error(e);
    if (!res.headersSent && !res.writableEnded)
      send(res, 500, { error:'Internal server error' });
    else if (!res.destroyed)
      res.destroy(e);
  });
});
if (process.env.TMC_TEST_NO_LISTEN !== '1') {
  server.listen(PORT, HOST, () => console.log(`TMC app center listening at http://${HOST}:${PORT}`));
  for (const signal of ['SIGINT', 'SIGTERM']) process.on(signal, () => server.close(() => process.exit(0)));
}

export { launchDesktopCommand, desktopEnvironment };
