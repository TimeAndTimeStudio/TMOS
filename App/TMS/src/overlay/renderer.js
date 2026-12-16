import fs from 'node:fs';
import path from 'node:path';
import { randomUUID } from 'node:crypto';
import { ValidationError } from '../core/errors.js';

const DEFAULTS = { name: '', url: '', enabled: false, x: 20, y: 20, width: 640, height: 360, originalWidth: 640, originalHeight: 360, opacity: 100, viewportWidth: 640, viewportHeight: 360, cropLeft: 0, cropTop: 0, cropRight: 0, cropBottom: 0 };
export function normalizeOverlay(value, current = DEFAULTS) {
  if (!value || typeof value !== 'object' || Array.isArray(value)) throw new ValidationError('Overlay must be an object');
  for (const key of Object.keys(value)) if (!(key in DEFAULTS)) throw new ValidationError(`Unknown overlay setting: ${key}`);
  const next = { ...DEFAULTS, ...current, ...value };
  if (current === DEFAULTS) {
    // Older saved layers have their initial viewport but no original size.
    next.originalWidth = value.originalWidth ?? value.viewportWidth ?? value.width ?? DEFAULTS.width;
    next.originalHeight = value.originalHeight ?? value.viewportHeight ?? value.height ?? DEFAULTS.height;
  }
  if (typeof next.name !== 'string' || next.name.length > 100) throw new ValidationError('Invalid overlay name');
  if (typeof next.url !== 'string' || next.url.length > 4096) throw new ValidationError('Overlay URL is invalid');
  next.url = next.url.trim();
  if (next.url) {
    let url;
    try { url = new URL(next.url); } catch { throw new ValidationError('Enter an http:// or https:// overlay URL'); }
    if (!['http:', 'https:'].includes(url.protocol) || url.username || url.password) throw new ValidationError('Overlay requires an HTTP or HTTPS URL without embedded credentials');
    next.url = url.href;
  }
  if (typeof next.enabled !== 'boolean') throw new ValidationError('Overlay enabled must be a boolean');
  if (next.enabled && !next.url) throw new ValidationError('Enter the overlay URL first');
  for (const [key, min, max] of [['x',-3840,3840],['y',-2160,2160],['width',16,1920],['height',16,1080],['originalWidth',16,1920],['originalHeight',16,1080],['opacity',0,100],['viewportWidth',16,1920],['viewportHeight',16,1080]]) {
    if (!Number.isInteger(next[key]) || next[key] < min || next[key] > max) throw new ValidationError(`Overlay ${key} must be an integer between ${min} and ${max}`);
  }
  for (const key of ['cropLeft', 'cropTop', 'cropRight', 'cropBottom']) {
    if (!Number.isFinite(next[key]) || next[key] < 0 || next[key] >= 1) throw new ValidationError(`Invalid overlay ${key}`);
  }
  if (next.cropLeft + next.cropRight >= 1 || next.cropTop + next.cropBottom >= 1) throw new ValidationError('Crop must leave part of the overlay visible');
  if (next.x + next.cropLeft * next.width < -0.5 || next.y + next.cropTop * next.height < -0.5) throw new ValidationError('Visible overlay position must not be negative');
  return next;
}

// Native FrameSink owns pixels and page lifetime inside the TMS shell. Node
// stores configuration only; "configured" is not a claim that a frame arrived.
export function createOverlayRenderer({ dataDir, initialSettings = DEFAULTS, initialFps = 30 } = {}) {
  const file = dataDir ? path.join(dataDir, 'overlay.json') : null;
  let settings = normalizeOverlay(initialSettings);
  try { if (file && fs.existsSync(file)) settings = normalizeOverlay(JSON.parse(fs.readFileSync(file, 'utf8'))); } catch { /* keep valid defaults */ }
  let running = true, targetFps = initialFps === 60 ? 60 : 30;
  const status = () => ({ ...settings, backend: 'native-framesink',
    state: running && settings.enabled ? 'configured' : 'off', error: null,
    requestedFps: targetFps, fps: null, sequence: null });
  return {
    status,
    async configure(patch) {
      const next = normalizeOverlay(patch, settings);
      if (file) {
        fs.mkdirSync(path.dirname(file), { recursive: true });
        fs.writeFileSync(file + '.tmp', JSON.stringify(next), { mode: 0o600 });
        fs.renameSync(file + '.tmp', file);
      }
      settings = next; running = true; return status();
    },
    async start() { running = true; return status(); },
    setFps(fps) { targetFps = fps === 60 ? 60 : 30; return status(); },
    stop() { running = false; },
  };
}

