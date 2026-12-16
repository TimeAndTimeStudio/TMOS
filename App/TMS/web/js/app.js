// TMS — Time Mini Stream
//
// HTTP carries controls/status only. The native engine composites GPU frames
// for the below-editor preview bridge and TMOS FFmpeg publishing.

import { initDropdowns } from './custom-select.js';
import { AndroidScene } from './android-scene.js';
import { audioLevelPercent } from './audio-meter.js';
import { isStreamActive, streamView } from './stream-status.js';

// Preserve existing gate settings; the displayed audio meter uses dBFS.
const METER_SCALE = 260;

const el = {
  sceneSelect: document.getElementById('sceneSelect'),
  overview: document.getElementById('streamOverview'),
  nearVoice: document.getElementById('nearVoice'),
  nearVoiceValue: document.getElementById('nearVoiceValue'),
  statePill: document.getElementById('statePill'),
  previewFrame: document.getElementById('previewFrame'),
  preview: document.getElementById('preview'),
  captureBtn: document.getElementById('captureBtn'),
  displaySelect: document.getElementById('displaySelect'),
  displayRefresh: document.getElementById('displayRefresh'),
  recordBtn: document.getElementById('recordBtn'),
  recordTime: document.getElementById('recordTime'),
  recordMeta: document.getElementById('recordMeta'),
  recordingsList: document.getElementById('recordingsList'),
  recordingsEmpty: document.getElementById('recordingsEmpty'),
  recordingsRefresh: document.getElementById('recordingsRefresh'),
  screenControls: document.getElementById('screenControls'),
  captureMeta: document.getElementById('captureMeta'),
  systemVolume: document.getElementById('systemVolume'),
  systemVolumeValue: document.getElementById('systemVolumeValue'),
  desktopMeter: document.getElementById('desktopMeter'),
  desktopMeterTrack: document.getElementById('desktopMeterTrack'),
  desktopLevel: document.getElementById('desktopLevel'),
  micMeta: document.getElementById('micMeta'),
  rtmpInput: document.getElementById('rtmpInput'),
  saveBtn: document.getElementById('saveBtn'),
  qualitySelect: document.getElementById('qualitySelect'),
  micBtn: document.getElementById('micBtn'),
  micSelect: document.getElementById('micSelect'),
  micVolume: document.getElementById('micVolume'),
  micMeter: document.getElementById('micMeter'),
  gainValue: document.getElementById('gainValue'),
  gateLevel: document.getElementById('gateLevel'),
  gateValue: document.getElementById('gateValue'),
  nsToggle: document.getElementById('nsToggle'),
  micLevel: document.getElementById('micLevel'),
  meterTrack: document.getElementById('meterTrack'),
  gateMarker: document.getElementById('gateMarker'),
  gateState: document.getElementById('gateState'),
  calibrateBtn: document.getElementById('calibrateBtn'),
  startBtn: document.getElementById('startBtn'),
  notice: document.getElementById('notice'),
  statState: document.getElementById('statState'),
  statUptime: document.getElementById('statUptime'),
  statFps: document.getElementById('statFps'),
  statKbps: document.getElementById('statKbps'),
  statFrames: document.getElementById('statFrames'),
  statDropped: document.getElementById('statDropped'),
  statTarget: document.getElementById('statTarget'),
  statEncoder: document.getElementById('statEncoder'),
};

const state = {
  presets: {},
  quality: '1080p60',
  rtmp: '',
  micVolume: 1.5,
  gate: 0,
  calibrating: false,
  nearVoice: 40,
  noiseSuppression: true,
  encoder: null,
  capture: { active: false, starting: false, hasFrame: false, inputFps: 0, compositedFps: 0, previewFps: 0, previewConnected: false, displays: [] },
  audio: {
    systemVolume: (() => {
      const saved = Number(localStorage.getItem('tms.systemVolume') ?? 1);
      return Number.isFinite(saved) ? Math.max(0, Math.min(2, saved)) : 1;
    })(),
  },
  micUpdating: false,
  mic: {
    enabled: false,
    stream: null,
      rms: 0,
    node: null,
  },
  streaming: false,
  qualityUpdating: false,
  sawError: false,
  recording: { state: 'idle', elapsedMs: 0, error: null, warning: null, file: null, audio: true },
  recordings: [],
  ctx: null,
};

/* --- small helpers ---------------------------------------------------------- */

function notice(text, kind = '') {
  el.notice.textContent = text ?? '';
  el.notice.className = `notice ${kind}`.trim();
}

let webOverlay = null;
let webOverlayLoading = null;
let overlayPageClosing = false;
async function ensureWebOverlay() {
  if (overlayPageClosing) throw new Error('Overlay page is closing');
  if (webOverlay) return webOverlay;
  if (!webOverlayLoading) {
    webOverlayLoading = import('./web-overlay.js').then(({ WebOverlay }) => {
      if (overlayPageClosing) throw new Error('Overlay page is closing');
      webOverlay = new WebOverlay({ onError: (message) => notice(message, 'err'), frameSize: preset });
      if (state.capture.active || state.capture.starting || androidScene?.captureActive)
        webOverlay.startNativeCapture();
      return webOverlay;
    }).finally(() => { webOverlayLoading = null; });
  }
  return webOverlayLoading;
}

function setState(pillState, label) {
  el.overview.hidden = !isStreamActive(pillState);
  if (!isStreamActive(pillState)) {
    for (const key of ['statUptime','statFps','statKbps','statFrames','statDropped','statTarget']) el[key].textContent = '—';
  }
  el.statePill.dataset.state = pillState;
  el.statePill.textContent = label ?? pillState.toUpperCase();
  updateStartButton();
}

function updateGateLabel() {
  el.gateValue.textContent = state.gate > 0 ? `${state.gate}%` : 'Off';
  el.gateMarker.hidden = state.gate <= 0;
  el.gateMarker.style.left = `${Math.min(99, audioLevelPercent(state.gate / METER_SCALE))}%`;
}

function updateSensitivityLabel() {
  const percentage = Math.round(state.micVolume * 100);
  const db = state.micVolume > 0 ? 20 * Math.log10(state.micVolume) : -Infinity;
  el.gainValue.textContent = `${percentage}%`;
  el.gainValue.title = Number.isFinite(db) ? `${db >= 0 ? '+' : ''}${db.toFixed(1)} dB` : 'Muted';
  el.micVolume.setAttribute('aria-valuetext', `${percentage} percent`);
}

function updateSystemVolume() {
  const percentage = Math.round(state.audio.systemVolume * 100);
  el.systemVolume.value = String(percentage);
  el.systemVolumeValue.textContent = `${percentage}%`;
  localStorage.setItem('tms.systemVolume', String(state.audio.systemVolume));
}

