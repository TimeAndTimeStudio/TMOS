// Owner: Time And Time Studio
// Date: 2026-10-15 15:40 +0700

import { Terminal, lineToHtml, sanitizeHttpUrl, trimUrlTrailing } from './term.js';
import { encodeMouseButton, encodeMouseMotion } from './mouse.js';
import { homeEndSequence } from './keyboard.js';

const THEME = { defFg: 'var(--term-fg)', defBg: 'var(--term-bg)' };
// Keep the live DOM small: every retained row contains many cell elements,
// so thousands of rows make scrolling and keyboard input sluggish.
const MAX_SCROLLBACK_DOM = 500;
const RESIZE_DEBOUNCE_MS = 120;
const INPUT_FLUSH_MS = 5;
const UTF8 = new TextEncoder();

const screenEl = document.getElementById('screen');
const scrollbackEl = document.getElementById('scrollback');
const viewportEl = document.getElementById('viewport');
const rowsEl = document.getElementById('rows');
const cursorEl = document.getElementById('cursor');
const overlayEl = document.getElementById('overlay');
const overlayTextEl = document.getElementById('overlay-text');
const inputEl = document.getElementById('input');
const probeEl = document.getElementById('probe');

let term = null;
let sessionId = null;
let es = null;
let lastSeq = 0;
let exited = false;
let overlayMode = null; // 'error' | 'ended' | null

let cols = 0;
let rows = 0;
let colW = 8;
let rowH = 20;

let rowDivs = [];
let renderedScrollback = [];
let renderQueued = false;
let alternateActive = false;
let mainScrollTop = 0;
let mainAtBottom = true;

let outQueue = [];
let outFlushScheduled = false;
let outChain = Promise.resolve();

let composing = false;
let resizeTimer = null;
let mousePress = null;
let pointerStart = null;
let pointerDragged = false;
let selectionDragging = false;
let terminalSelection = null;
let lastMouseCell = null;

// --- geometry -----------------------------------------------------------------

function measure() {
  probeEl.style.width = '';
  probeEl.textContent = '0'.repeat(100);
  const rect = probeEl.getBoundingClientRect();
  const scale = window.devicePixelRatio || 1;
  // Use the loaded font and retain the probe's line box. Snap cell boundaries
  // to physical pixels so adjacent backgrounds and block graphics meet.
  colW = Math.max(1, Math.round(rect.width / 100 * scale) / scale);
  rowH = Math.max(1, Math.round(rect.height * scale) / scale);
}

function computeGrid() {
  const width = screenEl.clientWidth;
  const height = screenEl.clientHeight;
  const nextCols = Math.max(10, Math.floor(width / colW));
  const nextRows = Math.max(5, Math.floor(height / rowH));
  return { cols: nextCols, rows: nextRows };
}

function applyGridVars() {
  document.documentElement.style.setProperty('--col-w', `${colW}px`);
  document.documentElement.style.setProperty('--row-h', `${rowH}px`);
}

async function fit({ notify = true } = {}) {
  const grid = computeGrid();
  viewportEl.style.height = `${grid.rows * rowH}px`;
  if (grid.cols === cols && grid.rows === rows) return;

  cols = grid.cols;
  rows = grid.rows;

  if (term) {
    term.resize(cols, rows);
    rebuildRows();
    scheduleRender();
  }

  if (notify && sessionId && !exited) {
    api('POST', `/api/terminal/${sessionId}/resize`, { cols, rows }).catch(() => {});
  }
}

function rebuildRows() {
  rowsEl.innerHTML = '';
  rowDivs = [];
  for (let y = 0; y < rows; y += 1) {
    const div = document.createElement('div');
    div.className = 'row';
    div.__html = '';
    rowsEl.appendChild(div);
    rowDivs.push(div);
  }
}

// --- rendering ----------------------------------------------------------------

function scheduleRender() {
  if (renderQueued) return;
  renderQueued = true;
  requestAnimationFrame(render);
}

