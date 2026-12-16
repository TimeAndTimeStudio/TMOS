import { sessionId as audioWindowId } from './window-session.js';
// Owner: Time And Time Studio
// Date: 2026-10-11 22:00 +0700
//
// Canvas video and ffplay audio player for TMA with media pipelines disabled.
// - Custom seek bar remains draggable during playback.
// - Video controls scale with the video dimensions.
// - Audio can seek while playing.
// - Images support zoom and pan.

// ---------- utils ----------

function fmtTime(s) {
  if (!Number.isFinite(s) || s < 0) s = 0;
  const m = Math.floor(s / 60);
  const sec = Math.floor(s % 60);
  return `${m}:${String(sec).padStart(2, '0')}`;
}

function rgb24ToRgba(src) {
  const pixels = src.length / 3;
  const dst = new Uint8ClampedArray(pixels * 4);
  for (let i = 0, j = 0; i < src.length; i += 3, j += 4) {
    dst[j] = src[i];
    dst[j + 1] = src[i + 1];
    dst[j + 2] = src[i + 2];
    dst[j + 3] = 255;
  }
  return dst;
}

async function ffplayPost(action, body) {
  const res = await fetch(`/api/fs/audio/${action}`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ ...body, windowId: audioWindowId }),
  });
  if (!res.ok) throw new Error(`HTTP ${res.status}`);
  return res.json();
}

function makeTrackId() {
  return crypto.randomUUID();
}

function stopAudioTrackOnPageClose(id) {
  const body = new Blob([JSON.stringify({ id })], { type: 'application/json' });
  if (!navigator.sendBeacon('/api/fs/audio/stop', body)) {
    fetch('/api/fs/audio/stop', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ id }),
      keepalive: true,
    }).catch(() => {});
  }
}

// ---------- custom seek bar ----------

function createSeekBar(onSeek, onSeekStart, onSeekEnd) {
  const bar = document.createElement('div');
  bar.className = 'seekbar';

  const track = document.createElement('div');
  track.className = 'seekbar-track';
  bar.appendChild(track);

  const fill = document.createElement('div');
  fill.className = 'seekbar-fill';
  track.appendChild(fill);

  const thumb = document.createElement('div');
  thumb.className = 'seekbar-thumb';
  track.appendChild(thumb);

  let dragging = false;
  let duration = 0;
  let current = 0;

  function ratioFromEvent(ev) {
    const rect = track.getBoundingClientRect();
    const x = Math.min(Math.max(ev.clientX - rect.left, 0), rect.width);
    return rect.width > 0 ? x / rect.width : 0;
  }

  function render() {
    const pct = duration > 0 ? Math.min(current / duration, 1) : 0;
    fill.style.width = `${pct * 100}%`;
    thumb.style.left = `${pct * 100}%`;
  }

  track.addEventListener('pointerdown', (ev) => {
    if (!duration) return;
    ev.preventDefault();
    dragging = true;
    track.setPointerCapture(ev.pointerId);
    onSeekStart?.();
    current = ratioFromEvent(ev) * duration;
    render();
    onSeek(current, true);
  });

  track.addEventListener('pointermove', (ev) => {
    if (!dragging || !duration) return;
    current = ratioFromEvent(ev) * duration;
    render();
    onSeek(current, true);
  });

  track.addEventListener('pointerup', (ev) => {
    if (!dragging) return;
    dragging = false;
    track.releasePointerCapture(ev.pointerId);
    current = ratioFromEvent(ev) * duration;
    render();
    onSeek(current, false);
    onSeekEnd?.(current);
  });

  return {
    el: bar,
    setDuration(d) { duration = d; render(); },
    setCurrent(t) { if (!dragging) { current = t; render(); } },
    isDragging() { return dragging; },
  };
}

// ---------- image zoom/pan ----------