function updateGateState(open) {
  el.gateState.textContent = !state.mic.enabled ? 'Microphone off'
    : state.noiseSuppression ? (open ? 'Speech detected' : 'Noise suppressed')
    : state.gate <= 0 ? 'Gate off' : open ? 'Gate open' : 'Gate closed';
}

function preset() {
  return state.presets[state.quality] ?? { width: 1920, height: 1080, fps: 60, bitrateKbps: 4500 };
}

async function api(path, { method = 'GET', body } = {}) {
  const res = await fetch(path, {
    method,
    headers: body === undefined ? undefined : { 'Content-Type': 'application/json' },
    body: body === undefined ? undefined : JSON.stringify(body),
  });
  let payload = null;
  try {
    payload = await res.json();
  } catch {
    payload = null;
  }
  if (!res.ok) {
    const message = payload?.error?.message ?? `${method} ${path} failed (${res.status})`;
    const error = new Error(message);
    error.code = payload?.error?.code ?? null;
    throw error;
  }
  return payload;
}

function formatUptime(ms) {
  if (!Number.isFinite(ms) || ms < 0) return '—';
  const total = Math.floor(ms / 1000);
  const h = Math.floor(total / 3600);
  const m = Math.floor((total % 3600) / 60);
  const s = total % 60;
  const mm = String(m).padStart(2, '0');
  const ss = String(s).padStart(2, '0');
  return h > 0 ? `${h}:${mm}:${ss}` : `${mm}:${ss}`;
}

function formatBytes(bytes) {
  const size = Number(bytes);
  if (!Number.isFinite(size) || size <= 0) return '—';
  if (size < 1024 * 1024) return `${Math.max(1, Math.round(size / 1024))} KB`;
  if (size < 1024 * 1024 * 1024) return `${(size / 1024 / 1024).toFixed(1)} MB`;
  return `${(size / 1024 / 1024 / 1024).toFixed(2)} GB`;
}

function sendGateToMic() { /* The Node audio service receives settings through /api/config. */ }

function updateStartButton() {
  const recordingBusy = isRecordingActive();
  const canStart =
    !state.streaming && !recordingBusy && hasVideoSource() && state.rtmp.trim() !== '';
  el.startBtn.disabled = state.qualityUpdating || recordingBusy || (!state.streaming && !canStart);
  el.startBtn.textContent = state.streaming ? 'Stop stream' : 'Start stream';
  el.startBtn.classList.toggle('live', state.streaming);

  const locked = state.streaming || recordingBusy || state.qualityUpdating || ['starting', 'stopping'].includes(el.statePill.dataset.state);
  el.sceneSelect.disabled = locked;
  androidScene.connect.disabled = locked || androidScene.connecting || androidScene.updating || androidScene.data?.updating;
  androidScene.updateButton.disabled = locked || androidScene.updating || androidScene.data?.updating || ['ready', 'connecting'].includes(androidScene.data?.state);
  androidScene.device.disabled = locked;
  androidScene.bitrate.disabled = locked;
  el.rtmpInput.disabled = locked;
  el.saveBtn.disabled = locked;
  el.qualitySelect.disabled = locked || state.qualityUpdating;
  // Microphone capture is independent from the RTMP publisher: allow live
  // mute/unmute without tearing down the stream.
  el.micBtn.disabled = false;
  el.nsToggle.disabled = locked;
  updateRecordingUI();
}

/* --- bootstrap -------------------------------------------------------------- */

async function loadBootstrap() {
  try {
    const [health, config] = await Promise.all([api('/api/health'), api('/api/config')]);

    state.presets = config.qualityPresets ?? {};
    el.qualitySelect.innerHTML = '';
    for (const [name, presetValue] of Object.entries(state.presets)) {
      const option = document.createElement('option');
      option.value = name;
      option.textContent = `${presetValue.height}p · ${presetValue.fps} FPS · ${presetValue.bitrateKbps / 1000} Mbps`;
      el.qualitySelect.append(option);
    }

    state.quality = config.stream?.quality ?? '1080p60';
    el.qualitySelect.value = state.quality;
    state.rtmp = config.stream?.rtmpUrl ?? '';
    el.rtmpInput.value = state.rtmp;
    state.micVolume = config.stream?.micVolume ?? 1.5;
    el.micVolume.value = String(Math.round(state.micVolume * 100));
    updateSensitivityLabel();
    updateSystemVolume();
    state.nearVoice = config.stream?.nearVoice ?? 40;
    el.nearVoice.value = state.nearVoice;
    el.nearVoiceValue.textContent = `${state.nearVoice}%`;
    state.noiseSuppression = config.stream?.noiseSuppression ?? true;
    el.nsToggle.checked = state.noiseSuppression;
    state.gate = config.stream?.micGate ?? 0;
    el.gateLevel.value = String(state.gate);
    updateGateLabel();

    if (health.ffmpeg) {
      state.encoder = health.ffmpeg.encoder;
      const version = health.ffmpeg.version?.match(/version\s+(\S+)/)?.[1];
      el.statEncoder.textContent = version ? `${health.ffmpeg.encoder} · FFmpeg ${version}` : health.ffmpeg.encoder;
    } else {
      notice('The TMOS FFmpeg package is missing or incompatible — TMS cannot start its media engine.', 'err');
    }
    updateStatus(health.stream ?? null);
  } catch (err) {
    notice(err.message, 'err');
  }
  updateStartButton();
}

/* --- screen capture --------------------------------------------------------- */

function renderCaptureMeta() {
  if (!state.capture.active) return;
  if (state.capture.paused) {
    el.captureMeta.textContent = 'Capture paused — session locked, inactive or unavailable. Output is black.';
    return;
  }
  el.captureMeta.textContent = `Target ${preset().fps} FPS · KMS samples ${state.capture.inputFps}/s · composed ${state.capture.compositedFps} FPS · GPU preview ${state.capture.previewFps} FPS ${state.capture.previewConnected ? 'connected' : 'waiting'}`;
}