function render() {
  renderQueued = false;
  if (!term) return;

  const maxScrollTop = screenEl.scrollHeight - screenEl.clientHeight;
  let atBottom = maxScrollTop - screenEl.scrollTop < rowH * 2;
  const alternate = term.screen === term.alt;
  if (alternate !== alternateActive) {
    if (alternate) {
      mainScrollTop = screenEl.scrollTop;
      mainAtBottom = atBottom;
      window.getSelection()?.removeAllRanges();
    }
    alternateActive = alternate;
    terminalSelection = null;
    screenEl.classList.toggle('tui', alternate);
    scrollbackEl.hidden = alternate;
    screenEl.scrollTop = alternate ? 0 : mainScrollTop;
    atBottom = !alternate && mainAtBottom;
  }

  if (!alternate) renderScrollback();
  renderScreen();
  paintTerminalSelection();
  renderCursor();

  if (alternate) screenEl.scrollTop = 0;
  else if (atBottom) screenEl.scrollTop = screenEl.scrollHeight;
}

function renderScrollback() {
  const lines = term.scrollback.slice(-MAX_SCROLLBACK_DOM);
  const startIndex = term.scrollback.length - lines.length;
  const overlap = lines.length ? renderedScrollback.indexOf(lines[0]) : -1;
  if (overlap < 0) {
    scrollbackEl.replaceChildren();
    renderedScrollback = [];
  } else {
    for (let i = 0; i < overlap; i += 1) scrollbackEl.firstChild.remove();
    renderedScrollback.splice(0, overlap);
  }
  for (let i = 0; i < lines.length; i += 1) {
    let div = scrollbackEl.children[i];
    if (!div) {
      div = document.createElement('div');
      div.className = 'row';
      scrollbackEl.appendChild(div);
    }
    div.dataset.source = 'scrollback';
    div.dataset.sourceIndex = String(startIndex + i);
    if (renderedScrollback[i] === lines[i]) continue;
    div.innerHTML = lineToHtml(lines[i], THEME);
  }
  while (scrollbackEl.children.length > lines.length) scrollbackEl.lastChild.remove();
  renderedScrollback = lines;
}

function renderScreen() {
  if (rowDivs.length !== term.rows) rebuildRows();
  const lines = term.screen.lines;
  for (let y = 0; y < lines.length && y < rowDivs.length; y += 1) {
    const html = lineToHtml(lines[y], THEME);
    const div = rowDivs[y];
    if (div.__html !== html) {
      div.innerHTML = html;
      div.__html = html;
    }
    div.dataset.source = 'screen';
    div.dataset.sourceIndex = String(y);
  }
}

function renderCursor() {
  const show = term.modes.cursorVisible;
  if (!show) {
    cursorEl.style.display = 'none';
    return;
  }

  cursorEl.style.left = `${term.x * colW}px`;
  cursorEl.style.top = `${term.y * rowH}px`;
  cursorEl.style.display = 'block';
}

// --- overlay ------------------------------------------------------------------

function setOverlay(mode, text) {
  overlayMode = mode;
  if (!mode) {
    overlayEl.classList.add('hidden');
    return;
  }
  overlayEl.classList.remove('hidden');
  overlayTextEl.textContent = text;
}

// Keyboard focus goes straight to the terminal; only hard states such as
// startup errors and ended sessions use an overlay.
function focusInput({ allowSelection = false } = {}) {
  if (exited || overlayMode === 'error') return;
  const selection = window.getSelection();
  if (!allowSelection && selection && selection.toString()) return; // leave a copy-selection alone
  inputEl.focus({ preventScroll: true });
}

function selectedTerminalText() {
  if (terminalSelection?.text) return terminalSelection.text;
  const selection = window.getSelection();
  if (!selection || selection.isCollapsed || !selection.rangeCount) return '';
  const range = selection.getRangeAt(0);
  if (!screenEl.contains(range.commonAncestorContainer)) return selection.toString();

  const lines = [];
  for (const row of screenEl.querySelectorAll('.row')) {
    if (!range.intersectsNode(row)) continue;
    const cells = [...row.querySelectorAll('.c')]
      .filter((cell) => range.intersectsNode(cell));
    const line = cells.map((cell) => (
      cell.querySelector('.glyph-source')?.textContent ?? cell.textContent ?? ''
    )).join('');
    lines.push(line.replace(/[ \t]+$/, ''));
  }
  return lines.length ? lines.join('\n') : selection.toString();
}

function activeLines() {
  return term.screen === term.alt ? term.screen.lines : [...term.scrollback, ...term.screen.lines];
}