export function createZoomableImage(src, alt = '') {
  const container = document.createElement('div');
  container.className = 'zoom-container';
  const wrap = document.createElement('div');
  wrap.className = 'zoom-wrap';

  const imageArea = document.createElement('div');
  imageArea.className = 'zoom-image-area';

  const frame = document.createElement('div');
  frame.className = 'zoom-image-frame';

  const img = document.createElement('img');
  img.className = 'zoom-img';
  img.alt = alt;
  img.decoding = 'async';
  img.fetchPriority = 'low';
  img.src = src;
  frame.appendChild(img);
  imageArea.appendChild(frame);
  wrap.appendChild(imageArea);
  container.appendChild(wrap);

  const bar = document.createElement('div');
  bar.className = 'zoom-bar';
  container.appendChild(bar);

  let scale = 1;
  let tx = 0;
  let ty = 0;
  let panning = false;
  let px = 0;
  let py = 0;

  function apply() {
    frame.style.transform = `translate(${tx}px, ${ty}px) scale(${scale})`;
    wrap.classList.toggle('is-zoomed', scale !== 1);
  }

  const btnOut = document.createElement('button');
  btnOut.className = 'btn btn-small';
  btnOut.type = 'button';
  btnOut.textContent = '−';
  btnOut.addEventListener('click', () => { scale = Math.max(0.25, scale / 1.25); apply(); });

  const btnReset = document.createElement('button');
  btnReset.className = 'btn btn-small';
  btnReset.type = 'button';
  btnReset.textContent = '100%';
  btnReset.addEventListener('click', () => { scale = 1; tx = 0; ty = 0; apply(); });

  const btnIn = document.createElement('button');
  btnIn.className = 'btn btn-small';
  btnIn.type = 'button';
  btnIn.textContent = '+';
  btnIn.addEventListener('click', () => { scale = Math.min(8, scale * 1.25); apply(); });

  const label = document.createElement('span');
  label.className = 'zoom-label';
  label.textContent = '100%';

  function updateLabel() { label.textContent = `${Math.round(scale * 100)}%`; }

  const origIn = btnIn.onclick;
  btnIn.addEventListener('click', updateLabel);
  btnOut.addEventListener('click', updateLabel);
  btnReset.addEventListener('click', updateLabel);

  bar.append(btnOut, btnReset, btnIn, label);

  wrap.addEventListener('wheel', (ev) => {
    ev.preventDefault();
    let deltaY = ev.deltaY;
    if (ev.deltaMode === WheelEvent.DOM_DELTA_LINE) deltaY *= 16;
    else if (ev.deltaMode === WheelEvent.DOM_DELTA_PAGE) deltaY *= Math.max(wrap.clientHeight, 1);
    scale = Math.min(8, Math.max(0.25, scale * Math.exp(-deltaY * 0.001)));
    apply();
    updateLabel();
  }, { passive: false });

  img.addEventListener('pointerdown', (ev) => {
    panning = true;
    px = ev.clientX - tx;
    py = ev.clientY - ty;
    img.setPointerCapture(ev.pointerId);
    img.style.cursor = 'grabbing';
  });

  img.addEventListener('pointermove', (ev) => {
    if (!panning) return;
    tx = ev.clientX - px;
    ty = ev.clientY - py;
    apply();
  });

  img.addEventListener('pointerup', (ev) => {
    panning = false;
    img.releasePointerCapture(ev.pointerId);
    img.style.cursor = 'grab';
  });

  container._destroy = () => {};
  return container;
}

// ---------- video player (overlay controls) ----------