// TMA's TMS-only native bridge uses the otherwise invisible window title as a
// local geometry channel. Pixel data never travels through this JavaScript
// path; the media engine passes the compositor DMA-BUF directly to TMA.
let nativePreviewBounds = '';
function updateNativePreviewBounds() {
  const androidVisible = el.sceneSelect.value === 'android' && androidScene?.hasFrame;
  const visible = (state.capture.active && el.sceneSelect.value !== 'android' || androidVisible) &&
    el.previewFrame.classList.contains('on');
  let rect = visible ? el.previewFrame.getBoundingClientRect() : null;
  // Hide instead of scaling a partially clipped surface over nearby controls.
  if (rect && (rect.left < 0 || rect.top < 0 || rect.right > innerWidth || rect.bottom > innerHeight)) rect = null;
  const aperture = Boolean(rect && rect.width > 0 && rect.height > 0);
  document.body.classList.toggle('native-preview-active', aperture);
  if (aperture) {
    const left = Math.round(rect.left), top = Math.round(rect.top);
    for (const [edge, value] of Object.entries({ left, top,
      right: left + Math.round(rect.width), bottom: top + Math.round(rect.height) }))
      document.body.style.setProperty(`--preview-${edge}`, `${value}px`);
  }
  const next = rect && rect.width > 0 && rect.height > 0
    ? `TMS_PREVIEW:${Math.max(0, Math.round(rect.left))},${Math.max(0, Math.round(rect.top))},${Math.round(rect.width)},${Math.round(rect.height)}`
    : 'TMS_PREVIEW:0,0,0,0';
  if (next !== nativePreviewBounds) {
    nativePreviewBounds = next;
    document.title = next;
  }
}
async function refreshDisplays() {
  const selected = el.displaySelect.value;
  el.displayRefresh.disabled = true;
  try {
    const [result, capture] = await Promise.all([api('/api/desktop/displays'), api('/api/desktop')]);
    state.capture.displays = result.displays || [];
    const running = ['ready', 'streaming'].includes(capture.state);
    state.capture.active = running;
    state.capture.hasFrame = Boolean(capture.hasFrame);
    state.capture.inputFps = Math.round(capture.captureFps || 0);
    state.capture.compositedFps = Math.round(capture.compositedFps || 0);
    state.capture.previewFps = Math.round(capture.previewFps || 0);
    state.capture.previewConnected = capture.previewConnected === true;
    state.capture.paused = capture.capturePaused === true;
    if (running) {
      // Keep the preview visible while the capture is running. A transient
      // hasFrame/previewConnected=false poll used to zero the canvas and
      // remove .on, which flashed the native preview aperture.
      const width = capture.width || 1920;
      const height = capture.height || 1080;
      if (el.preview.width !== width) el.preview.width = width;
      if (el.preview.height !== height) el.preview.height = height;
      el.previewFrame.classList.add('on');
    } else {
      el.preview.width = 0; el.preview.height = 0;
      el.previewFrame.classList.remove('on');
    }
    el.displaySelect.replaceChildren();
    for (const display of state.capture.displays) {
      const option = document.createElement('option');
      option.value = display.id;
      option.textContent = `${display.connector} · ${display.width}×${display.height} · ${(display.refreshMilliHz / 1000).toFixed(2)} Hz`;
      el.displaySelect.append(option);
    }
    if (!state.capture.displays.length) {
      const option = document.createElement('option'); option.value = ''; option.textContent = 'No active DRM/KMS displays';
      el.displaySelect.append(option);
    } else if (state.capture.active && state.capture.displays.some(display => display.id === capture.displayId)) {
      el.displaySelect.value = capture.displayId;
    } else if (state.capture.displays.some(display => display.id === selected)) el.displaySelect.value = selected;
    el.displaySelect.disabled = state.capture.active || state.capture.starting || !state.capture.displays.length;
    el.captureBtn.disabled = state.capture.starting || (!state.capture.active && !state.capture.displays.length);
    if (state.capture.active) renderCaptureMeta();
    updateSceneUI();
  } catch (error) {
    state.capture.displays = [];
    el.displaySelect.replaceChildren();
    const option = document.createElement('option'); option.value = ''; option.textContent = 'DRM/KMS unavailable';
    el.displaySelect.append(option);
    el.displaySelect.disabled = true; el.captureBtn.disabled = true;
    notice(`Could not list DRM/KMS displays: ${error.message}`, 'err');
  } finally { el.displayRefresh.disabled = false; }
}
const nativePreviewResizeObserver = new ResizeObserver(updateNativePreviewBounds);
nativePreviewResizeObserver.observe(el.previewFrame);
document.addEventListener('scroll', updateNativePreviewBounds, true);
window.addEventListener('resize', updateNativePreviewBounds);
window.addEventListener('resize', updateNativePreviewBounds, { passive: true });
window.addEventListener('scroll', updateNativePreviewBounds, { passive: true, capture: true });

async function startCapture() {
  if (state.capture.active || state.capture.starting) return;
  const displayId = el.displaySelect.value;
  if (!displayId) { notice('Select an active DRM/KMS display first.', 'err'); return; }
  state.capture.starting = true;
  updateSceneUI();
  notice('Starting DRM/KMS capture…');
  try {
    const result = await api('/api/desktop/start', { method: 'POST', body: { displayId } });
    state.capture.active = ['starting', 'ready'].includes(result.state);
    state.capture.inputFps = 0; state.capture.compositedFps = 0; state.capture.previewFps = 0; state.capture.previewConnected = false;
    state.capture.hasFrame = false;
    const deadline = Date.now() + 30000;
    let captureStatus = result;
    while (Date.now() < deadline) {
      await new Promise(resolve => setTimeout(resolve, 250));
      captureStatus = await api('/api/desktop');
      if (captureStatus.state === 'error') throw new Error(captureStatus.error || 'DRM/KMS capture failed');
      if (captureStatus.state === 'ready' && captureStatus.hasFrame && captureStatus.previewConnected) break;
    }
    if (captureStatus.state !== 'ready' || !captureStatus.hasFrame) throw new Error('Timed out waiting for a frame from the selected display');
    if (!captureStatus.previewConnected) throw new Error('DRM/KMS capture is producing frames, but the TMA GPU preview bridge is not connected. Repack TMS with the matching TMA KMS preview bridge.');
    state.capture.active = true;
    state.capture.hasFrame = true;
    state.capture.inputFps = Math.round(captureStatus.captureFps || 0);
    state.capture.compositedFps = Math.round(captureStatus.compositedFps || 0);
    state.capture.previewFps = Math.round(captureStatus.previewFps || 0);
    state.capture.previewConnected = captureStatus.previewConnected === true;
    state.capture.paused = captureStatus.capturePaused === true;
    el.preview.width = captureStatus.width || 1920;
    el.preview.height = captureStatus.height || 1080;
  } catch (err) {
    await api('/api/desktop/stop', { method: 'POST', body: {} }).catch(() => {});
    el.preview.width = 0; el.preview.height = 0;
    state.capture.active = false;
    state.capture.starting = false;
    state.capture.hasFrame = false;
    updateSceneUI();
    notice(`DRM/KMS capture failed: ${err.message}`, 'err');
    return;
  }

  state.capture.starting = false;
  el.previewFrame.classList.add('on');
  updateNativePreviewBounds();
  renderCaptureMeta();
  updateSceneUI();
  notice('DRM/KMS screen capture is active. Desktop output audio is captured by PipeWire.');
  if (!state.streaming) {
    try {
      await api('/api/audio/monitor/start', { method: 'POST', body: {} });
    } catch (error) {
      notice(`Screen is captured, but audio meters are unavailable: ${error.message}`, 'err');
    }
  }
  updateStartButton();
}