function lineForRow(row) {
  const index = Number(row?.dataset.sourceIndex);
  if (!Number.isInteger(index)) return null;
  if (row.dataset.source === 'scrollback') return term.scrollback[index] ?? null;
  if (row.dataset.source === 'screen') return term.screen.lines[index] ?? null;
  return null;
}

function cellForPointer(event) {
  const screenBounds = screenEl.getBoundingClientRect();
  let x = event.clientX;
  let y = event.clientY;
  if (y < screenBounds.top) {
    screenEl.scrollTop = Math.max(0, screenEl.scrollTop - rowH * 2);
    y = screenBounds.top + 1;
  } else if (y >= screenBounds.bottom) {
    screenEl.scrollTop = Math.min(screenEl.scrollHeight, screenEl.scrollTop + rowH * 2);
    y = screenBounds.bottom - 1;
  }
  x = Math.max(screenBounds.left + 1, Math.min(screenBounds.right - 1, x));
  const row = document.elementFromPoint(x, y)?.closest('.row');
  if (!row || !screenEl.contains(row)) return null;
  const line = lineForRow(row);
  if (!line) return null;
  const bounds = row.getBoundingClientRect();
  const col = Math.max(0, Math.min(line.length - 1, Math.floor((x - bounds.left) / colW)));
  return { line, col };
}

function normalizeSelection(selection) {
  if (!selection) return null;
  const lines = activeLines();
  const startLine = lines.indexOf(selection.start.line);
  const endLine = lines.indexOf(selection.end.line);
  if (startLine < 0 || endLine < 0) return null;
  if (startLine < endLine || (startLine === endLine && selection.start.col <= selection.end.col)) {
    return { firstLine: startLine, lastLine: endLine, firstCol: selection.start.col, lastCol: selection.end.col };
  }
  return { firstLine: endLine, lastLine: startLine, firstCol: selection.end.col, lastCol: selection.start.col };
}

function textFromTerminalSelection(selection) {
  const range = normalizeSelection(selection);
  if (!range) return selection?.text ?? '';
  const lines = activeLines();
  const output = [];
  for (let lineIndex = range.firstLine; lineIndex <= range.lastLine; lineIndex += 1) {
    const line = lines[lineIndex];
    let from = lineIndex === range.firstLine ? range.firstCol : 0;
    let to = lineIndex === range.lastLine ? range.lastCol : line.length - 1;
    if (line[from]?.spacer && from > 0) from -= 1;
    const parts = [];
    for (let col = from; col <= to && col < line.length; col += 1) {
      const cell = line[col];
      if (!cell || cell.c === '') continue;
      parts.push((cell.a & 64) ? ' ' : cell.c);
    }
    output.push(parts.join('').replace(/[ \t]+$/, ''));
  }
  return output.join('\n');
}

function paintTerminalSelection() {
  if (!terminalSelection) {
    for (const cell of screenEl.querySelectorAll('.c.selected')) cell.classList.remove('selected');
    return;
  }
  const range = normalizeSelection(terminalSelection);
  const lines = activeLines();
  for (const row of screenEl.querySelectorAll('.row')) {
    const line = lineForRow(row);
    const index = line ? lines.indexOf(line) : -1;
    const selectedRow = Boolean(range && index >= range.firstLine && index <= range.lastLine);
    const first = selectedRow && index === range.firstLine ? range.firstCol : 0;
    const last = selectedRow && index === range.lastLine ? range.lastCol : Number.MAX_SAFE_INTEGER;
    for (const cell of row.querySelectorAll('.c[data-col]')) {
      const col = Number(cell.dataset.col);
      cell.classList.toggle('selected', selectedRow && col >= first && col <= last);
    }
  }
}

function updateTerminalSelection(point) {
  if (!terminalSelection || !point) return;
  terminalSelection.end = point;
  terminalSelection.text = textFromTerminalSelection(terminalSelection);
  paintTerminalSelection();
}

function clearTerminalSelection() {
  if (!terminalSelection) return;
  terminalSelection = null;
  paintTerminalSelection();
}