export function createVideoPlayer(filePath, { width = 640, fps = 24, fitPreview = false } = {}) {
  const wrap = document.createElement('div');
  wrap.className = 'cvp';
  const trackId = makeTrackId();

  const stage = document.createElement('div');
  stage.className = 'cvp-stage';
  if (fitPreview) wrap.dataset.fitPreview = 'true';
  wrap.appendChild(stage);

  const canvas = document.createElement('canvas');
  canvas.className = 'cvp-canvas';
  stage.appendChild(canvas);

  // overlay controls
  const overlay = document.createElement('div');
  overlay.className = 'cvp-overlay';
  stage.appendChild(overlay);

  const playBtn = document.createElement('button');
  playBtn.className = 'cvp-btn';
  playBtn.type = 'button';
  playBtn.innerHTML = '<svg width="18" height="18" viewBox="0 0 16 16"><path d="M4 2.5v11l9-5.5z" fill="currentColor"/></svg>';
  overlay.appendChild(playBtn);

  const timeLabel = document.createElement('span');
  timeLabel.className = 'cvp-time';
  timeLabel.textContent = '0:00 / 0:00';
  overlay.appendChild(timeLabel);

  const seek = createSeekBar(
    (t) => { /* live update while dragging */ },
    () => { /* seek start */ },
    (t) => {
      if (playing) startStream(t);
      else { startTime = t; playedSec = 0; updateTime(); }
    },
  );
  seek.el.classList.add('cvp-seek');
  seek.el.setAttribute('aria-label', 'Video position');
  if (fitPreview) stage.appendChild(seek.el);
  else overlay.appendChild(seek.el);

  const ctx = canvas.getContext('2d');
  let frameW = 0;
  let frameH = 0;
  let totalDur = 0;
  let playing = false;
  let abort = null;
  let startTime = 0;
  let playedSec = 0;
  let rafId = 0;
  let timeRafId = 0;
  let hideTimer = 0;

  function fitCanvas() {
    if (!frameW || !frameH) return;
    if (fitPreview) {
      canvas.style.width = '100%';
      canvas.style.height = '100%';
      return;
    }
    const bounds = stage.getBoundingClientRect();
    if (!bounds.width || !bounds.height) return;
    const scale = Math.min(bounds.width / frameW, bounds.height / frameH);
    canvas.style.width = `${Math.max(1, frameW * scale)}px`;
    canvas.style.height = `${Math.max(1, frameH * scale)}px`;
  }

  function fitPreviewStage() {
    if (!fitPreview || destroyed || !frameW || !frameH) return;
    const panel = wrap.closest('.preview');
    const body = wrap.closest('.preview-body');
    if (!panel || !body) return;
    const ratio = frameW / frameH;
    const sidebar = panel.closest('.sidebar');
    const sideRect = sidebar?.getBoundingClientRect();
    const panelRect = panel.getBoundingClientRect();
    const paddingBottom = Number.parseFloat(sidebar ? getComputedStyle(sidebar).paddingBottom : '0') || 0;
    const remaining = sidebar && sideRect
      ? sidebar.clientHeight - (panelRect.top - sideRect.top) - paddingBottom - 4
      : window.innerHeight * 0.6;
    const head = panel.querySelector('.preview-head');
    const overhead = (head?.offsetHeight ?? 40) + 17;
    const maxHeight = Math.max(1, remaining - overhead);
    const availableWidth = Math.max(1, body.clientWidth - 16);
    const height = Math.min(maxHeight, availableWidth / ratio);
    const width = height * ratio;
    stage.style.width = `${width}px`;
    stage.style.height = `${height}px`;
    stage.style.aspectRatio = `${frameW} / ${frameH}`;
    panel.classList.add('preview-video-active');
    panel.style.height = `${Math.ceil(height + overhead)}px`;
    fitCanvas();
  }

  const resizeObserver = new ResizeObserver(() => {
    if (fitPreview) fitPreviewStage();
    fitCanvas();
  });
  resizeObserver.observe(stage);
  const onViewportResize = () => fitPreviewStage();
  window.addEventListener('resize', onViewportResize);

  const PLAY_ICON = '<svg width="18" height="18" viewBox="0 0 16 16"><path d="M4 2.5v11l9-5.5z" fill="currentColor"/></svg>';
  const PAUSE_ICON = '<svg width="18" height="18" viewBox="0 0 16 16"><rect x="3" y="2" width="3.5" height="12" fill="currentColor"/><rect x="9.5" y="2" width="3.5" height="12" fill="currentColor"/></svg>';

  function togglePlay() {
    if (playing) {
      playing = false;
      stopStream();
      ffplayPost('stop', { id: trackId }).catch(() => {});
      playBtn.innerHTML = PLAY_ICON;
    } else {
      playing = true;
      playBtn.innerHTML = PAUSE_ICON;
      startStream(startTime + playedSec);
    }
    showOverlay();
  }

  playBtn.addEventListener('click', (ev) => {
    ev.stopPropagation();
    togglePlay();
  });

  function updateTime() {
    const cur = startTime + playedSec;
    timeLabel.textContent = `${fmtTime(cur)} / ${fmtTime(totalDur)}`;
    seek.setDuration(totalDur);
    seek.setCurrent(cur);
  }

  function setControlsVisible(visible) {
    overlay.classList.toggle('is-visible', visible);
    seek.el.classList.toggle('is-visible', visible);
  }

  function showOverlay() {
    setControlsVisible(true);
    clearTimeout(hideTimer);
    if (playing) hideTimer = setTimeout(() => setControlsVisible(false), 2500);
  }

  stage.addEventListener('pointermove', showOverlay);
  stage.addEventListener('pointerenter', showOverlay);
  stage.addEventListener('click', (ev) => {
    // Clicking the canvas or stage, outside the overlay controls, toggles playback.
    if (ev.target === canvas || ev.target === stage) togglePlay();
  });

  function startTimeTicker() {
    const t0 = performance.now();
    const p0 = playedSec;
    function tick() {
      if (!playing || seek.isDragging()) return;
      playedSec = p0 + (performance.now() - t0) / 1000;
      updateTime();
      timeRafId = requestAnimationFrame(tick);
    }
    timeRafId = requestAnimationFrame(tick);
  }

  function stopStream() {
    if (abort) { abort.abort(); abort = null; }
    if (rafId) { cancelAnimationFrame(rafId); rafId = 0; }
    if (timeRafId) { cancelAnimationFrame(timeRafId); timeRafId = 0; }
    clearTimeout(hideTimer);
  }

  async function startStream(fromSec) {
    stopStream();
    startTime = fromSec;
    playedSec = 0;
    abort = new AbortController();

    ffplayPost('play', { path: filePath, start: fromSec, id: trackId }).catch((err) => {
      console.error('ffplay error:', err);
    });
    startTimeTicker();

    const q = new URLSearchParams({
      path: filePath,
      w: String(width),
      fps: String(fps),
      start: String(fromSec),
    });

    try {
      const res = await fetch(`/api/fs/video/stream?${q}`, { signal: abort.signal });
      if (!res.ok) throw new Error(`HTTP ${res.status}`);

      frameW = Number(res.headers.get('X-Video-Width')) || width;
      frameH = Number(res.headers.get('X-Video-Height')) || Math.round((width * 9) / 16);
      totalDur = Number(res.headers.get('X-Video-Duration')) || 0;

      canvas.width = frameW;
      canvas.height = frameH;
      fitPreviewStage();
      fitCanvas();
      updateTime();

      const frameSize = frameW * frameH * 3;
      const reader = res.body.getReader();
      let buf = new Uint8Array(0);
      const frameInterval = 1000 / fps;
      let pending = false;

      while (playing) {
        const { done, value } = await reader.read();
        if (done) break;
        if (value) {
          const merged = new Uint8Array(buf.length + value.length);
          merged.set(buf);
          merged.set(value, buf.length);
          buf = merged;
        }
        while (buf.length >= frameSize) {
          const frame = buf.subarray(0, frameSize);
          buf = buf.subarray(frameSize);
          if (pending) continue;
          pending = true;
          const now = performance.now();
          rafId = requestAnimationFrame(() => {
            const rgba = rgb24ToRgba(frame);
            ctx.putImageData(new ImageData(rgba, frameW, frameH), 0, 0);
            pending = false;
          });
          const elapsed = performance.now() - now;
          if (elapsed < frameInterval) {
            await new Promise((r) => setTimeout(r, frameInterval - elapsed));
          }
        }
      }
      if (playing) {
        playing = false;
        playBtn.innerHTML = PLAY_ICON;
        stopStream();
        ffplayPost('stop', { id: trackId }).catch(() => {});
      }
    } catch (err) {
      if (err.name !== 'AbortError') console.error('video stream error:', err);
    }
  }

  // thumbnail
  (async () => {
    try {
      const res = await fetch(`/api/fs/video/stream?${new URLSearchParams({ path: filePath, w: String(width), fps: '1', start: '0', duration: '1' })}`);
      if (!res.ok) return;
      frameW = Number(res.headers.get('X-Video-Width')) || width;
      frameH = Number(res.headers.get('X-Video-Height')) || Math.round((width * 9) / 16);
      totalDur = Number(res.headers.get('X-Video-Duration')) || 0;
      canvas.width = frameW;
      canvas.height = frameH;
      fitPreviewStage();
      fitCanvas();
      const frameSize = frameW * frameH * 3;
      const reader = res.body.getReader();
      let buf = new Uint8Array(0);
      while (buf.length < frameSize) {
        const { done, value } = await reader.read();
        if (done) break;
        if (value) {
          const merged = new Uint8Array(buf.length + value.length);
          merged.set(buf);
          merged.set(value, buf.length);
          buf = merged;
        }
      }
      if (buf.length >= frameSize) {
        const frame = buf.subarray(0, frameSize);
        const rgba = rgb24ToRgba(frame);
        ctx.putImageData(new ImageData(rgba, frameW, frameH), 0, 0);
      }
      updateTime();
    } catch { /* ignore */ }
  })();

  showOverlay();

  let destroyed = false;
  wrap._destroy = () => {
    if (destroyed) return;
    destroyed = true;
    playing = false;
    resizeObserver.disconnect();
    window.removeEventListener('resize', onViewportResize);
    stopStream();
    stopAudioTrackOnPageClose(trackId);
  };
  return wrap;
}