async function stopCapture({ keepNotice = false } = {}) {
  state.capture.active = false;
  state.capture.starting = false;
  state.capture.hasFrame = false;
  el.preview.width = 0; el.preview.height = 0;
  await api('/api/desktop/stop', { method: 'POST', body: {} }).catch(() => {});
  if (!state.streaming) await api('/api/audio/monitor/stop', { method: 'POST', body: {} }).catch(() => {});
  el.previewFrame.classList.remove('on');
  updateNativePreviewBounds();
  el.captureMeta.textContent = 'Screen off';
  if (!keepNotice) notice('');
  updateSceneUI();
}

/* --- microphone ------------------------------------------------------------- */

async function startMic(deviceId = el.micSelect.value) {
  state.micUpdating = true;
  updateMicUi();
  try {
    if (!state.streaming) await api('/api/audio/monitor/start', { method: 'POST', body: {} });
    await api('/api/audio/microphone', { method: 'POST', body: { enabled: true, device: deviceId || '' } });
    state.mic.enabled = true;
    updateMicUi();
    notice('Microphone on — captured by the TMS audio server.');
    return true;
  } catch (error) {
    state.mic.enabled = false;
    updateMicUi();
    notice(`Microphone unavailable: ${error.message}`, 'err');
    return false;
  } finally {
    state.micUpdating = false;
    updateMicUi();
  }
}

async function stopMic() {
  state.micUpdating = true;
  updateMicUi();
  try {
    const audio = await api('/api/audio/status');
    if (state.streaming || audio.active) await api('/api/audio/microphone', { method: 'POST', body: { enabled: false } });
  }
  catch (error) { notice(error.message, 'err'); }
  state.mic = {
    enabled: false,
    stream: null,
    ctx: null,
    rms: 0,
    node: null,
  };
  el.micMeter.style.width = '0%';
  el.meterTrack.setAttribute('aria-valuenow', '0');
  el.micLevel.textContent = '−∞ dBFS';
  state.micUpdating = false;
  updateMicUi();
}

function renderMeter(rms = 0) {
  if (!Number.isFinite(rms)) rms = 0;
  state.mic.rms = rms;
  const level = Math.round(audioLevelPercent(rms));
  el.micMeter.style.width = `${level}%`;
  el.meterTrack.setAttribute('aria-valuenow', String(level));
  el.micLevel.textContent = rms > 0.00001 ? `${Math.max(-100, 20 * Math.log10(rms)).toFixed(0)} dBFS` : '−∞ dBFS';
}

function renderDesktopMeter(rms = 0) {
  if (!Number.isFinite(rms)) rms = 0;
  const level = Math.round(audioLevelPercent(rms));
  el.desktopMeter.style.width = `${level}%`;
  el.desktopMeterTrack.setAttribute('aria-valuenow', String(level));
  el.desktopLevel.textContent = rms > 0.00001 ? `${Math.max(-100, 20 * Math.log10(rms)).toFixed(0)} dBFS` : '−∞ dBFS';
}

function updateMicUi() {
  el.micBtn.textContent = state.mic.enabled ? 'Turn off' : 'Turn on';
  el.micBtn.disabled = state.micUpdating;
  el.micMeta.textContent = `Microphone ${state.mic.enabled ? 'on' : 'off'}`;
  el.calibrateBtn.disabled = !state.mic.enabled || state.calibrating;
  updateGateState(false);
  updateStartButton();
}

async function calibrateMic() {
  const context = state.mic.ctx;
  if (!state.mic.enabled || state.calibrating) return;
  state.calibrating = true;
  sendGateToMic();
  el.calibrateBtn.disabled = true;
  el.calibrateBtn.textContent = 'Listening…';
  notice('Stay quiet for two seconds while TMS measures your room noise.');
  const levels = [];
  try {
    for (let step = 0; step < 20; step += 1) {
      if (context !== state.mic.ctx) return;
      levels.push(state.mic.rms ?? 0);
      await new Promise((resolve) => setTimeout(resolve, 100));
    }
    if (context !== state.mic.ctx) return;
    levels.sort((a, b) => a - b);
    const roomNoise = levels[Math.floor(levels.length * 0.9)];
    state.gate = Math.min(100, Math.max(1, Math.ceil(roomNoise * METER_SCALE * 2)));
    el.gateLevel.value = String(state.gate);
    updateGateLabel();
    sendGateToMic();
    await api('/api/config', { method: 'PATCH', body: { micGate: state.gate } });
    notice('Voice threshold tuned to your room. Speak normally to check the input level.', 'ok');
  } catch (error) { notice(error.message, 'err'); }
  finally {
    state.calibrating = false;
    sendGateToMic();
    el.calibrateBtn.disabled = !state.mic.enabled;
    el.calibrateBtn.textContent = 'Auto tune';
  }
}

/* --- local screen recording ---------------------------------------------- */

function isRecordingActive() {
  return ['starting', 'recording', 'finalizing'].includes(state.recording.state);
}

function updateRecordingUI() {
  const rec = state.recording;
  const active = rec.state === 'recording';
  const busy = isRecordingActive();
  el.recordTime.textContent = formatUptime(rec.elapsedMs || 0);
  el.recordBtn.textContent = rec.state === 'starting'
    ? 'Starting…'
    : rec.state === 'finalizing'
      ? 'Saving MP4…'
      : active ? 'Stop recording' : 'Record screen';
  el.recordBtn.classList.toggle('live', active);
  el.recordBtn.disabled = rec.state === 'starting' || rec.state === 'finalizing'
    || (!active && (!state.capture.active || !state.capture.hasFrame || state.streaming));
  if (active) el.recordMeta.textContent = `Recording 1920×1080 · 60 fps${rec.audio ? ' · audio' : ''}`;
  else if (rec.state === 'failed' && rec.error) el.recordMeta.textContent = rec.error;
  else if (rec.state === 'ready' && rec.file) el.recordMeta.textContent = `Saved ${rec.file}`;
  else el.recordMeta.textContent = '1920×1080 · 60 fps · H.264 MP4. Start capture first; RTMP is not required.';
  document.querySelector('.recording-control')?.classList.toggle('recording', active);
  if (!busy && state.streaming) el.recordMeta.textContent = 'Stop the stream before recording the screen.';
}