// Persist bottom-to-top order; the native GPU compositor receives this order.
export function createOverlayManager({ dataDir, initialFps = 30 } = {}) {
  const file = dataDir ? path.join(dataDir, 'overlays.json') : null;
  const layers = new Map();
  let starting = null;
  let targetFps = initialFps === 60 ? 60 : 30;
  let saved = null;
  try {
    if (file && fs.existsSync(file)) saved = JSON.parse(fs.readFileSync(file, 'utf8')).overlays;
    else if (dataDir && fs.existsSync(path.join(dataDir, 'overlay.json')))
      saved = [{ id: randomUUID(), ...normalizeOverlay(JSON.parse(fs.readFileSync(path.join(dataDir, 'overlay.json'), 'utf8'))) }];
  } catch { /* Leave the previous file intact if saved settings are invalid. */ }
  function insert(settings, id = randomUUID()) {
    if (layers.size >= 4) throw new ValidationError('At most four native browser overlays are supported');
    const renderer = createOverlayRenderer({ initialSettings: settings, initialFps: targetFps });
    layers.set(id, renderer); return id;
  }
  if (Array.isArray(saved)) {
    for (const entry of saved) {
      try { const { id, ...settings } = entry; insert(settings, typeof id === 'string' && id ? id : randomUUID()); } catch { /* Skip invalid layers. */ }
    }
  } else insert({ ...DEFAULTS, name: 'Overlay 1' });
  function persist() {
    if (!file) return;
    const overlays = [...layers].map(([id, renderer]) => {
      const state = renderer.status();
      return { id, ...Object.fromEntries(Object.keys(DEFAULTS).map(key => [key, state[key]])) };
    });
    fs.mkdirSync(path.dirname(file), { recursive: true });
    fs.writeFileSync(file + '.tmp', JSON.stringify({ version: 1, overlays }), { mode: 0o600 });
    fs.renameSync(file + '.tmp', file);
  }
  const status = () => ({ ...(layers.values().next().value?.status() ?? { ...DEFAULTS, state: 'off', sequence: 0, error: null, backend: 'native-framesink' }),
    overlays: [...layers].map(([id, renderer]) => ({ id, ...renderer.status() })) });
  function get(id) {
    const renderer = id ? layers.get(id) : layers.values().next().value;
    if (!renderer) throw new ValidationError('Overlay does not exist');
    return renderer;
  }
  return {
    status,
    setFps(fps) { targetFps = fps === 60 ? 60 : 30; for (const renderer of layers.values()) renderer.setFps(targetFps); return status(); },
    async configure(patch, id) {
      if (!layers.size && !id) insert({ ...DEFAULTS, name: 'Overlay 1' });
      const renderer = get(id);
      // Persist before waiting on a network page so concurrent edits are not
      // lost if another layer is created while this renderer is loading.
      const pending = renderer.configure(patch); persist(); await pending;
      return status();
    },
    async add(patch = {}) {
      const id = insert(normalizeOverlay({ name: `Overlay ${layers.size + 1}`, ...patch }));
      persist(); await layers.get(id).start(); return { ...status(), createdId: id };
    },
    remove(id) { const renderer = get(id); renderer.stop(); layers.delete(id); persist(); return status(); },
    reorder(id, direction) {
      get(id);
      if (!['up', 'down'].includes(direction)) throw new ValidationError('Direction must be up or down');
      const entries = [...layers], at = entries.findIndex(([key]) => key === id);
      const next = Math.max(0, Math.min(entries.length - 1, at + (direction === 'up' ? 1 : -1)));
      [entries[at], entries[next]] = [entries[next], entries[at]];
      layers.clear(); for (const [key, renderer] of entries) layers.set(key, renderer);
      persist(); return status();
    },
    async start() {
      if (starting) return starting;
      const pending = [...layers.values()]
        .filter(renderer => renderer.status().enabled && renderer.status().state !== 'configured')
        .map(renderer => renderer.start());
      starting = Promise.all(pending).then(status).finally(() => { starting = null; });
      return starting;
    },
    stop() { for (const renderer of layers.values()) renderer.stop(); },
  };
}
