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
const mobileBarEl = document.getElementById('mobile-bar');
const mobileCtrlEl = document.getElementById('mobile-ctrl');
const mobileShiftEl = document.getElementById('mobile-shift');
const mobileCopyEl = document.getElementById('mobile-copy');
const mobileSelectEl = document.getElementById('mobile-select');
const clipModalEl = document.getElementById('clip-modal');
const clipTitleEl = document.getElementById('clip-title');
const clipTextEl = document.getElementById('clip-text');
const clipPrimaryEl = document.getElementById('clip-primary');
const clipCloseEl = document.getElementById('clip-close');
const clipCancelEl = document.getElementById('clip-cancel');

let ctrlArmed = false;
function setCtrlArmed(next) {
  ctrlArmed = Boolean(next);
  if (mobileCtrlEl) mobileCtrlEl.setAttribute('aria-pressed', ctrlArmed ? 'true' : 'false');
}

let shiftArmed = false;
function setShiftArmed(next) {
  shiftArmed = Boolean(next);
  if (mobileShiftEl) mobileShiftEl.setAttribute('aria-pressed', shiftArmed ? 'true' : 'false');
}

let selectMode = false;
function setSelectMode(next) {
  selectMode = Boolean(next);
  screenEl.classList.toggle('select-mode', selectMode);
  if (mobileSelectEl) mobileSelectEl.setAttribute('aria-pressed', selectMode ? 'true' : 'false');
  if (selectMode) inputEl.blur();
}

let clipMode = null; // 'copy' | 'paste' | null
let pinnedToBottom = true;
let syncingViewport = false;
let lastVVHeight = window.visualViewport ? window.visualViewport.height : window.innerHeight;

function charToCtrl(ch) {
  const code = ch.toUpperCase().charCodeAt(0);
  if (code >= 64 && code <= 95) return String.fromCharCode(code - 64);
  if (ch === '/') return '\x1f';
  if (ch === ' ') return '\x00';
  return null;
}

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

let hasOutput = false;
let lastCursorX = -1;
let lastCursorY = -1;
let cursorSolidTimer = null;