function applyRecordingStatus(status) {
  if (!status) return;
  state.recording = {
    ...state.recording,
    ...status,
    active: ['starting', 'recording', 'finalizing'].includes(status.state),
  };
  updateStartButton();
}

async function startRecording() {
  if (state.recording.state === 'recording') {
    await stopRecording();
    return;
  }
  if (isRecordingActive()) return;
  if (state.streaming) {
    notice('Stop the stream before recording the screen.', 'err');
    return;
  }
  if (!state.capture.active || !state.capture.hasFrame) {
    notice('Start DRM/KMS screen capture before recording.', 'err');
    return;
  }
  state.recording = { ...state.recording, state: 'starting', error: null, warning: null };
  updateStartButton();
  try {
    const status = await api('/api/recording/start', {
      method: 'POST',
      body: {
        audio: true,
        desktopVolume: state.audio.systemVolume,
        micEnabled: state.mic.enabled,
        micDevice: el.micSelect.value,
        micVolume: state.micVolume,
        micGate: state.gate,
        noiseSuppression: state.noiseSuppression,
      },
    });
    applyRecordingStatus(status);
    notice('Screen recording started. Press Stop recording to finalize the MP4.', 'ok');
  } catch (error) {
    state.recording = { ...state.recording, state: 'failed', error: error.message };
    updateStartButton();
    notice(error.message, 'err');
  }
}

async function stopRecording() {
  if (state.recording.state !== 'recording') return;
  state.recording = { ...state.recording, state: 'finalizing' };
  updateStartButton();
  try {
    const status = await api('/api/recording/stop', { method: 'POST' });
    applyRecordingStatus(status);
    if (status.state === 'ready') {
      const where = status.directory ? `${status.directory}/${status.file}` : status.file;
      notice(`Recording saved: ${where}`, 'ok');
      void refreshRecordings();
    } else if (status.error) {
      notice(`${status.error}${status.recoveryFile ? ` Recovery file: ${status.recoveryFile}` : ''}`, 'err');
    }
  } catch (error) {
    state.recording = { ...state.recording, state: 'failed', error: error.message };
    updateStartButton();
    notice(error.message, 'err');
  } finally {
    if (!state.streaming && state.capture.active) {
      await api('/api/audio/monitor/start', { method: 'POST', body: {} }).catch(() => {});
    }
  }
}

async function pollRecording() {
  try {
    const previous = state.recording.state;
    const status = await api('/api/recording');
    applyRecordingStatus(status);
    if (status.state === 'ready' && previous !== 'ready') {
      void refreshRecordings();
      if (status.warning) notice(status.warning, '');
      else if (status.file) {
        const where = status.directory ? `${status.directory}/${status.file}` : status.file;
        notice(`Recording saved: ${where}`, 'ok');
      }
      if (!state.streaming && state.capture.active) {
        void api('/api/audio/monitor/start', { method: 'POST', body: {} }).catch(() => {});
      }
    }
    if (status.state === 'failed' && previous !== 'failed' && status.error) {
      notice(`${status.error}${status.recoveryFile ? ` Recovery file: ${status.recoveryFile}` : ''}`, 'err');
    }
  } catch { /* leave the last state visible during a transient API failure */ }
}

async function refreshRecordings() {
  try {
    const data = await api('/api/recordings');
    state.recordings = Array.isArray(data.recordings) ? data.recordings : [];
    renderRecordings();
  } catch (error) {
    notice(`Could not load recordings: ${error.message}`, 'err');
  }
}

function renderRecordings() {
  el.recordingsEmpty.hidden = state.recordings.length > 0;
  el.recordingsList.replaceChildren();
  for (const item of state.recordings) {
    const row = document.createElement('li');
    row.className = 'recording-item';
    const main = document.createElement('div');
    main.className = 'recording-item-main';
    const title = document.createElement('strong');
    title.textContent = item.name;
    title.title = item.name;
    const meta = document.createElement('small');
    meta.textContent = [
      item.durationMs ? formatUptime(item.durationMs) : null,
      item.bytes ? formatBytes(item.bytes) : null,
      item.width && item.height ? `${item.width}×${item.height}` : null,
      item.audio ? 'audio' : null,
    ].filter(Boolean).join(' · ');
    main.append(title, meta);
    const actions = document.createElement('div');
    actions.className = 'recording-actions';
    const open = document.createElement('a');
    open.className = 'btn btn-small';
    open.href = item.url;
    open.target = '_blank';
    open.rel = 'noopener';
    open.textContent = 'Open';
    const remove = document.createElement('button');
    remove.type = 'button';
    remove.className = 'btn btn-small danger';
    remove.textContent = 'Delete';
    remove.addEventListener('click', async () => {
      if (!window.confirm(`Delete ${item.name}?`)) return;
      try {
        await api(`/api/recordings/${encodeURIComponent(item.id)}`, { method: 'DELETE' });
        await refreshRecordings();
        notice('Recording deleted.', 'ok');
      } catch (error) {
        notice(error.message, 'err');
      }
    });
    actions.append(open, remove);
    row.append(main, actions);
    el.recordingsList.append(row);
  }
}

/* --- HTTP stream control -------------------------------------------------- */

async function startStream() {
  if (isRecordingActive()) {
    notice('Stop the screen recording before starting the stream.', 'err');
    return;
  }
  if (!hasVideoSource()) {
    notice('Connect the selected video source first.', 'err');
    return;
  }
  if (state.rtmp.trim() === '') {
    notice('Enter your RTMP URL first.', 'err');
    return;
  }

  state.sawError = false;
  
  el.startBtn.disabled = true;
  el.startBtn.textContent = 'Starting…';
  setState('starting', 'STARTING');

  try {
    const status = await api('/api/stream/start', {
      method: 'POST',
      body: {
        rtmp: state.rtmp.trim(),
        quality: state.quality,
        source: el.sceneSelect.value,
        desktopVolume: state.audio.systemVolume,
        micEnabled: state.mic.enabled,
        micDevice: el.micSelect.value,
        micVolume: state.micVolume,
        micGate: state.gate,
        noiseSuppression: state.noiseSuppression,
        // Always create the AAC track. This allows the microphone to be
        // enabled later without restarting the RTMP publisher.
        audio: true,
      },
    });
    updateStatus(status);
    state.streaming = true;
    updateStartButton();
    notice('Node.js is sending capture directly to FFmpeg.', 'ok');
  } catch (err) {
    state.streaming = false;
    state.sawError = true;
    setState('error', 'ERROR');
    notice(err.message, 'err');
    
    updateStartButton();
  }
}

