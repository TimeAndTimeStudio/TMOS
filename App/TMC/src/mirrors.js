// TMC DNF mirror control: read the Fedora mirror presets, report the current
// /etc/yum.repos.d/fedora-direct.repo, and atomically swap it through the
// pkexec helper /usr/libexec/tmos-set-dnf-mirror (polkit AUTH_ADMIN_KEEP,
// mirrors the GDM wallpaper flow in wallpaper.js).
import path from 'node:path';
import { spawn } from 'node:child_process';
import { promises as fs } from 'node:fs';
import { fileURLToPath } from 'node:url';

const helper = '/usr/libexec/tmos-set-dnf-mirror';
const repoFile = '/etc/yum.repos.d/fedora-direct.repo';
const contentType = 'application/json; charset=utf-8';

// Embedded fallback presets, kept in sync with config/mirrors.json. Used only
// when neither the repo copy nor the installed /etc/tmos/mirrors.json exists.
const embeddedConfig = {
  schema: 1,
  default: 'official',
  mirrors: {
    'official': {
      label: 'Fedora official (dl.fedoraproject.org)',
      releases: 'https://dl.fedoraproject.org/pub/fedora/linux/releases',
      updates: 'https://dl.fedoraproject.org/pub/fedora/linux/updates',
      cloud: 'https://download.fedoraproject.org/pub/fedora/linux/releases',
    },
    'huawei': {
      label: 'Huawei Cloud (mirrors.huaweicloud.com)',
      releases: 'https://mirrors.huaweicloud.com/repository/fedora/releases',
      updates: 'https://mirrors.huaweicloud.com/repository/fedora/updates',
      cloud: 'https://mirrors.huaweicloud.com/repository/fedora/releases',
    },
    'freedif': {
      label: 'freedif (mirror.freedif.org)',
      releases: 'https://mirror.freedif.org/fedora/fedora/linux/releases',
      updates: 'https://mirror.freedif.org/fedora/fedora/linux/updates',
      cloud: 'https://mirror.freedif.org/fedora/fedora/linux/releases',
    },
  },
};

// Candidate preset files in load order: explicit env override, the TMOS source
// tree (dev host working copy), then the installed system copy.
function candidates() {
  const list = [];
  if (process.env.TMOS_MIRRORS_JSON) list.push(process.env.TMOS_MIRRORS_JSON);
  list.push(fileURLToPath(new URL('../../../config/mirrors.json', import.meta.url)));
  list.push('/etc/tmos/mirrors.json');
  return list;
}