function renderCursor() {
  const show = hasOutput && term.modes.cursorVisible;
  if (!show) {
    cursorEl.style.display = 'none';
    return;
  }

  const line = term.screen.lines[term.y];
  const cell = line?.[term.x];
  const wide = line?.[term.x + 1]?.spacer === true;
  const ch = (!cell || cell.c === '' || (cell.a & 64)) ? ' ' : cell.c;

  cursorEl.style.left = `${term.x * colW}px`;
  cursorEl.style.top = `${term.y * rowH}px`;
  cursorEl.style.width = `${(wide ? 2 : 1) * colW}px`;
  cursorEl.textContent = ch;
  cursorEl.style.display = 'block';

  if (term.x !== lastCursorX || term.y !== lastCursorY) {
    lastCursorX = term.x;
    lastCursorY = term.y;
    cursorEl.classList.add('solid');
    clearTimeout(cursorSolidTimer);
    cursorSolidTimer = setTimeout(() => {
      cursorEl.classList.remove('solid');
    }, 400);
  }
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
  if (exited || overlayMode === 'error' || clipMode || selectMode) return;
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
  // On plain HTTP (non-secure context) navigator.clipboard is unavailable or
  // rejects asynchronously after the user gesture expires. Run execCommand
  // synchronously inside the user gesture so mobile and HTTP copy work.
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

let copyFeedbackTimer = null;
function flashCopyButton(label = 'Copied') {
  if (!mobileCopyEl) return;
  mobileCopyEl.textContent = label;
  clearTimeout(copyFeedbackTimer);
  copyFeedbackTimer = setTimeout(() => {
    mobileCopyEl.textContent = 'Copy';
  }, 1100);
}

function recentTerminalText(maxLines = 80) {
  if (!term) return '';
  const all = activeLines();
  const slice = all.slice(-maxLines);
  const out = [];
  for (const line of slice) {
    let s = '';
    for (let i = 0; i < line.length; i += 1) {
      const cell = line[i];
      if (!cell || cell.c === '') continue;
      s += (cell.a & 64) ? ' ' : cell.c;
    }
    out.push(s.replace(/[ \t]+$/, ''));
  }
  while (out.length && out[out.length - 1] === '') out.pop();
  return out.join('\n');
}

function openClipModal(mode, initialText = '') {
  if (!clipModalEl || !clipTextEl) return;
  clipMode = mode;
  clipTitleEl.textContent = mode === 'copy' ? 'Copy Terminal Text' : 'Paste to Terminal';
  clipPrimaryEl.textContent = mode === 'copy' ? 'Copy' : 'Send';
  clipTextEl.readOnly = mode === 'copy';
  clipTextEl.value = initialText;
  clipModalEl.classList.remove('hidden');
  requestAnimationFrame(() => {
    clipTextEl.focus({ preventScroll: true });
    if (mode === 'copy') {
      clipTextEl.scrollTop = clipTextEl.scrollHeight;
    }
  });
}

function closeClipModal() {
  if (!clipModalEl) return;
  clipMode = null;
  clipModalEl.classList.add('hidden');
  focusInput({ allowSelection: true });
}

function linePlainText(line) {
  let text = '';
  for (let i = 0; i < line.length; i += 1) {
    const cell = line[i];
    if (!cell || cell.c === '') continue;
    text += (cell.a & 64) ? ' ' : cell.c;
  }
  return text;
}

function resolveLinkAtElement(target) {
  const cellEl = target?.closest?.('.c');
  if (!cellEl || !screenEl.contains(cellEl)) return null;
  const rowEl = cellEl.closest('.row');
  const line = lineForRow(rowEl);
  const col = Number(cellEl.dataset.col);
  if (!line || !Number.isInteger(col)) return null;

  // 1) Explicit OSC 8 hyperlink on the cell always wins.
  const cell = line[col];
  if (cell?.u) return sanitizeHttpUrl(cell.u);

  // 2) Combine soft-wrapped logical line around this row to catch wrapped URLs.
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

function openLinkNewTab(url) {
  const valid = sanitizeHttpUrl(url);
  if (!valid) return false;
  window.open(valid, '_blank', 'noopener,noreferrer');
  return true;
}

function clampScreenScroll() {
  if (alternateActive) {
    if (screenEl.scrollTop !== 0) screenEl.scrollTop = 0;
    return;
  }
  const maxScroll = Math.max(0, screenEl.scrollHeight - screenEl.clientHeight);
  if (screenEl.scrollTop < 0) screenEl.scrollTop = 0;
  else if (screenEl.scrollTop > maxScroll) screenEl.scrollTop = maxScroll;
}

function scrollToBottomOrCursor({ force = false } = {}) {
  if (alternateActive) {
    screenEl.scrollTop = 0;
    return;
  }
  const maxScroll = Math.max(0, screenEl.scrollHeight - screenEl.clientHeight);
  if (force || pinnedToBottom) {
    screenEl.scrollTop = maxScroll;
    return;
  }
  if (term) {
    const cursorBottom = scrollbackEl.offsetHeight + (term.y + 2) * rowH;
    const viewBottom = screenEl.scrollTop + screenEl.clientHeight;
    if (cursorBottom > viewBottom) {
      screenEl.scrollTop = Math.min(maxScroll, cursorBottom - screenEl.clientHeight);
    }
  }
  clampScreenScroll();
}

// --- api ----------------------------------------------------------------------

async function api(method, path, body) {
  const res = await fetch('/tmt' + path, {
    method,
    headers: {
      'X-TMSystem-Request': '1',
      ...(body === undefined ? {} : { 'Content-Type': 'application/json' }),
    },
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
    api('POST', `/api/terminal/${id}/input`, { data: bytesToB64(merged) }).catch(() => {
      if (exited) return;
      handleExit({ code: null, signal: null });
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

  // Apply sticky mobile CTRL / SHIFT modifiers to keydown events too.
  const effectiveCtrl = event.ctrlKey || ctrlArmed;
  const effectiveShift = event.shiftKey || shiftArmed;

  // Ctrl+Shift+V uses Chromium's native paste event. Plain Ctrl+V remains a
  // terminal control character, matching the requested shortcut scheme.
  if ((effectiveCtrl || event.metaKey) && effectiveShift &&
      event.key.toLowerCase() === 'v') {
    setCtrlArmed(false);
    setShiftArmed(false);
    focusInput({ allowSelection: true });
    return;
  }

  // Copy only with Ctrl+Shift+C. Plain Ctrl+C always reaches the terminal as
  // its normal interrupt character, even when terminal text is selected.
  if ((effectiveCtrl || event.metaKey) && effectiveShift &&
      event.key.toLowerCase() === 'c') {
    setCtrlArmed(false);
    setShiftArmed(false);
    const selection = selectedTerminalText();
    if (selection) copyTerminalSelection(selection);
    event.preventDefault();
    return;
  }
  if (!effectiveCtrl && !event.metaKey && !event.altKey && event.key.length === 1) {
    clearTerminalSelection();
  }

  const syntheticEvent = (ctrlArmed || shiftArmed)
    ? {
      key: (shiftArmed && !event.shiftKey && event.key.length === 1) ? event.key.toUpperCase() : event.key,
      ctrlKey: effectiveCtrl,
      shiftKey: effectiveShift,
      altKey: event.altKey,
      metaKey: event.metaKey,
    }
    : event;
  const sequence = mapKey(syntheticEvent);
  if (sequence === null) return;
  if (ctrlArmed) setCtrlArmed(false);
  if (shiftArmed) setShiftArmed(false);
  event.preventDefault();
  sendText(sequence);
}

function handleText(text, { fromPaste = false } = {}) {
  if (!text) return;
  clearTerminalSelection();
  if (ctrlArmed && shiftArmed && text.length === 1) {
    const lower = text.toLowerCase();
    setCtrlArmed(false);
    setShiftArmed(false);
    if (lower === 'c') {
      const sel = selectedTerminalText();
      if (sel) {
        copyTerminalSelection(sel);
        flashCopyButton('Copied');
      }
      return;
    }
    if (lower === 'v') {
      openClipModal('paste', '');
      return;
    }
  }
  if (ctrlArmed) {
    const ctrl = charToCtrl(text[0]);
    setCtrlArmed(false);
    setShiftArmed(false);
    if (ctrl !== null) {
      sendText(ctrl);
      if (text.length > 1) sendText(text.slice(1));
      return;
    }
  }
  let out = text;
  if (shiftArmed) {
    setShiftArmed(false);
    out = text[0].toUpperCase() + text.slice(1);
  }
  if (fromPaste && term.modes.bracketedPaste) sendText(`\x1b[200~${out}\x1b[201~`);
  else sendText(out);
}

// --- session ------------------------------------------------------------------

async function createSession() {
  try {
    const urlParams = new URLSearchParams(window.location.search);
    const querySession = urlParams.get('session');

    if (querySession) {
      try {
        const session = await api('GET', `/api/terminal/${encodeURIComponent(querySession)}`);
        sessionId = session.id;
        await api('POST', `/api/terminal/${sessionId}/resize`, { cols, rows }).catch(() => {});
        openStream(0);
        overlayMode = null;
        setOverlay(null);
        focusInput();
        return;
      } catch (err) {
        handleExit({ code: 0 });
        return;
      }
    }

    let launch = {};
    const queryCwd = urlParams.get('cwd');
    const queryCmd = urlParams.get('command');

    if (queryCwd || queryCmd) {
      launch = { cwd: queryCwd || undefined, command: queryCmd || undefined };
    } else {
      try { launch = await api('GET', '/api/launch/claim'); } catch { /* older server */ }
    }
    const cwd = launch.cwd;
    const session = await api('POST', '/api/terminal', { cols, rows, ...(cwd ? { cwd } : {}) });
    sessionId = session.id;
    try {
      const nextUrl = new URL(window.location.href);
      nextUrl.searchParams.set('session', sessionId);
      window.history.replaceState(null, '', nextUrl.pathname + nextUrl.search);
    } catch {}
    // The window may have been resized while the create call was in flight.
    await api('POST', `/api/terminal/${sessionId}/resize`, { cols, rows }).catch(() => {});
    openStream(lastSeq);
    if (launch.command) sendText(`${launch.command}\r`);
    overlayMode = null;
    setOverlay(null);
    focusInput();
  } catch (err) {
    handleExit({ code: null, signal: null });
  }
}

function openStream(since) {
  if (es) es.close();
  es = new EventSource(`/tmt/api/terminal/${sessionId}/stream?since=${since}`);

  es.onmessage = (event) => {
    try {
      const bytes = b64ToBytes(event.data);
      if (event.lastEventId) {
        const seq = Number(event.lastEventId);
        if (Number.isFinite(seq)) lastSeq = Math.max(lastSeq, seq);
      }
      hasOutput = true;
      term.feed(bytes);
    } catch (err) {
      console.error('stream decode failed', err);
    }
  };

  es.addEventListener('exit', (event) => {
    handleExit(JSON.parse(event.data));
  });

  es.onerror = async () => {
    if (exited || !es || !sessionId) return;
    try {
      await api('GET', `/api/terminal/${encodeURIComponent(sessionId)}`);
    } catch {
      handleExit({ code: 0, signal: 'SIGTERM' });
    }
  };
}

function handleExit({ code, signal }) {
  if (exited) return;
  exited = true;
  if (es) {
    es.close();
    es = null;
  }
  const currentId = sessionId;
  sessionId = null;
  if (currentId) {
    fetch(`/tmt/api/terminal/${currentId}`, { method: 'DELETE', headers: { 'X-TMSystem-Request': '1' }, keepalive: true }).catch(() => {});
  }
  inputEl.blur();

  try {
    window.close();
  } catch {}
  try {
    window.open('', '_self');
    window.close();
  } catch {}
}

function showError() {
  handleExit({ code: null, signal: null });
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
  hasOutput = false;
  lastCursorX = -1;
  lastCursorY = -1;
  overlayMode = null;
  lastSeq = 0;
  renderedScrollback = [];
  scrollbackEl.innerHTML = '';
  if (sessionId) {
    await fetch(`/tmt/api/terminal/${sessionId}`, { method: 'DELETE', headers: { 'X-TMSystem-Request': '1' }, keepalive: true }).catch(() => {});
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
      document.title = title ? `${title} — Terminal` : 'Terminal';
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
  document.addEventListener('contextmenu', (event) => {
    if (clipMode || selectMode) return;
    event.preventDefault();
  });
  inputEl.addEventListener('compositionstart', () => {
    composing = true;
  });
  inputEl.addEventListener('compositionend', (event) => {
    composing = false;
    handleText(event.data ?? '');
    inputEl.value = '';
  });
  inputEl.addEventListener('beforeinput', (event) => {
    if (composing || !term || !sessionId) return;
    if (event.inputType === 'deleteContentBackward' && !inputEl.value) {
      event.preventDefault();
      sendText('\x7f');
    } else if ((event.inputType === 'insertLineBreak' || event.inputType === 'insertParagraph') && !inputEl.value) {
      event.preventDefault();
      sendText('\r');
    }
  });
  inputEl.addEventListener('input', () => {
    if (composing) return;
    if (inputEl.value) {
      handleText(inputEl.value);
      inputEl.value = '';
    }
  });
  inputEl.addEventListener('focus', () => {
    if (!alternateActive) {
      requestAnimationFrame(() => scrollToBottomOrCursor());
    }
  });

  const handlePasteEvent = (event) => {
    if (clipMode) return;
    if (!term || !sessionId || exited) return;
    event.preventDefault();
    const text = event.clipboardData?.getData('text/plain') ?? '';
    if (text) {
      handleText(text, { fromPaste: true });
    }
    focusInput({ allowSelection: true });
    requestAnimationFrame(() => focusInput({ allowSelection: true }));
  };
  inputEl.addEventListener('paste', handlePasteEvent);
  document.addEventListener('paste', (event) => {
    if (clipMode || event.target === inputEl) return;
    handlePasteEvent(event);
  });

  if (clipModalEl) {
    clipCloseEl?.addEventListener('click', closeClipModal);
    clipCancelEl?.addEventListener('click', closeClipModal);
    clipModalEl.addEventListener('click', (event) => {
      if (event.target === clipModalEl) closeClipModal();
    });
    clipPrimaryEl?.addEventListener('click', () => {
      if (clipMode === 'copy') {
        const start = clipTextEl.selectionStart ?? 0;
        const end = clipTextEl.selectionEnd ?? 0;
        const chosen = end > start ? clipTextEl.value.slice(start, end) : clipTextEl.value;
        if (chosen && copyTerminalSelection(chosen)) {
          flashCopyButton('Copied');
        }
        closeClipModal();
      } else if (clipMode === 'paste') {
        const text = clipTextEl.value;
        closeClipModal();
        if (text) handleText(text, { fromPaste: true });
      }
    });
  }

  screenEl.addEventListener('pointerdown', handleMouseDown);
  window.addEventListener('pointermove', handleMouseMove);
  window.addEventListener('pointerup', handleMouseUp);
  screenEl.addEventListener('wheel', handleWheel, { passive: false });
  screenEl.addEventListener('copy', (event) => {
    const text = selectedTerminalText();
    if (!text || !event.clipboardData) return;
    event.clipboardData.setData('text/plain', text);
    event.preventDefault();
  });
  screenEl.addEventListener('scroll', () => {
    if (term.screen === term.alt) {
      screenEl.scrollTop = 0;
      return;
    }
    clampScreenScroll();
    if (!syncingViewport) {
      const maxScroll = Math.max(0, screenEl.scrollHeight - screenEl.clientHeight);
      pinnedToBottom = (maxScroll - screenEl.scrollTop) < rowH * 3;
    }
  });
  overlayEl.addEventListener('click', () => {
    if (exited) {
      try { window.close(); } catch {}
    } else if (overlayMode === 'error') {
      overlayMode = null;
      setOverlay(null);
      createSession();
    }
  });

  // When the window returns, send keyboard focus straight to the terminal.
  window.addEventListener('focus', focusInput);

  // Mobile touch tap-to-focus & link open (without breaking vertical scroll or select mode).
  let touchStartX = null;
  let touchStartY = null;
  let touchMoved = false;
  let touchTarget = null;
  screenEl.addEventListener('touchstart', (ev) => {
    if (ev.touches.length !== 1) return;
    touchStartX = ev.touches[0].clientX;
    touchStartY = ev.touches[0].clientY;
    touchMoved = false;
    touchTarget = ev.target;
  }, { passive: true });
  screenEl.addEventListener('touchmove', (ev) => {
    if (touchStartY !== null && ev.touches.length === 1) {
      const dx = Math.abs(ev.touches[0].clientX - touchStartX);
      const dy = Math.abs(ev.touches[0].clientY - touchStartY);
      if (dx > 10 || dy > 10) touchMoved = true;
    }
  }, { passive: true });
  screenEl.addEventListener('touchend', (ev) => {
    const moved = touchMoved;
    const target = touchTarget || ev.target;
    touchStartX = null;
    touchStartY = null;
    touchTarget = null;
    if (moved || selectMode || clipMode) return;
    const url = resolveLinkAtElement(target);
    if (url) {
      openLinkNewTab(url);
      return;
    }
    focusInput({ allowSelection: true });
    scrollToBottomOrCursor();
  }, { passive: true });

  // Mobile extra-key toolbar (ESC, TAB, sticky CTRL/SHIFT, arrows, symbols, Copy, Paste, Sel, zoom).
  if (mobileBarEl) {
    const ARROW_MAP = { up: 'A', down: 'B', right: 'C', left: 'D' };
    const KEY_MAP = {
      esc: '\x1b',
      tab: '\t',
      pipe: '|',
      slash: '/',
      dash: '-',
    };
    let currentFontPx = parseFloat(getComputedStyle(document.documentElement).getPropertyValue('--term-font')) || 13;
    const applyFontSize = (px) => {
      currentFontPx = Math.max(10, Math.min(22, px));
      document.documentElement.style.setProperty('--term-font', `${currentFontPx}px`);
      document.documentElement.style.setProperty('--row-h', `${Math.round(currentFontPx * 1.46)}px`);
      measure();
      applyGridVars();
      fit();
    };
    const handleBarKey = (key) => {
      if (key === 'ctrl') {
        setCtrlArmed(!ctrlArmed);
        focusInput({ allowSelection: true });
        return;
      }
      if (key === 'shift') {
        setShiftArmed(!shiftArmed);
        focusInput({ allowSelection: true });
        return;
      }
      if (key === 'select') {
        setSelectMode(!selectMode);
        if (!selectMode) focusInput({ allowSelection: true });
        return;
      }
      if (key === 'copy') {
        const selected = selectedTerminalText();
        if (selected) {
          if (copyTerminalSelection(selected)) flashCopyButton('Copied');
          if (selectMode) setSelectMode(false);
          focusInput({ allowSelection: true });
        } else {
          openClipModal('copy', recentTerminalText(80));
        }
        return;
      }
      if (key === 'paste') {
        if (window.isSecureContext && navigator.clipboard?.readText) {
          navigator.clipboard.readText().then((clip) => {
            if (clip) handleText(clip, { fromPaste: true });
            else openClipModal('paste', '');
          }).catch(() => openClipModal('paste', ''));
        } else {
          openClipModal('paste', '');
        }
        return;
      }
      if (key === 'font-dec') {
        applyFontSize(currentFontPx - 1);
        focusInput({ allowSelection: true });
        return;
      }
      if (key === 'font-inc') {
        applyFontSize(currentFontPx + 1);
        focusInput({ allowSelection: true });
        return;
      }
      if (key === 'tab') {
        clearTerminalSelection();
        const seq = shiftArmed ? '\x1b[Z' : '\t';
        setShiftArmed(false);
        setCtrlArmed(false);
        sendText(seq);
        focusInput({ allowSelection: true });
        return;
      }
      if (ARROW_MAP[key]) {
        clearTerminalSelection();
        const dir = ARROW_MAP[key];
        let seq;
        if (ctrlArmed && shiftArmed) seq = `\x1b[1;6${dir}`;
        else if (ctrlArmed) seq = `\x1b[1;5${dir}`;
        else if (shiftArmed) seq = `\x1b[1;2${dir}`;
        else seq = `\x1b${term?.modes.applicationCursor ? 'O' : '['}${dir}`;
        setCtrlArmed(false);
        setShiftArmed(false);
        sendText(seq);
        focusInput({ allowSelection: true });
        return;
      }
      if (KEY_MAP[key]) {
        clearTerminalSelection();
        const raw = KEY_MAP[key];
        if (ctrlArmed) {
          const ctrl = charToCtrl(raw);
          setCtrlArmed(false);
          setShiftArmed(false);
          sendText(ctrl ?? raw);
        } else {
          setShiftArmed(false);
          sendText(raw);
        }
        focusInput({ allowSelection: true });
      }
    };

    mobileBarEl.addEventListener('pointerdown', (ev) => {
      const btn = ev.target.closest('button[data-key]');
      if (!btn) return;
      // Keep focus on inputEl so the virtual keyboard does not dismiss on toolbar taps,
      // except for buttons that open the clipboard modal or toggle select mode.
      const key = btn.dataset.key;
      if (key !== 'copy' && key !== 'paste' && key !== 'select') {
        ev.preventDefault();
      }
    });
    mobileBarEl.addEventListener('click', (ev) => {
      const btn = ev.target.closest('button[data-key]');
      if (!btn) return;
      handleBarKey(btn.dataset.key);
    });
  }

  // Keep terminal and mobile key bar locked inside visualViewport (prevents
  // off-screen pan and auto-scrolls when the virtual keyboard appears).
  const syncViewport = () => {
    syncingViewport = true;
    const vv = window.visualViewport;
    const height = Math.max(120, Math.round(vv ? vv.height : window.innerHeight));
    const offsetTop = Math.max(0, Math.round(vv ? vv.offsetTop : 0));
    const shrank = height < lastVVHeight - 40;
    lastVVHeight = height;

    document.documentElement.style.setProperty('--vv-top', `${offsetTop}px`);
    document.documentElement.style.setProperty('--vv-height', `${height}px`);
    if (window.scrollX !== 0 || window.scrollY !== 0) window.scrollTo(0, 0);

    clampScreenScroll();
    if (shrank || pinnedToBottom) {
      scrollToBottomOrCursor({ force: pinnedToBottom });
    }
    requestAnimationFrame(() => {
      clampScreenScroll();
      if (shrank || pinnedToBottom) {
        scrollToBottomOrCursor({ force: pinnedToBottom });
      }
      syncingViewport = false;
    });
  };
  if (window.visualViewport) {
    window.visualViewport.addEventListener('resize', syncViewport);
    window.visualViewport.addEventListener('scroll', syncViewport);
  }
  window.addEventListener('resize', syncViewport);
  syncViewport();

  const observer = new ResizeObserver(() => {
    const keepBottom = pinnedToBottom;
    clearTimeout(resizeTimer);
    resizeTimer = setTimeout(() => {
      measure();
      applyGridVars();
      fit();
      if (keepBottom && !alternateActive) {
        scrollToBottomOrCursor({ force: true });
      } else {
        clampScreenScroll();
      }
    }, RESIZE_DEBOUNCE_MS);
  });
  observer.observe(screenEl);

  window.addEventListener('pagehide', () => {
    // Keep terminal session running in the background when the browser tab is closed:
    // fetch(`/tmt/api/terminal/${sessionId}`, { method: 'DELETE', headers: { 'X-TMSystem-Request': '1' }, keepalive: true }).catch(() => {});
    if (es) {
      es.close();
      es = null;
    }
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
      document.fonts.load('400 15px "TMT Noto Mono"', 'M0'),
      document.fonts.load('700 15px "TMT Noto Mono"', 'M0'),
      document.fonts.load('400 15px "TMT Noto Thai"', 'กู'),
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
  if (event.pointerType === 'touch' || selectMode || clipMode) return;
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
  if (event.pointerType === 'touch') return;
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
  if (event.pointerType === 'touch') return;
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
        openLinkNewTab(linkUrl);
        return;
      }
    }
    focusInput({ allowSelection: true });
    return;
  }
  if (exited) restartSession();
  else focusInput({ allowSelection: true });
}

init().catch(error => showError(`TMT could not start: ${error?.message || String(error)}`));