async function stopStream(reason = 'requested') {
  state.streaming = false;
  
  ttsEnabled = false;
  updateStartButton();
  await Promise.allSettled([
    api('/api/stream/stop', { method: 'POST' }),
    api('/api/tts/stop', { method: 'POST' }),
  ]);
  await pollTts();
  setState('idle', 'IDLE');
  if (reason === 'requested') notice('Stream and TTS stopped.');
  
}

/* --- status polling --------------------------------------------------------- */

function updateStatus(status) {
  if (!status) return;
  const pillState = status.state ?? 'idle';
  state.streaming = isStreamActive(pillState);
  updateStartButton();
  if (pillState === 'live') setState('live', 'LIVE');
  else if (pillState === 'starting') setState('starting', 'STARTING');
  else if (pillState === 'stopping') setState('stopping', 'STOPPING');
  else if (pillState === 'error') setState('error', 'ERROR');
  else setState('idle', 'IDLE');

  el.statState.textContent = status.state ?? 'idle';
  el.statUptime.textContent = isStreamActive(pillState) && status.uptimeMs ? formatUptime(status.uptimeMs) : '—';
  el.statTarget.textContent = isStreamActive(pillState) ? status.target ?? '—' : '—';
  if (status.encoder) el.statEncoder.textContent = status.encoder;

  const view = streamView(status);
  if (!view.active) {
    el.statUptime.textContent = el.statTarget.textContent = '—';
  }
  const stats = view.stats;
  el.statFps.textContent = stats?.encodedFps ? String(stats.encodedFps) : '—';
  el.statKbps.textContent = stats?.videoKbps ? `${stats.videoKbps}` : '—';
  el.statFrames.textContent = stats ? String(stats.encodedFrames ?? 0) : '—';
  el.statDropped.textContent = stats ? String(stats.droppedFrames) : '—';

  if (status.state === 'error' && status.error && !state.sawError) {
    state.sawError = true;
    state.streaming = false;
    notice(status.error.message ?? 'The stream failed.', 'err');
    
    updateStartButton();
  }
}

let statusPollFailures = 0;
async function pollStatus() {
  try {
    const status = await api('/api/stream');
    statusPollFailures = 0;
    updateStatus(status);
  } catch {
    statusPollFailures += 1;
    if (statusPollFailures >= 3 && isStreamActive(el.statePill.dataset.state)) {
      state.streaming = false; state.sawError = true;
      
      setState('error', 'ERROR');  updateStartButton();
      notice('The TMS server connection was lost.', 'err');
    }
  }
}

/* --- wiring ----------------------------------------------------------------- */

el.captureBtn.addEventListener('click', async () => {
  // Load the overlay editor only when the user starts a source or asks to add
  // an overlay. Its eventual completion follows the current capture state.
  void ensureWebOverlay().catch((error) => notice(`Overlay could not load: ${error.message}`, 'err'));
  if (el.sceneSelect.value === 'android') {
    androidScene.connect.click();
    return;
  }
  if (state.capture.active) {
    webOverlay?.stopNativeCapture();
    await stopCapture();
    if (state.streaming) stopStream('capture stopped');
    notice('Screen capture stopped.');
    return;
  }
  webOverlay?.startNativeCapture();
  await startCapture();
});
el.displayRefresh.addEventListener('click', () => void refreshDisplays());

document.getElementById('overlayAdd').addEventListener('click', async () => {
  // The first click happens before the lazy module can install its handler.
  if (webOverlay) return;
  try { await (await ensureWebOverlay()).addOverlay(); }
  catch (error) { notice(`Overlay could not load: ${error.message}`, 'err'); }
});

el.micBtn.addEventListener('click', async () => {
  if (state.mic.enabled) {
    stopMic();
    notice('Microphone off.');
    return;
  }
  await startMic();
});

el.micSelect.addEventListener('change', async () => {
  localStorage.setItem('tms.microphoneSource', el.micSelect.value);
  if (state.mic.enabled) await startMic(el.micSelect.value);
});

async function loadMicrophoneSources() {
  try {
    const { sources, defaultSource } = await api('/api/audio/sources');
    const savedSource = localStorage.getItem('tms.microphoneSource');
    const available = Array.isArray(sources) ? sources : [];
    el.micSelect.replaceChildren();
    for (const source of available) {
      const option = document.createElement('option');
      option.value = source.name;
      option.textContent = source.description || source.name;
      el.micSelect.append(option);
    }
    if (available.length === 0) {
      const option = document.createElement('option');
      option.value = '';
      option.textContent = 'No microphone inputs found';
      el.micSelect.append(option);
      el.micSelect.disabled = true;
      return;
    }
    const selected = available.some((source) => source.name === savedSource)
      ? savedSource
      : available.some((source) => source.name === defaultSource)
        ? defaultSource
        : available[0].name;
    el.micSelect.value = selected;
    el.micSelect.disabled = false;
    localStorage.setItem('tms.microphoneSource', selected);
  } catch (error) {
    el.micSelect.replaceChildren();
    const option = document.createElement('option');
    option.value = '';
    option.textContent = 'Microphone inputs unavailable';
    el.micSelect.append(option);
    el.micSelect.disabled = true;
    notice(`Could not list microphone inputs: ${error.message}`, 'err');
  }
}

el.micVolume.addEventListener('input', () => {
  state.micVolume = Number(el.micVolume.value) / 100;
  updateSensitivityLabel();
  sendGateToMic();
});

el.micVolume.addEventListener('change', () => {
  api('/api/config', { method: 'PATCH', body: { micVolume: state.micVolume } }).catch((error) => notice(error.message, 'err'));
});

el.systemVolume.addEventListener('input', () => {
  state.audio.systemVolume = Number(el.systemVolume.value) / 100;
  updateSystemVolume();
});
el.systemVolume.addEventListener('change', () => {
  api('/api/audio/volume', { method: 'POST', body: { volume: state.audio.systemVolume } }).catch((error) => notice(error.message, 'err'));
});

el.gateLevel.addEventListener('input', () => {
  state.gate = Number(el.gateLevel.value);
  updateGateLabel();
  sendGateToMic();
});

el.gateLevel.addEventListener('change', () => {
  api('/api/config', { method: 'PATCH', body: { micGate: state.gate } }).catch((error) => notice(error.message, 'err'));
});