function validConfig(value) {
  if (!value || typeof value !== 'object' || !value.mirrors || typeof value.mirrors !== 'object') return null;
  const mirrors = {};
  for (const [id, mirror] of Object.entries(value.mirrors)) {
    if (!/^[A-Za-z0-9._-]+$/.test(id) || !mirror || typeof mirror !== 'object') continue;
    if (typeof mirror.releases !== 'string' || !/^https:\/\//.test(mirror.releases)) continue;
    mirrors[id] = {
      label: typeof mirror.label === 'string' && mirror.label ? mirror.label : id,
      releases: mirror.releases,
      updates: typeof mirror.updates === 'string' && mirror.updates ? mirror.updates : mirror.releases,
      cloud: typeof mirror.cloud === 'string' && mirror.cloud ? mirror.cloud : mirror.releases,
    };
  }
  if (!Object.keys(mirrors).length) return null;
  const fallback = typeof value.default === 'string' && mirrors[value.default] ? value.default : 'official';
  return { default: mirrors[fallback] ? fallback : Object.keys(mirrors)[0], mirrors };
}

async function loadMirrorConfig() {
  if (process.env.TMOS_MIRRORS_JSON) {
    try { const loaded = validConfig(JSON.parse(await fs.readFile(process.env.TMOS_MIRRORS_JSON, 'utf8'))); if (loaded) return loaded; } catch { /* fall through */ }
  }
  for (const candidate of candidates()) {
    if (candidate === process.env.TMOS_MIRRORS_JSON) continue;
    try {
      const loaded = validConfig(JSON.parse(await fs.readFile(candidate, 'utf8')));
      if (loaded) return loaded;
    } catch { /* try next source */ }
  }
  return validConfig(embeddedConfig);
}

function getPresets(mirror) {
  return Object.keys(mirror.mirrors).map((id) => ({ id, ...mirror.mirrors[id] }));
}

function defaultMirrorId(mirror) {
  return mirror.default;
}

function json(res, status, data) {
  const body = Buffer.from(JSON.stringify(data));
  res.writeHead(status, { 'Content-Type':contentType, 'Content-Length':body.length, 'Cache-Control':'no-store', 'X-Content-Type-Options':'nosniff' });
  res.end(body);
}

function validOrigin(req) {
  const origin = req.headers.origin;
  return !origin || origin === `http://127.0.0.1:${Number(process.env.TMC_PORT || 8650)}`;
}

async function readJson(file, fallback) {
  try { return JSON.parse(await fs.readFile(file, 'utf8')); } catch { return fallback; }
}

// Parse the current repo per section: { fedora: [baseurl...], updates:[...] }.
async function readCurrentRepo() {
  try {
    const text = await fs.readFile(repoFile, 'utf8');
    const sections = {};
    let current = null;
    for (const line of text.split('\n')) {
      const section = line.match(/^\[([A-Za-z0-9_-]+)\]\s*$/);
      if (section) { current = section[1]; sections[current] = sections[current] || []; continue; }
      const base = line.match(/^baseurl\s*=\s*(\S+)\s*$/);
      if (base && current) sections[current].push(base[1]);
    }
    return { sections, metalink: /^\s*(metalink|mirrorlist)\s*=/m.test(text) };
  } catch {
    return { sections: {}, metalink: false };
  }
}

function sameUrls(left, right) {
  if (left.length !== right.length) return false;
  const a = [...left].sort(); const b = [...right].sort();
  return a.every((value, index) => value === b[index]);
}

// Which preset matches the current [fedora] baseurls? "official" is the
// canonical 3-source list; the other presets are single-mirror. Returns null
// when the current file matches no preset (mirror manager hand edits, e.g.)
// so the UI falls back to the configured default preset.
function classifyCurrent(sections, mirror) {
  const fedora = sections.fedora || [];
  const picks = Object.keys(mirror.mirrors);
  if (picks.includes('official')) {
    const official = mirror.mirrors.official;
    const canonical = [
      `${official.releases}/$releasever/Everything/$basearch/os/`,
      `${mirror.mirrors.huawei?.releases ?? ''}/$releasever/Everything/$basearch/os/`,
      `${mirror.mirrors.freedif?.releases ?? ''}/$releasever/Everything/$basearch/os/`,
    ].filter(Boolean);
    if (sameUrls(fedora, canonical)) return 'official';
  }
  for (const id of picks) {
    if (id === 'official') continue;
    if (sameUrls(fedora, [`${mirror.mirrors[id].releases}/$releasever/Everything/$basearch/os/`])) return id;
  }
  return null;
}

function renderSection(name, title, baseUrls, suffix) {
  const lines = [`[${name}]`, `name=${title}`, ...baseUrls.map((base) => `baseurl=${base}${suffix}`)];
  lines.push('enabled=1', 'gpgcheck=1', 'repo_gpgcheck=0', 'gpgkey=file:///etc/pki/rpm-gpg/RPM-GPG-KEY-fedora-$releasever-primary');
  return lines.join('\n');
}

// Canonical 3-source repository for the official preset (same failover order
// as config/repos/fedora-direct.repo); single-source for the others.
function buildRepoContent(body, mirror) {
  const selected = mirror.mirrors[body.preset];
  if (!selected) throw new Error(`Unknown mirror preset: ${body.preset}`);
  const official = mirror.mirrors.official;
  const huawei = mirror.mirrors.huawei;
  const freedif = mirror.mirrors.freedif;
  const releases = body.preset === 'official' ? [official.releases, huawei.releases, freedif.releases] : [selected.releases];
  const updates = body.preset === 'official' ? [official.updates, huawei.updates, freedif.updates] : [selected.updates];
  return renderRepo(releases, updates);
}

function renderRepo(releasesBase, updatesBase) {
  const header = [
    '# Managed by TMOS Control Center. Hand edits persist until the next',
    '# DNF mirror change overwrites this file. All servers below are listed',
    '# by Fedora MirrorManager for the release/arch.',
  ].join('\n') + '\n';
  const fedora = renderSection('fedora', 'Fedora $releasever - $basearch', releasesBase, '/$releasever/Everything/$basearch/os/');
  const updates = renderSection('updates', 'Fedora $releasever - $basearch - Updates', updatesBase, '/$releasever/Everything/$basearch/');
  return `${header}${fedora}\n\n${updates}\n`;
}

function readBody(req) {
  return new Promise((resolve, reject) => {
    let body = '';
    req.setEncoding('utf8');
    req.on('data', (chunk) => { body += chunk; if (body.length > 64 * 1024) reject(new Error('Repository body is too large')); });
    req.on('end', () => resolve(body));
    req.on('error', reject);
  });
}

// Write the assembled repository content atomically via the root helper.
async function applyRepo(content) {
  return await new Promise((resolve, reject) => {
    const child = spawn('/usr/bin/pkexec', [helper], { stdio:['pipe','pipe','pipe'] });
    let stdout = '', stderr = '';
    child.stdout.setEncoding('utf8'); child.stderr.setEncoding('utf8');
    child.stdout.on('data', (data) => stdout += data);
    child.stderr.on('data', (data) => stderr += data);
    child.once('error', reject);
    child.once('close', (code) => code === 0 ? resolve({ ok:true, message:stdout.trim() || 'DNF mirror updated' }) : reject(new Error((stderr || stdout || `pkexec exited ${code}`).trim().slice(-1200))));
    child.stdin.end(JSON.stringify({ version:1, content }));
  });
}

export async function handleDnfMirrorRequest(req, res, url) {
  if (!url.pathname.startsWith('/api/dnf-mirror')) return false;
  if (!validOrigin(req)) { json(res, 403, { error:'Cross-origin request rejected' }); return true; }
  try {
    if (req.method === 'GET' && url.pathname === '/api/dnf-mirror') {
      const mirror = await loadMirrorConfig();
      const [current, applied] = await Promise.all([readCurrentRepo(), readJson(path.join(configHomeFallback(), 'tmc/dnf-mirror.json'), { preset:null })]);
      const presets = getPresets(mirror).map((entry) => ({ ...entry, selected: entry.id === classifyCurrent(current.sections, mirror) }));
      json(res, 200, { default:defaultMirrorId(mirror), presets, current, applied });
      return true;
    }
    if (req.method === 'POST' && url.pathname === '/api/dnf-mirror') {
      const body = JSON.parse((await readBody(req)) || '{}');
      if (!body || typeof body !== 'object' || typeof body.preset !== 'string') throw new Error('Invalid DNF mirror request');
      const mirror = await loadMirrorConfig();
      const content = buildRepoContent(body, mirror);
      const result = await applyRepo(content);
      await saveApplied(presetApplied(body, mirror));
      json(res, 200, result);
      return true;
    }
    json(res, 404, { error:'Not found' });
  } catch (error) {
    if (!res.headersSent && !res.writableEnded)
      json(res, 400, { error:error.message || 'DNF mirror request failed' });
    else if (!res.destroyed)
      res.destroy(error);
  }
  return true;
}

function configHomeFallback() {
  return process.env.XDG_CONFIG_HOME || path.join(process.env.HOME || '/root', '.config');
}

function presetApplied(body, _mirror) {
  return { preset: body.preset, at: Date.now() };
}

async function saveApplied(state) {
  const directory = path.join(configHomeFallback(), 'tmc');
  await fs.mkdir(directory, { recursive:true, mode:0o700 });
  const target = path.join(directory, 'dnf-mirror.json');
  const temp = `${target}.${process.pid}.tmp`;
  await fs.writeFile(temp, `${JSON.stringify(state, null, 2)}\n`, { mode:0o600 });
  await fs.rename(temp, target);
}