function execCommandCopy(text) {
  const field = document.createElement('textarea');
  field.value = text;
  field.setAttribute('readonly', '');
  field.style.position = 'fixed';
  field.style.top = '0';
  field.style.left = '0';
  field.style.width = '1px';
  field.style.height = '1px';
  field.style.fontSize = '16px';
  field.style.opacity = '0';
  document.body.appendChild(field);
  field.focus({ preventScroll: true });
  field.select();
  try { field.setSelectionRange(0, text.length); } catch { /* ignore */ }
  let copied = false;
  try { copied = document.execCommand('copy'); } catch { /* clipboard denied */ }
  field.remove();
  return copied;
}

function copyTerminalSelection(text) {
  if (!text) return false;
  if (!window.isSecureContext || !navigator.clipboard?.writeText) {
    const copied = execCommandCopy(text);
    if (!copied) console.warn('TMT could not write the selected text to the clipboard');
    return copied;
  }
  navigator.clipboard.writeText(text).catch(() => {
    if (!execCommandCopy(text)) {
      console.warn('TMT could not write the selected text to the clipboard');
    }
  });
  return true;
}

let linkToastEl = null;
let linkToastTimer = null;
function showLinkToast(message) {
  if (!linkToastEl) {
    linkToastEl = document.createElement('div');
    linkToastEl.id = 'link-toast';
    document.body.appendChild(linkToastEl);
  }
  linkToastEl.textContent = message;
  linkToastEl.classList.add('visible');
  clearTimeout(linkToastTimer);
  linkToastTimer = setTimeout(() => {
    linkToastEl?.classList.remove('visible');
  }, 1200);
}

