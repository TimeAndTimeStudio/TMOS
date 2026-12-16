const clamp = (value, min, max) => Math.max(min, Math.min(max, value));
export function visibleRect(rect) {
  const left = rect.cropLeft ?? 0, top = rect.cropTop ?? 0;
  return { x: rect.x + rect.width * left, y: rect.y + rect.height * top,
    width: rect.width * (1 - left - (rect.cropRight ?? 0)), height: rect.height * (1 - top - (rect.cropBottom ?? 0)) };
}
export function constrainVisibleRect(rect, bounds) {
  const visible = visibleRect(rect);
  return { ...rect,
    x: Math.round(rect.x + clamp(visible.x, 0, Math.max(0, bounds.width - visible.width)) - visible.x),
    y: Math.round(rect.y + clamp(visible.y, 0, Math.max(0, bounds.height - visible.height)) - visible.y) };
}
export function cropRect(rect, dx, dy, handle) {
  const next = { ...rect, cropLeft: rect.cropLeft ?? 0, cropTop: rect.cropTop ?? 0, cropRight: rect.cropRight ?? 0, cropBottom: rect.cropBottom ?? 0 };
  if (handle.includes('w')) next.cropLeft = clamp(next.cropLeft + dx / rect.width, 0, 1 - next.cropRight - 16 / rect.width);
  if (handle.includes('e')) next.cropRight = clamp(next.cropRight - dx / rect.width, 0, 1 - next.cropLeft - 16 / rect.width);
  if (handle.includes('n')) next.cropTop = clamp(next.cropTop + dy / rect.height, 0, 1 - next.cropBottom - 16 / rect.height);
  if (handle.includes('s')) next.cropBottom = clamp(next.cropBottom - dy / rect.height, 0, 1 - next.cropTop - 16 / rect.height);
  return next;
}
export function transformRect(rect, dx, dy, handle, bounds, aspect = 0) {
  let { x, y, width, height } = rect;
  if (!handle) return { x: Math.round(clamp(x + dx, 0, Math.max(0, bounds.width - width))), y: Math.round(clamp(y + dy, 0, Math.max(0, bounds.height - height))), width, height };
  const left = handle.includes('w'), top = handle.includes('n');
  const right = x + width, bottom = y + height;
  width = clamp(width + (left ? -dx : dx), 32, left ? right : bounds.width - x);
  height = clamp(height + (top ? -dy : dy), 32, top ? bottom : bounds.height - y);
  if (aspect > 0) {
    const changeW = Math.abs(width - rect.width), changeH = Math.abs(height - rect.height) * aspect;
    if (changeW >= changeH) height = width / aspect; else width = height * aspect;
    const scale = Math.min(1, (left ? right : bounds.width - x) / width, (top ? bottom : bounds.height - y) / height);
    width *= scale; height *= scale;
  }
  if (left) x = right - width; if (top) y = bottom - height;
  return { x: Math.round(x), y: Math.round(y), width: Math.round(width), height: Math.round(height) };
}
export class LayerEditor {
  constructor({ element, frameSize, onCommit, aspect = 0, croppable = false }) {
    this.element = element; this.frameSize = frameSize; this.onCommit = onCommit; this.aspect = aspect; this.croppable = croppable;
    this.frame = document.getElementById('previewFrame'); this.rect = null; this.busy = false; this.dirty = false;
    for (const handle of ['nw','ne','sw','se']) {
      const grip = document.createElement('span'); grip.className = `layer-grip grip-${handle}`; grip.dataset.handle = handle; grip.setAttribute('aria-hidden','true'); element.append(grip);
    }
    element.addEventListener('pointerdown', (event) => this.begin(event));
    element.addEventListener('pointermove', (event) => this.move(event));
    element.addEventListener('pointerup', () => this.end());
    element.addEventListener('pointercancel', () => this.end());
    element.addEventListener('lostpointercapture', () => this.end());
    element.addEventListener('dragstart', (event) => event.preventDefault());
    element.addEventListener('keydown', (event) => {
      if (!this.rect || !['ArrowLeft','ArrowRight','ArrowUp','ArrowDown'].includes(event.key)) return;
      event.preventDefault(); const step = event.shiftKey ? 10 : 1;
      const dx = event.key === 'ArrowLeft' ? -step : event.key === 'ArrowRight' ? step : 0;
      const dy = event.key === 'ArrowUp' ? -step : event.key === 'ArrowDown' ? step : 0;
      this.rect = this.croppable ? constrainVisibleRect({ ...this.rect, x: this.rect.x + dx, y: this.rect.y + dy }, this.frameSize())
        : { ...this.rect, ...transformRect(this.rect, dx, dy, '', this.frameSize()) };
      this.paint(); this.commit();
    });
  }
  setRect(rect) {
    if (this.drag || this.busy || this.dirty) return;
    if (rect.originalWidth && rect.originalHeight) this.initialAspect = rect.originalWidth / rect.originalHeight;
    else if (!this.initialAspect) this.initialAspect = rect.width / rect.height;
    const bounds = this.frameSize();
    let width = rect.width, height = rect.height;
    if (this.aspect > 0) height = width / this.aspect;
    const scale = Math.min(1, bounds.width / width, bounds.height / height);
    width *= scale; height *= scale;
    this.rect = { x: rect.x, y: rect.y, width, height };
    if (this.croppable) {
      for (const key of ['cropLeft', 'cropTop', 'cropRight', 'cropBottom']) this.rect[key] = rect[key] ?? 0;
      this.rect = constrainVisibleRect(this.rect, bounds);
    } else {
      this.rect.x = clamp(rect.x, 0, Math.max(0, bounds.width - width));
      this.rect.y = clamp(rect.y, 0, Math.max(0, bounds.height - height));
    }
    this.paint();
  }
  paint() {
    if (!this.rect) return;
    const size = this.frameSize(), s = this.element.style, r = this.croppable ? visibleRect(this.rect) : this.rect;
    s.left = `${r.x / size.width * 100}%`; s.top = `${r.y / size.height * 100}%`; s.width = `${r.width / size.width * 100}%`; s.height = `${r.height / size.height * 100}%`;
    if (this.croppable) {
      const canvas = this.element.querySelector('canvas'), full = this.rect;
      // Native GPU overlays have editor geometry only, no duplicate bitmap.
      if (!canvas) return;
      canvas.style.width = `${full.width / r.width * 100}%`; canvas.style.height = `${full.height / r.height * 100}%`;
      canvas.style.left = `${-(full.cropLeft ?? 0) * full.width / r.width * 100}%`;
      canvas.style.top = `${-(full.cropTop ?? 0) * full.height / r.height * 100}%`;
    }
  }
  begin(event) {
    if (event.button !== 0 || !this.rect) return;
    event.preventDefault(); event.stopPropagation(); this.element.focus();
    const css = this.frame.getBoundingClientRect(), size = this.frameSize();
    this.drag = { x: event.clientX, y: event.clientY, rect: { ...this.rect }, handle: event.target.dataset.handle ?? '', crop: this.croppable && event.ctrlKey, scaleX: size.width / css.width, scaleY: size.height / css.height };
    this.element.classList.add('editing'); this.element.setPointerCapture(event.pointerId);
  }
  move(event) {
    const d = this.drag; if (!d) return;
    const dx = (event.clientX - d.x) * d.scaleX, dy = (event.clientY - d.y) * d.scaleY;
    if (d.crop && d.handle) this.rect = constrainVisibleRect(cropRect(d.rect, dx, dy, d.handle), this.frameSize());
    else if (this.croppable && d.handle) {
      const bounds = this.frameSize(), visible = visibleRect(d.rect);
      const visibleWidthRatio = 1 - d.rect.cropLeft - d.rect.cropRight;
      const visibleHeightRatio = 1 - d.rect.cropTop - d.rect.cropBottom;
      const aspect = (this.initialAspect || d.rect.width / d.rect.height) * visibleWidthRatio / visibleHeightRatio;
      const resized = transformRect(visible, dx, dy, d.handle, bounds, event.shiftKey ? aspect : 0);
      let width = d.rect.width * resized.width / visible.width;
      let height = d.rect.height * resized.height / visible.height;
      if (event.shiftKey) {
        const fit = Math.min(1, bounds.width / width, bounds.height / height);
        width *= fit; height *= fit;
      } else { width = Math.min(bounds.width, width); height = Math.min(bounds.height, height); }
      const x = d.handle.includes('w') ? visible.x + visible.width - width * visibleWidthRatio : visible.x;
      const y = d.handle.includes('n') ? visible.y + visible.height - height * visibleHeightRatio : visible.y;
      this.rect = constrainVisibleRect({ ...d.rect, width: Math.round(width), height: Math.round(height),
        x: x - d.rect.cropLeft * width, y: y - d.rect.cropTop * height }, bounds);
    } else if (this.croppable) {
      this.rect = constrainVisibleRect({ ...d.rect, x: d.rect.x + dx, y: d.rect.y + dy }, this.frameSize());
    } else this.rect = { ...d.rect, ...transformRect(d.rect, dx, dy, d.handle, this.frameSize(), event.shiftKey && d.handle ? this.aspect || this.initialAspect : this.aspect) };
    this.dirty = true; this.paint();
  }
  end() {
    if (!this.drag) return;
    this.drag = null; this.element.classList.remove('editing'); if (this.dirty) this.commit();
  }
  async commit() {
    if (this.busy || !this.rect) { this.dirty = true; return; }
    this.busy = true; this.dirty = false;
    try { await this.onCommit({ ...this.rect }); }
    finally { this.busy = false; if (this.dirty && !this.drag) this.commit(); }
  }
}