el.nearVoice.addEventListener('input', () => {
  state.nearVoice = Number(el.nearVoice.value);
  el.nearVoiceValue.textContent = `${state.nearVoice}%`;
  sendGateToMic();
});
el.nearVoice.addEventListener('change', () => {
  api('/api/config', { method: 'PATCH', body: { nearVoice: state.nearVoice } }).catch((error) => notice(error.message, 'err'));
});

el.calibrateBtn.addEventListener('click', calibrateMic);

el.nsToggle.addEventListener('change', async () => {
  state.noiseSuppression = el.nsToggle.checked;
  try {
    await api('/api/config', { method: 'PATCH', body: { noiseSuppression: state.noiseSuppression } });
  } catch (err) {
    notice(err.message, 'err');
    return;
  }
  const label = state.noiseSuppression ? 'on' : 'off';
  if (state.mic.enabled) {
    const restarted = await startMic();
    if (restarted) {
      notice(`Noise suppression ${label} — microphone processing restarted.`, 'ok');
    }
  } else {
    notice(`Noise suppression ${label} — it applies when you turn on the microphone.`);
  }
});

el.rtmpInput.addEventListener('input', () => {
  state.rtmp = el.rtmpInput.value;
  updateStartButton();
});

el.saveBtn.addEventListener('click', async () => {
  try {
    const config = await api('/api/config', {
      method: 'PATCH',
      body: {
        rtmp: el.rtmpInput.value.trim(),
        quality: state.quality,
        micVolume: state.micVolume,
        micGate: state.gate,
        noiseSuppression: state.noiseSuppression,
      },
    });
    state.rtmp = config.stream?.rtmpUrl ?? '';
    el.rtmpInput.value = state.rtmp;
    notice('Saved.', 'ok');
    updateStartButton();
  } catch (err) {
    notice(err.message, 'err');
  }
});

el.qualitySelect.addEventListener('change', async () => {
  const previous = state.quality;
  const next = el.qualitySelect.value;
  if (!state.presets[next] || next === previous) return;
  state.qualityUpdating = true;
  updateStartButton();
  try {
    const config = await api('/api/config', { method: 'PATCH', body: { quality: next } });
    state.quality = config.stream?.quality ?? next;
    el.qualitySelect.value = state.quality;
    const fps = preset().fps;
    notice(`Global frame rate set to ${fps} FPS. Screen, Android, overlays, preview and stream use this target.`, 'ok');
  } catch (error) {
    el.qualitySelect.value = previous;
    notice(error.message, 'err');
  } finally {
    state.qualityUpdating = false;
    updateStartButton();
  }
});

el.startBtn.addEventListener('click', () => {
  if (state.streaming) stopStream('requested');
  else startStream();
});

el.recordBtn.addEventListener('click', () => {
  if (state.recording.state === 'recording') void stopRecording();
  else void startRecording();
});
el.recordingsRefresh.addEventListener('click', () => { void refreshRecordings(); });

