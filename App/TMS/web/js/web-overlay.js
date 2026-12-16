import { LayerEditor } from './layer-editor.js';

// GPU preview already contains the overlays. HTML paints editor outlines only.
export class WebOverlay {
  constructor({ onError, frameSize }) {
    this.onError = onError; this.frameSize = frameSize; this.closed = false;
    this.nativeCaptureEnabled = false; this.nativeWindows = new Map();
    this.items = new Map(); this.selected = null;
    this.highlighted = null;
    this.host = document.getElementById('overlayLayers');
    this.list = document.getElementById('overlayList');
    this.url = document.getElementById('overlayUrl');
    this.name = document.getElementById('overlayName');
    this.enabled = document.getElementById('overlayEnabled');
    this.load = document.getElementById('overlayLoad');
    this.opacity = document.getElementById('overlay-opacity');
    this.controls = document.getElementById('overlayControls');
    this.outsideClick = event => {
      if (event.target.closest('.overlay-layer, .overlay-panel')) return;
      this.highlighted = null;
      for (const item of this.items.values()) item.layer.classList.remove('selected');
    };
    document.addEventListener('pointerdown', this.outsideClick, true);
    this.load.onclick = () => this.apply(true);
    this.enabled.onchange = () => this.apply(this.enabled.checked);
    this.opacity.onchange = () => this.apply(this.enabled.checked);
    this.name.onchange = () => this.apply(this.enabled.checked);
    document.getElementById('overlayAdd').onclick = () => this.addOverlay();
    document.getElementById('overlayRemove').onclick = () => this.action(async () => {
      if (!this.selected) return;
      this.update(await this.request(`/api/overlay/${encodeURIComponent(this.selected)}`, 'DELETE'));
    });
    for (const direction of ['up', 'down']) document.getElementById(`overlay-${direction}`).onclick = () => this.action(async () => {
      if (this.selected) this.update(await this.request('/api/overlay/reorder', 'POST', { id: this.selected, direction }));
    });
    document.getElementById('overlayResetCrop').onclick = () => this.action(async () => {
      const item = this.items.get(this.selected); if (!item) return;
      const rect = item.editor.rect ?? item.settings, bounds = this.frameSize();
      this.update(await this.request('/api/overlay', 'POST', { id: this.selected,
        x: Math.round(Math.max(0, Math.min(rect.x, bounds.width - rect.width))),
        y: Math.round(Math.max(0, Math.min(rect.y, bounds.height - rect.height))),
        cropLeft: 0, cropTop: 0, cropRight: 0, cropBottom: 0 }));
    });
    this.pump();
  }
  async addOverlay() {
    return this.action(async () => {
      const data = await this.request('/api/overlay/add', 'POST', {});
      this.update(data); this.select(data.createdId);
    });
  }
  nativeUrl(settings, slot) {
    const query = new URLSearchParams({
      layer: String(slot), url: settings.url, x: String(settings.x), y: String(settings.y),
      width: String(settings.width), height: String(settings.height),
      vw: String(settings.viewportWidth), vh: String(settings.viewportHeight),
      opacity: String(settings.opacity), fps: String(settings.requestedFps || 30),
      cl: String(settings.cropLeft || 0), ct: String(settings.cropTop || 0),
      cr: String(settings.cropRight || 0), cb: String(settings.cropBottom || 0),
    });
    return `${location.origin}/overlay-capture.html?${query}`;
  }
  syncNativeWindow(id, item, slot) {
    if (!this.nativeCaptureEnabled || !item.settings.enabled || !item.settings.url) {
      const old = this.nativeWindows.get(id);
      if (old && !old.closed) old.close();
      this.nativeWindows.delete(id);
      return;
    }
    const url = this.nativeUrl(item.settings, slot);
    let child = this.nativeWindows.get(id);
    if (!child || child.closed) {
      child = window.open(url, `tms-overlay-${id}`, `popup,width=${item.settings.viewportWidth},height=${item.settings.viewportHeight}`);
      if (!child) { this.onError('TMS could not open the native GPU overlay capture window.'); return; }
      this.nativeWindows.set(id, child);
      return;
    }
    try {
      child.postMessage({ type: 'tms-overlay-config', layer: slot, url: item.settings.url,
        x: item.settings.x, y: item.settings.y, width: item.settings.width,
        height: item.settings.height, opacity: item.settings.opacity,
        viewportWidth: item.settings.viewportWidth, viewportHeight: item.settings.viewportHeight,
        cropLeft: item.settings.cropLeft || 0, cropTop: item.settings.cropTop || 0,
        cropRight: item.settings.cropRight || 0, cropBottom: item.settings.cropBottom || 0,
        fps: item.settings.requestedFps || 30 }, location.origin);
    } catch { /* closed during an update */ }
  }
  syncNativeWindows() {
    if (!this.nativeCaptureEnabled) return;
    const active = new Set();
    let slot = 0;
    for (const [id, item] of this.items) {
      active.add(id);
      this.syncNativeWindow(id, item, slot++);
    }
    for (const [id, child] of this.nativeWindows) {
      if (!active.has(id)) { if (!child.closed) child.close(); this.nativeWindows.delete(id); }
    }
  }
  startNativeCapture() {
    this.nativeCaptureEnabled = true;
    this.syncNativeWindows();
  }
  stopNativeCapture() {
    this.nativeCaptureEnabled = false;
    for (const child of this.nativeWindows.values()) if (!child.closed) child.close();
    this.nativeWindows.clear();
  }
  async action(run) { try { await run(); } catch (error) { this.onError(error.message); } }
  async request(path = '/api/overlay', method = 'GET', body) {
    const response = await fetch(path, { method, cache: 'no-store', ...(body === undefined ? {} : { headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) }) });
    const data = await response.json();
    if (!response.ok) throw new Error(data.error?.message ?? 'Overlay request failed');
    return data;
  }
  create(settings) {
    const layer = document.createElement('div'); layer.className = 'scene-layer overlay-layer';
    layer.tabIndex = 0; layer.role = 'group'; layer.hidden = true;
    this.host.append(layer);
    const item = { layer, settings };
    item.editor = new LayerEditor({ element: layer, frameSize: this.frameSize, croppable: true, onCommit: async rect => {
      if (this.closed || this.items.get(settings.id) !== item) return;
      await this.action(async () => this.update(await this.request('/api/overlay', 'POST', { id: settings.id, ...rect })));
    } });
    layer.addEventListener('pointerdown', () => this.select(settings.id));
    layer.addEventListener('focus', () => this.select(settings.id));
    return item;
  }
  select(id, highlight = true) {
    if (!this.items.has(id)) id = this.items.keys().next().value ?? null;
    this.selected = id;
    this.highlighted = highlight ? id : null;
    for (const [key, item] of this.items) item.layer.classList.toggle('selected', key === this.highlighted);
    const item = this.items.get(id); this.controls.hidden = !item; this.enabled.disabled = !item;
    if (item) {
      this.url.value = item.settings.url; this.name.value = item.settings.name;
      this.opacity.value = item.settings.opacity; this.enabled.checked = item.settings.enabled;
    } else this.enabled.checked = false;
    this.renderList();
  }
  renderList() {
    const signature = JSON.stringify([...this.items].map(([id, item]) => [id, item.settings.name, item.settings.url, item.settings.enabled, id === this.selected]));
    if (signature === this.listSignature) return;
    this.listSignature = signature; this.list.replaceChildren();
    for (const [id, item] of [...this.items].reverse()) {
      const button = document.createElement('button'); button.type = 'button'; button.className = 'overlay-item';
      button.textContent = item.settings.name || item.settings.url || 'Web overlay';
      button.setAttribute('aria-pressed', String(id === this.selected));
      button.title = `${item.settings.enabled ? 'Shown' : 'Hidden'} · ${item.settings.url || 'No URL'}`;
      button.onclick = () => this.select(id); this.list.append(button);
    }
  }
  update(data) {
    if (this.closed) return;
    const settings = data.overlays ?? [], ids = new Set(settings.map(layer => layer.id));
    for (const [id, item] of this.items) if (!ids.has(id)) { item.layer.remove(); this.items.delete(id); }
    for (const s of settings) {
      let item = this.items.get(s.id);
      if (!item) { item = this.create(s); this.items.set(s.id, item); }
      item.settings = s;
      item.layer.setAttribute('aria-label', s.name || 'Web overlay');
      if (s.error && s.error !== item.lastError) this.onError(s.error);
      item.lastError = s.error;
      item.layer.hidden = !s.enabled || !this.nativeCaptureEnabled;
      item.editor.setRect(s);
    }
    const order = settings.map(layer => layer.id).join(',');
    if (order !== this.orderSignature) {
      this.orderSignature = order;
      const ordered = new Map();
      for (const s of settings) { const item = this.items.get(s.id); ordered.set(s.id, item); this.host.append(item.layer); }
      this.items = ordered;
    }
    if (!this.items.has(this.selected)) this.select(null, false); else this.renderList();
    this.syncNativeWindows();
  }
  async apply(enabled) {
    const id = this.selected; if (!id) return;
    this.load.disabled = true;
    if (enabled && this.nativeCaptureEnabled) {
      const item = this.items.get(id);
      const settings = { ...item.settings, url: this.url.value, enabled: true,
        name: this.name.value, opacity: Number(this.opacity.value) };
      const slot = [...this.items.keys()].indexOf(id);
      this.syncNativeWindow(id, { ...item, settings }, Math.max(0, slot));
    }
    await this.action(async () => this.update(await this.request('/api/overlay', 'POST', {
      id, name: this.name.value, url: this.url.value, enabled, opacity: Number(this.opacity.value),
    })));
    this.load.disabled = false;
  }
  async pump() {
    if (this.closed) return;
    try {
      this.update(await this.request());
    } catch { /* Retry local HTTP errors without stopping other renderers. */ }
    if (!this.closed) this.timer = setTimeout(() => this.pump(), 500);
  }
  close() {
    this.closed = true; clearTimeout(this.timer);
    this.stopNativeCapture();
    document.removeEventListener('pointerdown', this.outsideClick, true);
    for (const item of this.items.values()) item.layer.remove();
    this.items.clear();
  }
}