// ---------- audio player (new layout) ----------

export function createAudioPlayer(filePath) {
  const wrap = document.createElement('div');
  wrap.className = 'cap';
  const trackId = makeTrackId();

  // art / icon area
  const art = document.createElement('div');
  art.className = 'cap-art';
  art.innerHTML = '<svg width="64" height="64" viewBox="0 0 16 16"><path d="M6 12.5V4l7-1.5v8.5" fill="none" stroke="currentColor" stroke-width="1" stroke-linejoin="miter"/><rect x="3" y="11" width="3" height="3" fill="none" stroke="currentColor" stroke-width="1"/><rect x="10" y="9.5" width="3" height="3" fill="none" stroke="currentColor" stroke-width="1"/></svg>';
  wrap.appendChild(art);

  const controls = document.createElement('div');
  controls.className = 'cap-controls';
  wrap.appendChild(controls);

  const seek = createSeekBar(
    (t, dragging) => {
      // Preview the selected time throughout the drag, not only on release.
      startTime = t;
      playedSec = 0;
      updateTime();
      if (playing) queueSeek(t, !dragging);
    },
    () => { stopTick(); },
    (t) => {
      updateTime();
      if (playing) {
        // Dragging suspends the RAF loop; explicitly restart it on release.
        startTick();
      }
    },
  );
  controls.appendChild(seek.el);

  const row = document.createElement('div');
  row.className = 'cap-row';
  controls.appendChild(row);

  const playBtn = document.createElement('button');
  playBtn.className = 'cap-play';
  playBtn.type = 'button';
  playBtn.innerHTML = '<svg width="22" height="22" viewBox="0 0 16 16"><path d="M4 2.5v11l9-5.5z" fill="currentColor"/></svg>';
  row.appendChild(playBtn);

  const timeLabel = document.createElement('span');
  timeLabel.className = 'cap-time';
  timeLabel.textContent = '0:00 / 0:00';
  row.appendChild(timeLabel);

  let playing = false;
  let startTime = 0;
  let playedSec = 0;
  let totalDur = 0;
  let tickRafId = 0;
  let tickBaseWall = 0;
  let tickBasePlayed = 0;
  let destroyed = false;
  let audioRequests = Promise.resolve();
  let seekPending = null;
  let seekTimer = null;
  let seekInFlight = false;
  let lastSeekSent = -Infinity;

  // Keep play/stop ordered, including a pause while a live seek is in flight.
  function sendAudio(action, body) {
    const request = audioRequests.catch(() => {}).then(() => {
      if (destroyed && action === 'play') return;
      return ffplayPost(action, body);
    });
    audioRequests = request;
    return request;
  }

  function cancelPendingSeek() {
    seekPending = null;
    if (seekTimer !== null) clearTimeout(seekTimer);
    seekTimer = null;
  }

  function queueSeek(time, final) {
    seekPending = { time, final };
    flushSeek();
  }

  function flushSeek() {
    if (seekTimer !== null) clearTimeout(seekTimer);
    seekTimer = null;
    if (!seekPending || seekInFlight || !playing || destroyed) return;
    // ffplay seeks by restarting: coalesce pointer events to at most 10/s,
    // with one request in flight and only the newest target waiting.
    const delay = seekPending.final ? 0 : 100 - (performance.now() - lastSeekSent);
    if (delay > 0) {
      seekTimer = setTimeout(flushSeek, delay);
      return;
    }
    const { time } = seekPending;
    seekPending = null;
    seekInFlight = true;
    lastSeekSent = performance.now();
    sendAudio('play', { path: filePath, start: time, id: trackId })
      .catch((err) => console.error('ffplay seek error:', err))
      .finally(() => { seekInFlight = false; flushSeek(); });
  }

  function updateTime() {
    const cur = startTime + playedSec;
    timeLabel.textContent = `${fmtTime(cur)} / ${fmtTime(Math.round(totalDur))}`;
    seek.setDuration(totalDur);
    seek.setCurrent(cur);
  }

  function updateTickerBase() {
    tickBaseWall = performance.now();
    tickBasePlayed = playedSec;
  }

  function stopTick() {
    if (tickRafId) { cancelAnimationFrame(tickRafId); tickRafId = 0; }
  }

  function startTick() {
    stopTick();
    updateTickerBase();
    function tick() {
      if (!playing || seek.isDragging()) return;
      playedSec = tickBasePlayed + (performance.now() - tickBaseWall) / 1000;
      if (totalDur > 0 && startTime + playedSec >= totalDur) {
        playing = false;
        cancelPendingSeek();
        startTime = 0;
        playedSec = 0;
        playBtn.innerHTML = '<svg width="22" height="22" viewBox="0 0 16 16"><path d="M4 2.5v11l9-5.5z" fill="currentColor"/></svg>';
        updateTime();
        return;
      }
      updateTime();
      tickRafId = requestAnimationFrame(tick);
    }
    tickRafId = requestAnimationFrame(tick);
  }

  // duration probe
  (async () => {
    try {
      const res = await fetch(`/api/fs/audio/stream?${new URLSearchParams({ path: filePath, start: '0', duration: '0.01' })}`);
      totalDur = Number(res.headers.get('X-Audio-Duration')) || 0;
      res.body?.cancel().catch(() => {});
      updateTime();
    } catch { /* ignore */ }
  })();

  playBtn.addEventListener('click', async () => {
    if (playing) {
      playing = false;
      stopTick();
      cancelPendingSeek();
      sendAudio('stop', { id: trackId }).catch(() => {});
      playBtn.innerHTML = '<svg width="22" height="22" viewBox="0 0 16 16"><path d="M4 2.5v11l9-5.5z" fill="currentColor"/></svg>';
    } else {
      try {
        await sendAudio('play', { path: filePath, start: startTime + playedSec, id: trackId });
        if (destroyed) return;
        playing = true;
        playBtn.innerHTML = '<svg width="22" height="22" viewBox="0 0 16 16"><rect x="3" y="2" width="3.5" height="12" fill="currentColor"/><rect x="9.5" y="2" width="3.5" height="12" fill="currentColor"/></svg>';
        startTick();
      } catch (err) {
        console.error('ffplay error:', err);
      }
    }
  });

  // Stop playback when the window closes.
  wrap._destroy = () => {
    if (destroyed) return;
    destroyed = true;
    playing = false;
    stopTick();
    cancelPendingSeek();
    stopAudioTrackOnPageClose(trackId);
    // A request already sent may complete after the first stop.
    audioRequests.then(() => stopAudioTrackOnPageClose(trackId),
                       () => stopAudioTrackOnPageClose(trackId));
  };
  return wrap;
}