function hasVideoSource() {
  return el.sceneSelect.value === 'android' ? androidScene.data?.state === 'ready' && Boolean(androidScene.hasFrame) : state.capture.active && state.capture.hasFrame && el.preview.width > 0;
}
function updateSceneUI() {
  const nativeOverlaysWanted = state.capture.active || state.capture.starting || androidScene.captureActive;
  if (webOverlay && webOverlay.nativeCaptureEnabled !== Boolean(nativeOverlaysWanted)) {
    if (nativeOverlaysWanted) webOverlay.startNativeCapture();
    else webOverlay.stopNativeCapture();
  }
  const android = el.sceneSelect.value === 'android';
  document.getElementById('androidControls').hidden = !android;
  el.screenControls.hidden = android;
  el.previewFrame.classList.toggle('android-source', android);
  el.previewFrame.classList.toggle('phone-on', android && androidScene.hasFrame);
  el.previewFrame.classList.toggle('on', android ? androidScene.hasFrame : state.capture.active);
  updateNativePreviewBounds();
  androidScene.layer.hidden = !android || !androidScene.hasFrame;
  const recordingBusy = isRecordingActive();
  el.captureBtn.textContent = state.capture.starting ? 'Starting…' : state.capture.active ? 'Stop capture' : 'Capture screen';
  el.captureBtn.disabled = recordingBusy || state.capture.starting || (!state.capture.active && !state.capture.displays.length);
  el.displaySelect.disabled = recordingBusy || state.capture.starting || state.capture.active || !state.capture.displays.length;
  updateStartButton();
}
const androidScene = new AndroidScene({
  frameSize: preset,
  onError: (message) => notice(message, 'err'),
  onChange: updateSceneUI,
  onCaptureState: () => {
    void ensureWebOverlay().then((overlay) => {
      // An earlier async callback must not undo a newer start/stop request.
      if (androidScene.captureActive || state.capture.active || state.capture.starting) overlay.startNativeCapture();
      else overlay.stopNativeCapture();
    }).catch((error) => notice(`Overlay could not load: ${error.message}`, 'err'));
  },
});
androidScene.connect.addEventListener('click', () => {
  void ensureWebOverlay().catch((error) => notice(`Overlay could not load: ${error.message}`, 'err'));
});
el.sceneSelect.addEventListener('change', () => { if (el.sceneSelect.value === 'android' && state.capture.active) stopCapture(); updateSceneUI(); if (el.sceneSelect.value === 'android') androidScene.refreshDevices(); });
window.addEventListener('pagehide', () => { overlayPageClosing = true; webOverlay?.close(); androidScene.close(); });
initDropdowns();
loadMicrophoneSources();
const ttsUI = { key: document.getElementById('ttsKey'), rate: document.getElementById('ttsRate'), rateValue: document.getElementById('ttsRateValue'), save: document.getElementById('ttsSave'), toggle: document.getElementById('ttsToggleBtn'), username: document.getElementById('tiktokUsername'), eulerKey: document.getElementById('eulerKey'), testText: document.getElementById('ttsTestText'), test: document.getElementById('ttsTest'), state: document.getElementById('ttsState'), queue: document.getElementById('ttsQueue'), page: document.getElementById('ttsSettingsPage'), settingsButton: document.getElementById('ttsSettingsBtn'), studio: document.querySelector('.studio-layout') };
let ttsEnabled=false,ttsFetching=false,gatewayActive=false,ttsRequestBusy=false,ttsRateDirty=false;
async function enableTtsAudio(){ttsEnabled=true;void pumpTtsAudio();}
async function pumpTtsAudio(){if(!state.streaming||ttsFetching||document.visibilityState==='hidden')return;ttsFetching=true;try{const response=await fetch('/api/tts/play-next',{method:'POST',cache:'no-store'});if(response.status===204)return;if(!response.ok){const data=await response.json().catch(()=>({}));throw Error(data.error?.message||'ffplay could not play queued speech');}pollTts();}catch(error){ttsUI.state.textContent='Audio error';notice(error.message,'err');}finally{ttsFetching=false;}}
async function pollTts(){try{const response=await fetch('/api/tts');const data=await response.json();if(!response.ok)return;const gateway=data.gateway||{};gatewayActive=['waiting','starting','running'].includes(gateway.state);const stateLabel=gateway.state==='waiting'?`Starting in ${Math.ceil((gateway.remainingMs||0)/1000)}s`:gateway.state==='starting'?'Starting':gateway.state==='running'?'Running':gateway.state==='error'?'Error':'Stopped';ttsUI.state.textContent=stateLabel;ttsUI.queue.textContent=`${stateLabel} · Queue ${data.queued} · Played ${data.completed} · Failed ${data.failed}`;ttsUI.queue.dataset.state=gateway.state||'stopped';ttsUI.queue.title=gateway.lastError||'TikTok comment TTS status';ttsUI.toggle.textContent=gatewayActive?'Stop TTS':'Start TTS';ttsUI.toggle.setAttribute('aria-pressed',String(gatewayActive));ttsUI.toggle.disabled=ttsRequestBusy||(!gatewayActive&&(!state.streaming||!data.settings?.configured||!data.settings?.tiktokConfigured));ttsUI.username.value=document.activeElement===ttsUI.username?ttsUI.username.value:(data.settings.tiktokUsername||'');if(!ttsRateDirty&&document.activeElement!==ttsUI.rate){const speed=Math.max(50,Math.min(200,100+(Number.parseFloat(data.settings.rate)||0)));ttsUI.rate.value=String(Math.round(Math.log(speed/50)/Math.log(4)*100));ttsUI.rateValue.textContent=`${Math.round(50*Math.pow(4,Number(ttsUI.rate.value)/100))}%`;}if(ttsEnabled)pumpTtsAudio();}catch{}}
ttsUI.settingsButton.addEventListener('click',()=>{const show=ttsUI.page.hidden;ttsUI.page.hidden=!show;ttsUI.studio.hidden=show;ttsUI.settingsButton.textContent=show?'Back to stream':'TTS Settings';if(show)pollTts();});
const ttsSpeedFromSlider=()=>Math.round(50*Math.pow(4,Number(ttsUI.rate.value)/100));
ttsUI.rate.addEventListener('input',()=>{ttsRateDirty=true;ttsUI.rateValue.textContent=`${ttsSpeedFromSlider()}%`;});
ttsUI.save.onclick=async()=>{try{const rate=ttsSpeedFromSlider()-100;const response=await fetch('/api/tts',{method:'PATCH',headers:{'Content-Type':'application/json'},body:JSON.stringify({...(ttsUI.key.value?{speechKey:ttsUI.key.value}:{}),...(ttsUI.eulerKey.value?{eulerApiKey:ttsUI.eulerKey.value}:{}),tiktokUsername:ttsUI.username.value.trim().replace(/^@/,''),rate:`${rate>=0?'+':''}${rate}%`})});const data=await response.json();if(!response.ok)throw Error(data.error?.message||'Could not save TTS settings');ttsUI.key.value='';ttsUI.eulerKey.value='';ttsRateDirty=false;notice('TTS settings saved.','ok');pollTts();}catch(error){notice(error.message,'err');}};
ttsUI.toggle.onclick=async()=>{if(ttsRequestBusy)return;ttsRequestBusy=true;ttsUI.toggle.disabled=true;try{if(gatewayActive){const response=await fetch('/api/tts/stop',{method:'POST'});const data=await response.json();if(!response.ok)throw Error(data.error?.message||'Could not stop TTS');ttsEnabled=false;notice('TTS stopped.','ok');}else{await enableTtsAudio();const response=await fetch('/api/tts/start',{method:'POST'});const data=await response.json();if(!response.ok)throw Error(data.error?.message||'Could not start TikTok TTS');notice('TTS will start in 10 seconds.','ok');}await pollTts();}catch(error){notice(error.message,'err');}finally{ttsRequestBusy=false;await pollTts();}};
ttsUI.test.onclick=async()=>{try{const response=await fetch('/api/tts/test',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({text:ttsUI.testText.value})});const data=await response.json();if(!response.ok)throw Error(data.error?.message||'TTS playback failed');notice('Test speech queued for server playback with ffplay.','ok');pollTts();pumpTtsAudio();}catch(error){notice(error.message,'err');}};
document.addEventListener('visibilitychange',()=>{if(document.visibilityState==='visible'&&ttsEnabled)pumpTtsAudio();});
window.addEventListener('pagehide',()=>{ttsEnabled=false;void fetch('/api/tts/stop',{method:'POST',keepalive:true}).catch(()=>{});});
setInterval(pollTts,1000);setInterval(pumpTtsAudio,400);pollTts();
loadBootstrap().then(() => {
  void refreshDisplays();
  void refreshRecordings();
  void pollRecording();
  setInterval(pollStatus, 1000);
  setInterval(pollRecording, 1000);
  setInterval(async () => {
    if (!state.capture.active) return;
    try {
      const capture = await api('/api/desktop');
      if (!state.capture.active) return;
      if (capture.state === 'error') {
        await stopCapture({ keepNotice: true });
        notice(`DRM/KMS capture stopped: ${capture.error || 'unknown error'}`, 'err');
        return;
      }
      state.capture.inputFps = Math.round(capture.captureFps || 0);
      state.capture.compositedFps = Math.round(capture.compositedFps || 0);
      state.capture.previewFps = Math.round(capture.previewFps || 0);
      state.capture.previewConnected = capture.previewConnected === true;
    state.capture.paused = capture.capturePaused === true;
      renderCaptureMeta();
    } catch { /* leave the last sample visible during a transient API failure */ }
  }, 1000);
  let audioPolling = false;
  setInterval(async () => {
    if (audioPolling) return;
    audioPolling = true;
    try {
      const audio = await api('/api/audio/status');
      if (audio.active) {
        if (!state.micUpdating && state.mic.enabled !== Boolean(audio.microphone)) {
          state.mic.enabled = Boolean(audio.microphone);
          updateMicUi();
        }
        renderMeter(audio.micLevel ?? 0);
        renderDesktopMeter(audio.desktopLevel ?? 0);
        updateGateState(Boolean(audio.micOpen));
      } else {
        renderMeter(0);
        renderDesktopMeter(0);
      }
    } catch { /* the audio service may be idle */ }
    finally { audioPolling = false; }
  }, 50);
});