function resolveLinkAtElement(target) {
  const cellEl = target?.closest?.('.c');
  if (!cellEl || !screenEl.contains(cellEl)) return null;
  const rowEl = cellEl.closest('.row');
  const line = lineForRow(rowEl);
  const col = Number(cellEl.dataset.col);
  if (!line || !Number.isInteger(col)) return null;

  const cell = line[col];
  if (cell?.u) return sanitizeHttpUrl(cell.u);

  const lines = activeLines();
  const idx = lines.indexOf(line);
  if (idx >= 0) {
    let startIdx = idx;
    while (startIdx > 0 && lines[startIdx - 1]?.wrapped) startIdx -= 1;
    let endIdx = idx;
    while (endIdx < lines.length - 1 && lines[endIdx]?.wrapped) endIdx += 1;

    let combined = '';
    let targetOffset = -1;
    for (let li = startIdx; li <= endIdx; li += 1) {
      const l = lines[li];
      for (let c = 0; c < l.length; c += 1) {
        const cur = l[c];
        if (!cur || cur.c === '') continue;
        if (li === idx && c === col) targetOffset = combined.length;
        combined += (cur.a & 64) ? ' ' : cur.c;
      }
    }
    if (targetOffset >= 0 && /https?:\/\//i.test(combined)) {
      const re = /https?:\/\/[^\s<>"'`\]]+/gi;
      let match;
      while ((match = re.exec(combined)) !== null) {
        const cleaned = trimUrlTrailing(match[0]);
        if (targetOffset >= match.index && targetOffset < match.index + cleaned.length) {
          const valid = sanitizeHttpUrl(cleaned);
          if (valid) return valid;
        }
      }
    }
  }

  const direct = cellEl.dataset.url;
  return direct ? sanitizeHttpUrl(direct) : null;
}

// --- api ----------------------------------------------------------------------

async function api(method, path, body) {
  const res = await fetch(path, {
    method,
    headers: body === undefined ? undefined : { 'Content-Type': 'application/json' },
    body: body === undefined ? undefined : JSON.stringify(body),
  });
  if (!res.ok) {
    let message = `HTTP ${res.status}`;
    try {
      const payload = await res.json();
      message = payload?.error?.message ?? message;
    } catch {
      /* non-JSON error body */
    }
    const error = new Error(message);
    error.status = res.status;
    throw error;
  }
  if (res.status === 204) return null;
  return res.json();
}

// --- input path ---------------------------------------------------------------

function bytesToB64(bytes) {
  let binary = '';
  const CHUNK = 0x8000;
  for (let i = 0; i < bytes.length; i += CHUNK) {
    binary += String.fromCharCode.apply(null, bytes.subarray(i, i + CHUNK));
  }
  return btoa(binary);
}

function b64ToBytes(text) {
  const binary = atob(text);
  const bytes = new Uint8Array(binary.length);
  for (let i = 0; i < binary.length; i += 1) bytes[i] = binary.charCodeAt(i);
  return bytes;
}

function sendBytes(bytes) {
  if (!sessionId || exited || bytes.length === 0) return;
  outQueue.push(bytes);
  if (!outFlushScheduled) {
    outFlushScheduled = true;
    setTimeout(flushInput, INPUT_FLUSH_MS);
  }
}

function sendText(text) {
  if (text) sendBytes(UTF8.encode(text));
}

function flushInput() {
  outFlushScheduled = false;
  if (outQueue.length === 0) return;
  const merged = outQueue.length === 1 ? outQueue[0] : concatBytes(outQueue);
  outQueue = [];
  const id = sessionId;
  outChain = outChain.then(() =>
    api('POST', `/api/terminal/${id}/input`, { data: bytesToB64(merged) }).catch((err) => {
      if (exited) return;
      if (err.status === 404) handleExit({ code: null, signal: null });
      else showError(`Cannot reach the TMT backend — ${err.message}`);
    })
  );
}

function concatBytes(parts) {
  let total = 0;
  for (const part of parts) total += part.length;
  const out = new Uint8Array(total);
  let offset = 0;
  for (const part of parts) {
    out.set(part, offset);
    offset += part.length;
  }
  return out;
}

// --- key mapping --------------------------------------------------------------
// PTY mode is a pass-through: every key becomes the byte sequence a real
// terminal would send, and the shell's own echo draws it back to us.

function mapKey(event) {
  const key = event.key;
  const app = term.modes.applicationCursor;

  switch (key) {
    case 'Enter':
      return '\r';
    case 'Backspace':
      return '\x7f';
    case 'Tab':
      return event.shiftKey ? '\x1b[Z' : '\t';
    case 'Escape':
      return '\x1b';
    case 'ArrowUp':
      return app ? '\x1bOA' : '\x1b[A';
    case 'ArrowDown':
      return app ? '\x1bOB' : '\x1b[B';
    case 'ArrowRight':
      return app ? '\x1bOC' : '\x1b[C';
    case 'ArrowLeft':
      return app ? '\x1bOD' : '\x1b[D';
    case 'Home':
    case 'End':
      return homeEndSequence(key);
    case 'PageUp':
      return '\x1b[5~';
    case 'PageDown':
      return '\x1b[6~';
    case 'Insert':
      return '\x1b[2~';
    case 'Delete':
      return '\x1b[3~';
    case 'F1':
      return '\x1bOP';
    case 'F2':
      return '\x1bOQ';
    case 'F3':
      return '\x1bOR';
    case 'F4':
      return '\x1bOS';
    case 'F5':
      return '\x1b[15~';
    case 'F6':
      return '\x1b[17~';
    case 'F7':
      return '\x1b[18~';
    case 'F8':
      return '\x1b[19~';
    case 'F9':
      return '\x1b[20~';
    case 'F10':
      return '\x1b[21~';
    case 'F11':
      return '\x1b[23~';
    case 'F12':
      return '\x1b[24~';
    default:
      break;
  }

  if (key.length !== 1 || event.metaKey) return null;

  if (event.ctrlKey && !event.altKey) {
    if (key === ' ') return '\x00';
    const upper = key.toUpperCase().charCodeAt(0);
    if (upper >= 0x40 && upper <= 0x5f) return String.fromCharCode(upper - 0x40);
    return null;
  }
  if (event.altKey) return `\x1b${key}`;
  return key;
}

function handleKeydown(event) {
  if (composing || event.isComposing || event.keyCode === 229) return;
  if (!term || !sessionId) return;

  // Ctrl+Shift+V uses Chromium's native paste event. Plain Ctrl+V remains a
  // terminal control character, matching the requested shortcut scheme.
  if ((event.ctrlKey || event.metaKey) && event.shiftKey &&
      event.key.toLowerCase() === 'v') {
    return;
  }

  // Copy only with Ctrl+Shift+C. Plain Ctrl+C always reaches the terminal as
  // its normal interrupt character, even when terminal text is selected.
  if ((event.ctrlKey || event.metaKey) && event.shiftKey &&
      event.key.toLowerCase() === 'c') {
    const selection = selectedTerminalText();
    if (selection) copyTerminalSelection(selection);
    event.preventDefault();
    return;
  }
  if (!event.ctrlKey && !event.metaKey && !event.altKey && event.key.length === 1) {
    clearTerminalSelection();
  }

  const sequence = mapKey(event);
  if (sequence === null) return;
  event.preventDefault();
  sendText(sequence);
}

function handleText(text) {
  if (!text) return;
  clearTerminalSelection();
  if (term.modes.bracketedPaste) sendText(`\x1b[200~${text}\x1b[201~`);
  else sendText(text);
}

// --- session ------------------------------------------------------------------

async function createSession() {
  try {
    let launch = {};
    try { launch = await api('GET', '/api/launch/claim'); } catch { /* older server */ }
    const cwd = launch.cwd;
    const session = await api('POST', '/api/terminal', { cols, rows, ...(cwd ? { cwd } : {}) });
    sessionId = session.id;
    // The window may have been resized while the create call was in flight.
    await api('POST', `/api/terminal/${sessionId}/resize`, { cols, rows }).catch(() => {});
    openStream(lastSeq);
    if (launch.command) sendText(`${launch.command}\r`);
    overlayMode = null;
    setOverlay(null);
    focusInput();
  } catch (err) {
    showError(`Cannot reach the TMT backend — ${err.message}`);
  }
}

function openStream(since) {
  if (es) es.close();
  es = new EventSource(`/api/terminal/${sessionId}/stream?since=${since}`);

  es.onmessage = (event) => {
    try {
      const bytes = b64ToBytes(event.data);
      if (event.lastEventId) {
        const seq = Number(event.lastEventId);
        if (Number.isFinite(seq)) lastSeq = Math.max(lastSeq, seq);
      }
      term.feed(bytes);
    } catch (err) {
      console.error('stream decode failed', err);
    }
  };

  es.addEventListener('exit', (event) => {
    handleExit(JSON.parse(event.data));
  });

  es.onerror = () => {
    if (exited || !es) return;
    // EventSource retries automatically. Keep transient sleep/network outages
    // out of the shell buffer; the server records the closed stream in tmt.log.
  };
}

function handleExit({ code, signal }) {
  if (exited) return;
  exited = true;
  if (es) {
    es.close();
    es = null;
  }
  const label = signal ? `signal ${signal}` : `code ${code ?? 0}`;
  term.feed(`\r\n\x1b[2m[session ended — ${label}]\x1b[0m\r\n`);
  scheduleRender();
  overlayMode = 'ended';
  setOverlay('ended', `Session ended (${label}) — click for a new one`);
  inputEl.blur();
}

function showError(message) {
  overlayMode = 'error';
  setOverlay('error', message);
}

window.addEventListener('error', event => {
  if (event.error || event.message) showError(`TMT could not load: ${event.message || event.error.message}`);
});
window.addEventListener('unhandledrejection', event => {
  const reason = event.reason;
  showError(`TMT could not start: ${reason?.message || String(reason || 'unknown error')}`);
});

// A click anywhere on a dead session starts a fresh one.
async function restartSession() {
  if (!exited) return;
  exited = false;
  overlayMode = null;
  lastSeq = 0;
  renderedScrollback = [];
  scrollbackEl.innerHTML = '';
  if (sessionId) {
    await fetch(`/api/terminal/${sessionId}`, { method: 'DELETE', keepalive: true }).catch(() => {});
    sessionId = null;
  }
  term = new Terminal(cols, rows, terminalOptions());
  rebuildRows();
  scheduleRender();
  await createSession();
}

function terminalOptions() {
  return {
    maxScrollback: MAX_SCROLLBACK_DOM,
    onTitle: (title) => {
      document.title = title ? `${title} — TMT` : 'TMT — Time Mini Terminal';
    },
    onResponse: (text) => sendText(text),
    onChange: scheduleRender,
  };
}

// --- wiring -------------------------------------------------------------------

async function init() {
  await loadFonts();
  await waitForViewport();
  measure();
  applyGridVars();
  inputEl.focus(); // the terminal takes the keyboard straight away

  const grid = computeGrid();
  cols = grid.cols;
  rows = grid.rows;
  viewportEl.style.height = `${rows * rowH}px`;

  term = new Terminal(cols, rows, terminalOptions());
  rebuildRows();
  scheduleRender();

  inputEl.addEventListener('keydown', handleKeydown);
  document.addEventListener('contextmenu', (event) => event.preventDefault());
  inputEl.addEventListener('compositionstart', () => {
    composing = true;
  });
  inputEl.addEventListener('compositionend', (event) => {
    composing = false;
    handleText(event.data ?? '');
    inputEl.value = '';
  });
  inputEl.addEventListener('input', () => {
    if (composing) return;
    if (inputEl.value) {
      handleText(inputEl.value);
      inputEl.value = '';
    }
  });

  inputEl.addEventListener('paste', (event) => {
    event.preventDefault();
    const text = event.clipboardData?.getData('text/plain') ?? '';
    if (!text) return;
    clearTerminalSelection();
    if (term.modes.bracketedPaste) sendText(`\x1b[200~${text}\x1b[201~`);
    else sendText(text);
  });

  screenEl.addEventListener('mousedown', handleMouseDown);
  window.addEventListener('mousemove', handleMouseMove);
  window.addEventListener('mouseup', handleMouseUp);
  screenEl.addEventListener('wheel', handleWheel, { passive: false });
  screenEl.addEventListener('copy', (event) => {
    const text = selectedTerminalText();
    if (!text || !event.clipboardData) return;
    event.clipboardData.setData('text/plain', text);
    event.preventDefault();
  });
  screenEl.addEventListener('scroll', () => {
    if (term.screen === term.alt) screenEl.scrollTop = 0;
  });
  overlayEl.addEventListener('click', () => {
    if (exited) restartSession();
    else if (overlayMode === 'error') {
      overlayMode = null;
      setOverlay(null);
      createSession();
    }
  });

  // When the window returns, send keyboard focus straight to the terminal.
  window.addEventListener('focus', focusInput);

  const observer = new ResizeObserver(() => {
    clearTimeout(resizeTimer);
    resizeTimer = setTimeout(() => {
      measure();
      applyGridVars();
      fit();
    }, RESIZE_DEBOUNCE_MS);
  });
  observer.observe(screenEl);

  window.addEventListener('pagehide', () => {
    if (sessionId && !exited) {
      fetch(`/api/terminal/${sessionId}`, { method: 'DELETE', keepalive: true }).catch(() => {});
    }
  });

  document.addEventListener('paste', (event) => {
    // A paste aimed at the page (not the textarea) still belongs to the terminal.
    if (document.activeElement === inputEl) return;
    event.preventDefault();
    const text = event.clipboardData?.getData('text/plain') ?? '';
    if (text) handleText(text);
  });

  createSession();
}

// Do not start Bash at the temporary size of a newly created app window.
// Its very first prompt must use the same grid as all subsequent output.
function waitForViewport() {
  return new Promise((resolve) => {
    let previous = '';
    let changedAt = performance.now();
    const deadline = performance.now() + 5000;
    function check(now) {
      const width = screenEl.clientWidth;
      const height = screenEl.clientHeight;
      const size = `${width}:${height}:${window.devicePixelRatio}`;
      if (size !== previous) {
        previous = size;
        changedAt = now;
      }
      if ((width > 0 && height > 0 && now - changedAt >= RESIZE_DEBOUNCE_MS) || now >= deadline) resolve();
      else requestAnimationFrame(check);
    }
    requestAnimationFrame(check);
  });
}

async function loadFonts() {
  if (!document.fonts) return;
  try {
    await Promise.race([Promise.all([
      document.fonts.load('400 15px "TMOS Mono"', 'M0'),
      document.fonts.load('700 15px "TMOS Mono"', 'M0'),
      document.fonts.load('400 15px "Kanit"', 'กู'),
    ]).then(() => document.fonts.ready), new Promise(resolve => setTimeout(resolve, 3000))]);
  } catch {
    // Keep the browser's monospace fallback if a bundled font cannot load.
  }
}

function handleWheel(event) {
  if (!term || term.screen !== term.alt) return;
  event.preventDefault();
  if (!event.deltaY) return;
  const steps = Math.min(5, Math.max(1, Math.round(Math.abs(event.deltaY) / (event.deltaMode === 1 ? 1 : 40))));
  if (term.modes.mouseTracking) {
    const rect = viewportEl.getBoundingClientRect();
    const x = Math.min(cols, Math.max(1, Math.floor((event.clientX - rect.left) / colW) + 1));
    const y = Math.min(rows, Math.max(1, Math.floor((event.clientY - rect.top) / rowH) + 1));
    const button = (event.deltaY < 0 ? 64 : 65) + (event.shiftKey ? 4 : 0)
      + (event.altKey ? 8 : 0) + (event.ctrlKey ? 16 : 0);
    const sequence = term.modes.mouseSgr
      ? `\x1b[<${button};${x};${y}M`
      : (x < 224 && y < 224 ? `\x1b[M${String.fromCharCode(32 + button, 32 + x, 32 + y)}` : '');
    sendText(sequence.repeat(steps));
  } else {
    const direction = event.deltaY < 0 ? 'A' : 'B';
    sendText(`\x1b${term.modes.applicationCursor ? 'O' : '['}${direction}`.repeat(steps));
  }
}

function mouseCell(event) {
  const rect = viewportEl.getBoundingClientRect();
  return {
    x: Math.min(cols, Math.max(1, Math.floor((event.clientX - rect.left) / colW) + 1)),
    y: Math.min(rows, Math.max(1, Math.floor((event.clientY - rect.top) / rowH) + 1)),
  };
}

function mouseOptions(event, sgr = term.modes.mouseSgr) {
  return {
    sgr,
    shiftKey: event.shiftKey,
    altKey: event.altKey,
    ctrlKey: event.ctrlKey,
  };
}

function reportsMouse() {
  return Boolean(term && term.screen === term.alt && term.modes.mouseTracking);
}

let pendingLinkUrl = null;

function handleMouseDown(event) {
  pointerStart = { x: event.clientX, y: event.clientY };
  pointerDragged = false;
  lastMouseCell = null;
  pendingLinkUrl = null;

  if (reportsMouse() && !event.shiftKey) {
    const { x, y } = mouseCell(event);
    const sequence = encodeMouseButton(event.button, true, x, y, mouseOptions(event));
    if (!sequence) return;
    event.preventDefault();
    mousePress = { button: event.button, sgr: term.modes.mouseSgr };
    lastMouseCell = { x, y };
    sendText(sequence);
    return;
  }
  if (event.button !== 0) return;
  pendingLinkUrl = resolveLinkAtElement(event.target);
  const point = cellForPointer(event);
  if (!point) return;
  window.getSelection()?.removeAllRanges();
  terminalSelection = { start: point, end: point, text: '' };
  selectionDragging = true;
  paintTerminalSelection();
  event.preventDefault();
}

function handleMouseMove(event) {
  if (pointerStart && !pointerDragged) {
    pointerDragged = Math.hypot(event.clientX - pointerStart.x, event.clientY - pointerStart.y) > 4;
  }

  if (selectionDragging) {
    if (pointerDragged) updateTerminalSelection(cellForPointer(event));
    return;
  }

  if (!reportsMouse()) return;
  const mode = term.modes.mouseTracking;
  if (mode !== 1003 && !(mode === 1002 && mousePress !== null)) return;

  const { x, y } = mouseCell(event);
  if (lastMouseCell?.x === x && lastMouseCell?.y === y) return;
  const sequence = encodeMouseMotion(mousePress?.button ?? null, x, y, mouseOptions(event));
  if (sequence) sendText(sequence);
  lastMouseCell = { x, y };
  if (mousePress !== null) event.preventDefault();
}

function handleMouseUp(event) {
  if (mousePress !== null) {
    const { x, y } = mouseCell(event);
    const sequence = encodeMouseButton(
      mousePress.button,
      false,
      x,
      y,
      mouseOptions(event, mousePress.sgr),
    );
    if (sequence) sendText(sequence);
    mousePress = null;
    lastMouseCell = null;
  }

  if (!pointerStart) return;
  pointerStart = null;
  const dragged = pointerDragged;
  pointerDragged = false;
  const linkUrl = pendingLinkUrl;
  pendingLinkUrl = null;
  if (selectionDragging) {
    if (dragged) updateTerminalSelection(cellForPointer(event));
    selectionDragging = false;
    if (!dragged) {
      clearTerminalSelection();
      if (linkUrl) {
        copyTerminalSelection(linkUrl);
        showLinkToast('Copied link');
      }
    }
    focusInput({ allowSelection: true });
    return;
  }
  if (exited) restartSession();
  else focusInput({ allowSelection: true });
}

init().catch(error => showError(`TMT could not start: ${error?.message || String(error)}`));
