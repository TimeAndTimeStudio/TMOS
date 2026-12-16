// Owner: Time And Time Studio
// Date: 2026-10-11 19:30 +0700

import { createVideoPlayer, createAudioPlayer, createZoomableImage } from './media.js?v=2';
import { sessionId as windowSessionId } from './window-session.js';
import { enhanceSelect } from './custom-select.js';
import { RenameHistory, renameSelectionEnd } from './rename-history.mjs';
import { groupLaunchEntries, revealFiles } from './reveal-files.mjs';
import { initHorizontalScrollbar } from './hscroll.js';

const $ = (sel) => document.querySelector(sel);

const els = {
  breadcrumb: $('#breadcrumb'),
  pathInput: $('#pathInput'),
  searchInput: $('#searchInput'),
  searchBtn: $('#searchBtn'),
  upBtn: $('#upBtn'),
  fileRows: $('#fileRows'),
  fileTable: $('#fileTable'),
  sortSelect: $('#sortSelect'),
  gridWrap: $('#gridWrap'),
  viewToggleBtn: $('#viewToggleBtn'),
  emptyState: $('#emptyState'),
  loadingState: $('#loadingState'),
  errorState: $('#errorState'),
  tableWrap: $('#tableWrap'),
  selectionSummary: $('#selectionSummary'),
  openBtn: $('#openBtn'),
  copyPathBtn: $('#copyPathBtn'),
  terminalBtn: $('#terminalBtn'),
  fileContextMenu: $('#fileContextMenu'),
  createModal: $('#createModal'),
  createForm: $('#createForm'),
  createTitle: $('#createTitle'),
  createName: $('#createName'),
  createCancelBtn: $('#createCancelBtn'),
  createConfirmBtn: $('#createConfirmBtn'),
  archiveModal: $('#archiveModal'),
  archiveForm: $('#archiveForm'),
  archiveName: $('#archiveName'),
  archiveFormat: $('#archiveFormat'),
  archiveSelectionSummary: $('#archiveSelectionSummary'),
  archiveExtension: $('#archiveExtension'),
  archiveCancelBtn: $('#archiveCancelBtn'),
  archiveConfirmBtn: $('#archiveConfirmBtn'),
  deleteBtn: $('#deleteBtn'),
  clearSelectionBtn: $('#clearSelectionBtn'),
  undoBtn: $('#undoBtn'),
  redoBtn: $('#redoBtn'),
  previewPanel: $('#previewPanel'),
  previewTitle: $('#previewTitle'),
  previewBody: $('#previewBody'),
  previewCloseBtn: $('#previewCloseBtn'),
  renameModal: $('#renameModal'),
  renameFrom: $('#renameFrom'),
  renameInput: $('#renameInput'),
  renameCancelBtn: $('#renameCancelBtn'),
  renameConfirmBtn: $('#renameConfirmBtn'),
  deleteModal: $('#deleteModal'),
  deleteMessage: $('#deleteMessage'),
  deleteCancelBtn: $('#deleteCancelBtn'),
  deleteConfirmBtn: $('#deleteConfirmBtn'),
  quickLinks: $('#quickLinks'),
  chooserFilterRow: $('#chooserFilterRow'),
  chooserFilterText: $('#chooserFilterText'),
  chooserNameWrap: $('#chooserNameWrap'),
  chooserName: $('#chooserName'),
  extractOverlay: $('#extractOverlay'),
  extractProgress: $('#extractProgress'),
  extractPercent: $('#extractPercent'),
  extractDetails: $('#extractDetails'),
  operationTitle: $('#operationTitle'),
  conflictModal: $('#conflictModal'),
  conflictMessage: $('#conflictMessage'),
  conflictCancelBtn: $('#conflictCancelBtn'),
  conflictSeparateBtn: $('#conflictSeparateBtn'),
  conflictOverwriteBtn: $('#conflictOverwriteBtn'),
  guideModal: $('#guideModal'),
  guideCloseBtn: $('#guideCloseBtn'),
  guideFrame: $('#guideFrame'),
};

const fileHScroll = initHorizontalScrollbar({
  scroller: els.tableWrap,
  rail: $('#fileHScroll'),
  thumb: $('#fileHScrollThumb'),
});

let currentPath = null;
const renameHistory = new RenameHistory((from, to) => apiPost('/api/fs/rename', { from, to }));
let renameHistoryBusy = false;
let downloadsPath = null;
let entries = [];
let allEntries = [];
let baseEntries = [];
let selectedIndex = -1;
let selectedIndices = new Set();
let dragSelection = null;
let suppressClickAfterDrag = false;
const CLIPBOARD_KEY = 'tmf-clipboard-v1';
function loadClipboardState() {
  try {
    const saved = JSON.parse(localStorage.getItem(CLIPBOARD_KEY) || 'null');
    if (saved && Array.isArray(saved.entries)) {
      return {
        entries: saved.entries.filter((item) => item && item.path && item.name),
        mode: saved.mode === 'cut' ? 'cut' : 'copy',
      };
    }
  } catch (error) {
    console.warn('TMF: could not load clipboard', error);
  }
  return { entries: [], mode: 'copy' };
}
let clipboardState = loadClipboardState();
let clipboardEntries = clipboardState.entries;
let clipboardMode = clipboardState.mode;
function saveClipboardState() {
  try {
    localStorage.setItem(CLIPBOARD_KEY, JSON.stringify({ entries: clipboardEntries, mode: clipboardMode }));
  } catch (error) {
    console.warn('TMF: could not save clipboard', error);
  }
}
function setClipboard(entries, mode) {
  clipboardEntries = entries;
  clipboardMode = mode === 'cut' ? 'cut' : 'copy';
  saveClipboardState();
  refreshSelectionState();
}
window.addEventListener('storage', (event) => {
  if (event.key !== CLIPBOARD_KEY) return;
  clipboardState = loadClipboardState();
  clipboardEntries = clipboardState.entries;
  clipboardMode = clipboardState.mode;
  refreshSelectionState();
});
let transferInProgress = false;
let createKind = 'folder';
let contextSelection = [];
let contextTarget = null;
let archiveSelection = [];
let directoryLoadId = 0;
let searchRequestId = 0;
let searchDebounceTimer = null;
let directorySnapshot = '';
let externalRefreshInFlight = false;
let externalRefreshQueued = false;
let externalRefreshError = '';
let pendingDirectoryNotice = '';
const folderSizeChecks = new Map();
let thumbObserver = null;
let gridPageObserver = null;
let listPageObserver = null;
let listRenderEntries = [];
let listRenderOffset = 0;
let gridRenderEntries = [];
let gridRenderOffset = 0;
let thumbQueue = [];
let activeThumbLoads = 0;
let homedir = null;
let viewMode = localStorage.getItem('tmf-view') || 'list'; // 'list' | 'grid'
const SORT_MODES = new Set(['name-asc', 'name-desc', 'size-desc', 'size-asc', 'created-desc', 'created-asc', 'modified-desc', 'modified-asc']);
let sortMode = localStorage.getItem('tmf-sort') || 'name-asc';
let activeChooser = null;
let chooserCompleting = false;
let activeFilterIndex = 0;
const seenChooserIds = new Set();

if (!SORT_MODES.has(sortMode)) sortMode = 'name-asc';
els.sortSelect.value = sortMode;
enhanceSelect(els.sortSelect);
els.sortSelect.addEventListener('change', () => {
  sortMode = SORT_MODES.has(els.sortSelect.value) ? els.sortSelect.value : 'name-asc';
  localStorage.setItem('tmf-sort', sortMode);
  renderCurrentView();
});

// ---------- api ----------

async function apiGet(url) {
  const res = await fetch(url);
  const data = await res.json().catch(() => ({}));
  if (!res.ok) {
    const msg = data?.error?.message ?? `HTTP ${res.status}`;
    const error = new Error(msg);
    error.status = res.status;
    error.code = data?.error?.code ?? '';
    throw error;
  }
  return data;
}

async function apiPost(url, body) {
  const res = await fetch(url, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(body),
  });
  const data = await res.json().catch(() => ({}));
  if (!res.ok) {
    const msg = data?.error?.message ?? `HTTP ${res.status}`;
    throw new Error(msg);
  }
  return data;
}

// ---------- routing ----------

function encodePath(p) {
  return btoa(unescape(encodeURIComponent(p)));
}

function decodePath(s) {
  try {
    return decodeURIComponent(escape(atob(s)));
  } catch {
    return null;
  }
}

function pathFromHash() {
  const hash = location.hash;
  const m = /^#p=(.+)$/.exec(hash);
  if (m) {
    const p = decodePath(m[1]);
    if (p) return p;
  }
  return downloadsPath ?? homedir ?? '/';
}

function navigate(p, { replace = false } = {}) {
  const hash = `#p=${encodePath(p)}`;
  if (replace) location.replace(hash);
  else location.hash = hash;
}

function filterSearchEntries(list) {
  const query = els.searchInput.value.trim().toLocaleLowerCase();
  return query ? list.filter((entry) => entry.name.toLocaleLowerCase().includes(query)) : [...list];
}

async function refreshRecursiveSearch() {
  const term = els.searchInput.value.trim();
  const requestId = ++searchRequestId;
  const requestPath = currentPath;
  const loadId = directoryLoadId;
  if (!term) {
    entries = filterSearchEntries(baseEntries);
    selectEntry(-1);
    renderCurrentView();
    return;
  }
  try {
    const result = await apiGet(`/api/fs/search?path=${encodeURIComponent(requestPath)}&q=${encodeURIComponent(term)}`);
    if (requestId !== searchRequestId || loadId !== directoryLoadId || requestPath !== currentPath ||
        term !== els.searchInput.value.trim()) return;
    const selectedPaths = new Set([...selectedIndices].map((i) => entries[i]?.path).filter(Boolean));
    const prevPrimaryPath = entries[selectedIndex]?.path ?? null;
    const nextEntries = [...(result.entries ?? [])];
    const unchanged = nextEntries.length === entries.length &&
      nextEntries.every((entry, i) => entry.path === entries[i]?.path && entry.mtimeMs === entries[i]?.mtimeMs && entry.size === entries[i]?.size);
    els.searchInput.title = result.truncated ? 'Search results limited to the first 3000 matches' : '';
    if (unchanged) return;
    entries = nextEntries;
    selectedIndices = new Set(entries.flatMap((entry, index) => selectedPaths.has(entry.path) ? [index] : []));
    selectedIndex = prevPrimaryPath ? entries.findIndex((entry) => entry.path === prevPrimaryPath) : -1;
    if (selectedIndex < 0 && selectedIndices.size > 0) selectedIndex = [...selectedIndices][0];
    renderCurrentView();
    refreshSelectionState(selectedIndex, { suppressPreview: true });
  } catch (err) {
    if (requestId === searchRequestId && loadId === directoryLoadId && requestPath === currentPath)
      console.error('File search failed', err);
  }
}

function openSearch() {
  els.searchInput.hidden = false;
  els.pathInput.hidden = true;
  els.searchInput.focus();
  els.searchInput.select();
}

function closeSearch({ focusButton = true, render = true } = {}) {
  els.searchInput.value = '';
  els.searchInput.hidden = true;
  els.pathInput.hidden = false;
  entries = [...baseEntries];
  selectEntry(-1);
  if (render) renderCurrentView();
  if (focusButton) els.searchBtn.focus();
}

// ---------- render ----------

const KIND_ICONS = {
  dir: '<svg width="16" height="16" viewBox="0 0 16 16"><path d="M2 4h4l1.5 1.5H14V13H2z" fill="none" stroke="currentColor" stroke-width="1.3"/></svg>',
  image: '<svg width="16" height="16" viewBox="0 0 16 16"><rect x="2" y="3" width="12" height="10" fill="none" stroke="currentColor" stroke-width="1.3"/><circle cx="5.5" cy="6.5" r="1.2" fill="currentColor"/><path d="M2 11l3.5-3.5L8 10l2-2.5L14 12" fill="none" stroke="currentColor" stroke-width="1.2" stroke-linejoin="miter"/></svg>',
  video: '<svg width="16" height="16" viewBox="0 0 16 16"><rect x="1.5" y="4" width="10" height="8" fill="none" stroke="currentColor" stroke-width="1.3"/><path d="M11.5 7l3-2v6l-3-2" fill="none" stroke="currentColor" stroke-width="1.3" stroke-linejoin="miter"/></svg>',
  audio: '<svg width="16" height="16" viewBox="0 0 16 16"><path d="M6 12.5V4l7-1.5v8.5" fill="none" stroke="currentColor" stroke-width="1.3" stroke-linejoin="miter"/><rect x="3" y="11" width="3" height="3" fill="none" stroke="currentColor" stroke-width="1.3"/><rect x="10" y="9.5" width="3" height="3" fill="none" stroke="currentColor" stroke-width="1.3"/></svg>',
  text: '<svg width="16" height="16" viewBox="0 0 16 16"><path d="M4 2h5l3 3v9H4V2z" fill="none" stroke="currentColor" stroke-width="1.3" stroke-linejoin="miter"/><path d="M9 2v3h3" fill="none" stroke="currentColor" stroke-width="1.3"/><path d="M6 8h4M6 10.5h4" stroke="currentColor" stroke-width="1.2"/></svg>',
  other: '<svg width="16" height="16" viewBox="0 0 16 16"><rect x="3" y="2" width="10" height="12" fill="none" stroke="currentColor" stroke-width="1.3"/><path d="M6 5h4M6 7.5h4M6 10h2" stroke="currentColor" stroke-width="1.1"/></svg>',
  script: '<svg width="16" height="16" viewBox="0 0 16 16"><path d="M3 1.8h6l4 4v8.4H3z" fill="none" stroke="currentColor" stroke-width="1.3" stroke-linejoin="miter"/><path d="M9 1.8v4h4M5.2 8.2l1.8 1.3-1.8 1.3M8.2 10.8h2.1" fill="none" stroke="currentColor" stroke-width="1.2" stroke-linecap="butt" stroke-linejoin="miter"/></svg>',
  executable: '<svg width="16" height="16" viewBox="0 0 16 16"><rect x="2" y="2.5" width="12" height="11" fill="none" stroke="currentColor" stroke-width="1.3"/><path d="M2 5.2h12M4 3.9h.1M5.8 3.9h.1" stroke="currentColor" stroke-width="1.2" stroke-linecap="butt"/><path d="M6.4 7.1v4l3.4-2z" fill="none" stroke="currentColor" stroke-width="1.2" stroke-linejoin="miter"/></svg>',
};

const LOCK_ICON = '<svg width="12" height="12" viewBox="0 0 16 16" aria-hidden="true"><rect x="3.5" y="7" width="9" height="6.5" fill="none" stroke="currentColor" stroke-width="1.4"/><path d="M5.5 7V5a2.5 2.5 0 0 1 5 0v2" fill="none" stroke="currentColor" stroke-width="1.4"/></svg>';

function formatMtime(iso) {
  if (!iso) return '—';
  const d = new Date(iso);
  return d.toLocaleString(undefined, {
    year: 'numeric', month: 'short', day: '2-digit',
    hour: '2-digit', minute: '2-digit',
  });
}

function isShellScript(entry) {
  return Boolean(entry && (entry.isScript || /\.sh$/i.test(entry.name)));
}

function hasExecutePermission(entry) {
  if (!entry || entry.isDir || entry.isSymlink) return false;
  const mode = Number(entry.mode);
  return Boolean(entry.isExecutable || (Number.isInteger(mode) && (mode & 0o111) !== 0));
}

function isRunnableEntry(entry) {
  return Boolean(entry && !entry.isDir && !entry.isSymlink
    && (entry.canRun || isShellScript(entry) || hasExecutePermission(entry)));
}

function renderBreadcrumb(p) {
  els.breadcrumb.innerHTML = '';
  const parts = p.split('/').filter(Boolean);
  const rootBtn = document.createElement('button');
  rootBtn.type = 'button';
  rootBtn.className = 'crumb';
  rootBtn.textContent = '/';
  rootBtn.addEventListener('click', () => navigate('/'));
  els.breadcrumb.appendChild(rootBtn);

  let acc = '';
  for (let i = 0; i < parts.length; i += 1) {
    acc += `/${parts[i]}`;
    const sep = document.createElement('span');
    sep.className = 'crumb-sep';
    sep.textContent = '›';
    els.breadcrumb.appendChild(sep);
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'crumb';
    btn.textContent = parts[i];
    const target = acc;
    btn.addEventListener('click', () => navigate(target));
    els.breadcrumb.appendChild(btn);
  }
  els.pathInput.value = p;
  els.pathInput.scrollLeft = els.pathInput.scrollWidth;
  els.upBtn.disabled = p === '/' || p === homedir;
}

function selectEntry(index, { toggle = false, extend = false, suppressPreview = false } = {}) {
  let deselected = false;
  if (toggle) {
    if (selectedIndices.has(index)) {
      selectedIndices.delete(index);
      deselected = true;
    } else {
      selectedIndices.add(index);
    }
    selectedIndex = index;
  } else if (extend && selectedIndex >= 0) {
    const start = Math.min(selectedIndex, index);
    const end = Math.max(selectedIndex, index);
    selectedIndices = new Set(Array.from({ length: end - start + 1 }, (_, offset) => start + offset));
  } else {
    selectedIndex = index;
    selectedIndices = index >= 0 ? new Set([index]) : new Set();
  }
  refreshSelectionState(index, { suppressPreview });
  if (deselected && document.activeElement?.matches?.('tr[data-index], .grid-item')) {
    document.activeElement.blur();
  }
}

function refreshSelectionState(index = selectedIndex, { suppressPreview = false } = {}) {
  // highlight list rows
  const rows = els.fileRows.querySelectorAll('tr');
  rows.forEach((row) => {
    const rowIndex = Number(row.dataset.index);
    if (!Number.isInteger(rowIndex)) return;
    row.classList.toggle('is-selected', selectedIndices.has(rowIndex));
    if (!selectedIndices.has(rowIndex)) row.classList.remove('is-revealed');
    row.classList.toggle('is-cut', clipboardMode === 'cut' && clipboardEntries.some((item) => item.path === entries[rowIndex]?.path));
  });
  // highlight grid items
  const gridItems = els.gridWrap.querySelectorAll('.grid-item');
  gridItems.forEach((item, i) => {
    item.classList.toggle('is-selected', selectedIndices.has(i));
    if (!selectedIndices.has(i)) item.classList.remove('is-revealed');
  });
  gridItems.forEach((item, i) => item.classList.toggle('is-cut', clipboardMode === 'cut' && clipboardEntries.some((entry) => entry.path === entries[i]?.path)));
  els.tableWrap.classList.toggle('has-multiple-selection', selectedIndices.size > 1);
  const selection = [...selectedIndices].map((i) => entries[i]).filter(Boolean);
  const entry = (selectedIndices.has(index) ? entries[index] : null) ?? selection[0];
  const has = selection.length > 0;
  els.openBtn.disabled = activeChooser
    ? (activeChooser.mode === 'save' || activeChooser.directory ? false : (!has || entry.isDir))
    : (!has || entry.isDir);
  els.copyPathBtn.disabled = !has;
  els.deleteBtn.disabled = !has || selection.some((item) => !item.owned);
  els.clearSelectionBtn.disabled = !has;
  updateSelectionSummary(selection);
  if (!suppressPreview) {
    if (selection.length === 1 && entry && !entry.isDir && (entry.kind === 'image' || entry.kind === 'video' || entry.kind === 'audio')) {
      showPreview(entry);
    } else {
      clearPreview();
    }
  }
}

function formatBytes(bytes) {
  if (bytes < 1024) return `${bytes} B`;
  const units = ['KB', 'MB', 'GB', 'TB'];
  let size = bytes;
  let unit = -1;
  do { size /= 1024; unit += 1; } while (size >= 1024 && unit < units.length - 1);
  return `${size >= 100 ? Math.round(size) : size.toFixed(1)} ${units[unit]}`;
}

async function checkFolderSize(folder) {
  const checkId = (folderSizeChecks.get(folder.path) ?? 0) + 1;
  folderSizeChecks.set(folder.path, checkId);
  const updateCell = (text, title) => {
    const index = entries.findIndex((entry) => entry.path === folder.path);
    const cell = index >= 0
      ? els.fileRows.querySelector(`tr[data-index="${index}"] .col-size`)
      : null;
    if (cell?.isConnected) {
      cell.textContent = text;
      cell.title = title;
    }
  };
  folder.sizeText = 'Checking…';
  updateCell(folder.sizeText, `Checking size of ${folder.name}`);
  try {
    const result = await apiGet(`/api/fs/dir-size?path=${encodeURIComponent(folder.path)}`);
    if (checkId !== folderSizeChecks.get(folder.path)) return;
    const count = Number(result.fileCount) || 0;
    const partial = result.complete ? '' : ' (partial)';
    folder.sizeText = `${formatBytes(Number(result.size) || 0)}${partial}`;
    updateCell(folder.sizeText, result.complete
      ? `${count} ${count === 1 ? 'file' : 'files'}`
      : `${count} files counted; some items could not be read`);
  } catch (error) {
    if (checkId === folderSizeChecks.get(folder.path)) {
      folder.sizeText = 'Unavailable';
      updateCell(folder.sizeText, error.message);
    }
  }
}

function updateSelectionSummary(selection) {
  if (!selection.length) {
    els.selectionSummary.textContent = 'No items selected';
    return;
  }
  const folders = selection.filter((item) => item.isDir);
  const files = selection.filter((item) => !item.isDir);
  const counts = { image: 0, video: 0, audio: 0, other: 0 };
  for (const file of files) counts[['image', 'video', 'audio'].includes(file.kind) ? file.kind : 'other'] += 1;
  const bytes = files.reduce((sum, file) => sum + (file.size ?? 0), 0);

  const parts = [];
  if (folders.length) parts.push(`${folders.length} ${folders.length === 1 ? 'folder' : 'folders'}`);
  for (const [kind, label] of [['image', 'image'], ['video', 'video'], ['audio', 'audio'], ['other', 'other']]) {
    if (counts[kind]) parts.push(`${counts[kind]} ${label}${counts[kind] === 1 ? '' : 's'}`);
  }
  if (files.length) parts.push(formatBytes(bytes));
  els.selectionSummary.textContent = `${selection.length} selected · ${parts.join(' · ')}`;
}

function dragSelectTo(index) {
  if (!dragSelection || index === dragSelection.start) return;
  dragSelection.moved = true;
  const first = Math.min(dragSelection.start, index);
  const last = Math.max(dragSelection.start, index);
  selectedIndices = new Set(dragSelection.initial);
  for (let i = first; i <= last; i += 1) selectedIndices.add(i);
  selectedIndex = index;
  refreshSelectionState(index);
}

document.addEventListener('mouseup', () => {
  if (!dragSelection) return;
  suppressClickAfterDrag = dragSelection.moved;
  dragSelection = null;
  if (suppressClickAfterDrag) setTimeout(() => { suppressClickAfterDrag = false; }, 0);
});

function createFileRow(e, i) {
    const tr = document.createElement('tr');
    tr.tabIndex = 0;
    tr.dataset.index = String(i);
    tr.dataset.path = e.path;
    if (selectedIndices.has(i)) tr.classList.add('is-selected');
    if (clipboardMode === 'cut' && clipboardEntries.some((item) => item.path === e.path)) tr.classList.add('is-cut');

    const tdName = document.createElement('td');
    tdName.className = 'col-name';
    const label = document.createElement('div');
    label.className = 'row-label';
    const icon = document.createElement('span');
    icon.className = 'row-icon';
    const script = isShellScript(e);
    const executable = hasExecutePermission(e);
    const iconKind = script ? 'script' : executable ? 'executable' : e.kind;
    if (script) icon.classList.add('is-script');
    if (executable) icon.classList.add('is-executable');
    if (script || executable) icon.classList.add('is-runnable');
    icon.innerHTML = KIND_ICONS[iconKind] ?? KIND_ICONS.other;
    const nameSpan = document.createElement('span');
    nameSpan.className = 'row-name';
    nameSpan.textContent = e.name;
    label.append(icon, nameSpan);
    tdName.appendChild(label);
    if (!e.owned) {
      const lock = document.createElement('span');
      lock.className = 'row-lock';
      lock.title = `Not owned by you (${e.owner ?? e.uid}) — read only`;
      lock.innerHTML = LOCK_ICON;
      label.appendChild(lock);
    }

    const tdSize = document.createElement('td');
    tdSize.className = 'col-size';
    tdSize.textContent = e.sizeText ?? '—';

    const tdOwner = document.createElement('td');
    tdOwner.className = 'col-owner';
    tdOwner.textContent = e.owner ?? '—';
    if (!e.owned) tdOwner.classList.add('muted');

    const tdMtime = document.createElement('td');
    tdMtime.className = 'col-mtime';
    tdMtime.textContent = formatMtime(e.mtime);

    const tdCreated = document.createElement('td');
    tdCreated.className = 'col-created';
    tdCreated.textContent = formatMtime(e.birthtime);

    tr.append(tdName, tdSize, tdOwner, tdCreated, tdMtime);
    tr.addEventListener('click', (ev) => {
      if (suppressClickAfterDrag) { ev.preventDefault(); return; }
      if (ev.button !== 0) return;
      selectEntry(i, { toggle: ev.ctrlKey, extend: ev.shiftKey });
    });
    tr.addEventListener('mousedown', (ev) => {
      if (ev.button === 0) tr.focus();
      if (ev.button === 0 && ev.ctrlKey) {
        dragSelection = { start: i, initial: new Set(selectedIndices), moved: false };
      }
    });
    tr.addEventListener('mouseenter', (ev) => {
      if (ev.buttons === 1 && ev.ctrlKey) dragSelectTo(i);
    });
    tr.addEventListener('dblclick', (ev) => {
      if (ev.button !== 0) return;
      if (e.isDir) navigate(e.path);
      else if (activeChooser) { selectEntry(i); finishChooser(false); }
      else openEntry(e);
    });
    tr.addEventListener('keydown', (ev) => {
      if (ev.key === 'Enter') {
        if (e.isDir) navigate(e.path);
        else if (activeChooser) { selectEntry(i); finishChooser(false); }
        else openEntry(e);
      }
    });
    return tr;
}

function appendRowsBatch() {
  const end = Math.min(listRenderOffset + 160, listRenderEntries.length);
  const fragment = document.createDocumentFragment();
  for (let i = listRenderOffset; i < end; i += 1) {
    fragment.appendChild(createFileRow(listRenderEntries[i], i));
  }
  listRenderOffset = end;
  els.fileRows.querySelector('.list-more-sentinel')?.remove();
  els.fileRows.appendChild(fragment);
  if (listRenderOffset < listRenderEntries.length) {
    const sentinel = document.createElement('tr');
    sentinel.className = 'list-more-sentinel';
    sentinel.setAttribute('aria-hidden', 'true');
    const cell = document.createElement('td');
    cell.colSpan = 5;
    sentinel.appendChild(cell);
    els.fileRows.appendChild(sentinel);
    listPageObserver?.observe(sentinel);
  }
}

function renderRows(list) {
  listPageObserver?.disconnect();
  listPageObserver = new IntersectionObserver((observations) => {
    if (observations.some(({ isIntersecting }) => isIntersecting)) appendRowsBatch();
  }, { root: $('#tableWrap'), rootMargin: '240px' });
  listRenderEntries = list;
  listRenderOffset = 0;
  els.fileRows.replaceChildren();
  appendRowsBatch();
  els.emptyState.hidden = list.length > 0;
}

const GRID_ICONS = {
  dir: '<svg width="48" height="48" viewBox="0 0 16 16"><path d="M2 4h4l1.5 1.5H14V13H2z" fill="none" stroke="currentColor" stroke-width="1.1"/></svg>',
  audio: '<svg width="48" height="48" viewBox="0 0 16 16"><path d="M6 12.5V4l7-1.5v8.5" fill="none" stroke="currentColor" stroke-width="1.1" stroke-linejoin="miter"/><rect x="3" y="11" width="3" height="3" fill="none" stroke="currentColor" stroke-width="1.1"/><rect x="10" y="9.5" width="3" height="3" fill="none" stroke="currentColor" stroke-width="1.1"/></svg>',
  text: '<svg width="48" height="48" viewBox="0 0 16 16"><path d="M4 2h5l3 3v9H4V2z" fill="none" stroke="currentColor" stroke-width="1.1" stroke-linejoin="miter"/><path d="M9 2v3h3" fill="none" stroke="currentColor" stroke-width="1.1"/><path d="M6 8h4M6 10.5h4" stroke="currentColor" stroke-width="1"/></svg>',
  other: '<svg width="48" height="48" viewBox="0 0 16 16"><rect x="3" y="2" width="10" height="12" fill="none" stroke="currentColor" stroke-width="1.1"/><path d="M6 5h4M6 7.5h4M6 10h2" stroke="currentColor" stroke-width="1"/></svg>',
  script: '<svg width="48" height="48" viewBox="0 0 16 16"><path d="M3 1.8h6l4 4v8.4H3z" fill="none" stroke="currentColor" stroke-width="1.1" stroke-linejoin="miter"/><path d="M9 1.8v4h4M5.2 8.2l1.8 1.3-1.8 1.3M8.2 10.8h2.1" fill="none" stroke="currentColor" stroke-width="1" stroke-linecap="butt" stroke-linejoin="miter"/></svg>',
  executable: '<svg width="48" height="48" viewBox="0 0 16 16"><rect x="2" y="2.5" width="12" height="11" fill="none" stroke="currentColor" stroke-width="1.1"/><path d="M2 5.2h12M4 3.9h.1M5.8 3.9h.1" stroke="currentColor" stroke-width="1.1" stroke-linecap="butt"/><path d="M6.4 7.1v4l3.4-2z" fill="none" stroke="currentColor" stroke-width="1" stroke-linejoin="miter"/></svg>',
};

function pumpThumbnailQueue() {
  while (activeThumbLoads < 4 && thumbQueue.length) {
    const img = thumbQueue.shift();
    if (!img.isConnected || !img.dataset.src) continue;
    activeThumbLoads += 1;
    let finished = false;
    const finish = () => {
      if (finished) return;
      finished = true;
      activeThumbLoads -= 1;
      pumpThumbnailQueue();
    };
    img.addEventListener('load', finish, { once: true });
    img.addEventListener('error', finish, { once: true });
    img.src = img.dataset.src;
    delete img.dataset.src;
  }
}

function createGridItem(e, i) {
  const item = document.createElement('div');
  item.className = 'grid-item';
  item.tabIndex = 0;
  item.dataset.path = e.path;
  if (selectedIndices.has(i)) item.classList.add('is-selected');
  if (clipboardMode === 'cut' && clipboardEntries.some((entry) => entry.path === e.path)) item.classList.add('is-cut');
  const thumb = document.createElement('div');
  thumb.className = 'grid-thumb';
  if (isShellScript(e)) thumb.classList.add('is-script');
  if (hasExecutePermission(e)) thumb.classList.add('is-executable');
  if (isRunnableEntry(e)) thumb.classList.add('is-runnable');
  if (e.kind === 'image' || e.kind === 'video') {
    const img = document.createElement('img');
    img.className = 'grid-img';
    if (/\.svg$/i.test(e.name)) {
      img.classList.add('is-svg');
    }
    img.draggable = false;
    img.dataset.src = `/api/fs/thumb?path=${encodeURIComponent(e.path)}`;
    img.alt = '';
    img.loading = 'lazy';
    img.addEventListener('error', () => {
      thumb.innerHTML = GRID_ICONS[e.kind] ?? GRID_ICONS.other;
    });
    img.addEventListener('load', pumpThumbnailQueue, { once: true });
    thumb.appendChild(img);
    if (thumbObserver) thumbObserver.observe(img);
    else { thumbQueue.push(img); pumpThumbnailQueue(); }
  } else {
    const script = isShellScript(e);
    const iconKind = script ? 'script' : hasExecutePermission(e) ? 'executable' : e.kind;
    thumb.innerHTML = GRID_ICONS[iconKind] ?? GRID_ICONS.other;
  }
  item.appendChild(thumb);

  const nameSpan = document.createElement('span');
  nameSpan.className = 'grid-name';
  nameSpan.textContent = e.name;
  item.appendChild(nameSpan);
  if (!e.owned) {
    const lock = document.createElement('span');
    lock.className = 'grid-lock';
    lock.title = `Not owned by you (${e.owner ?? e.uid})`;
    lock.innerHTML = LOCK_ICON;
    item.appendChild(lock);
  }
  item.addEventListener('click', (ev) => {
    if (suppressClickAfterDrag) { ev.preventDefault(); return; }
    if (ev.button === 0) selectEntry(i, { toggle: ev.ctrlKey, extend: ev.shiftKey });
  });
  item.addEventListener('mousedown', (ev) => {
    if (ev.button === 0 && ev.ctrlKey) {
      dragSelection = { start: i, initial: new Set(selectedIndices), moved: false };
    }
  });
  item.addEventListener('mouseenter', (ev) => {
    if (ev.buttons === 1 && ev.ctrlKey) dragSelectTo(i);
  });
  item.addEventListener('dblclick', (ev) => {
    if (ev.button !== 0) return;
    if (e.isDir) navigate(e.path);
    else if (activeChooser) { selectEntry(i); finishChooser(false); }
    else openEntry(e);
  });
  item.addEventListener('keydown', (ev) => {
    if (ev.key === 'Enter') {
      if (e.isDir) navigate(e.path);
      else if (activeChooser) { selectEntry(i); finishChooser(false); }
      else openEntry(e);
    }
  });
  return item;
}

// Prevent the browser's native image/file drag gesture; Ctrl+drag remains
// reserved for the file manager's multi-selection behavior.
document.addEventListener('dragstart', (event) => {
  if (event.target.closest('.grid-item, #fileRows')) event.preventDefault();
});

function appendGridBatch() {
  const end = Math.min(gridRenderOffset + 120, gridRenderEntries.length);
  for (let i = gridRenderOffset; i < end; i += 1) {
    els.gridWrap.appendChild(createGridItem(gridRenderEntries[i], i));
  }
  gridRenderOffset = end;
  els.gridWrap.querySelector('.grid-more-sentinel')?.remove();
  if (gridRenderOffset < gridRenderEntries.length) {
    const sentinel = document.createElement('div');
    sentinel.className = 'grid-more-sentinel';
    sentinel.setAttribute('aria-hidden', 'true');
    els.gridWrap.appendChild(sentinel);
    if (gridPageObserver) gridPageObserver.observe(sentinel);
  }
}

function renderGrid(list) {
  thumbObserver?.disconnect();
  gridPageObserver?.disconnect();
  thumbQueue = [];
  els.gridWrap.innerHTML = '';
  gridRenderEntries = list;
  gridRenderOffset = 0;
  thumbObserver = new IntersectionObserver((observations, observer) => {
    observations.forEach(({ isIntersecting, target }) => {
      if (!isIntersecting) return;
      observer.unobserve(target);
      thumbQueue.push(target);
      pumpThumbnailQueue();
    });
  }, { root: $('#tableWrap'), rootMargin: '160px' });
  gridPageObserver = new IntersectionObserver((observations) => {
    if (observations.some(({ isIntersecting }) => isIntersecting)) appendGridBatch();
  }, { root: $('#tableWrap'), rootMargin: '240px' });
  appendGridBatch();
  els.emptyState.hidden = list.length > 0;
}

function applyViewMode() {
  const isGrid = viewMode === 'grid';
  els.fileTable.hidden = isGrid;
  els.gridWrap.hidden = !isGrid;
  els.viewToggleBtn.innerHTML = isGrid
    ? '<svg width="14" height="14" viewBox="0 0 16 16"><path d="M2 3h12M2 6.5h12M2 10h12M2 13.5h12" stroke="currentColor" stroke-width="1.4" stroke-linecap="butt"/></svg>'
    : '<svg width="14" height="14" viewBox="0 0 16 16"><rect x="2" y="2" width="5" height="5" fill="none" stroke="currentColor" stroke-width="1.3"/><rect x="9" y="2" width="5" height="5" fill="none" stroke="currentColor" stroke-width="1.3"/><rect x="2" y="9" width="5" height="5" fill="none" stroke="currentColor" stroke-width="1.3"/><rect x="9" y="9" width="5" height="5" fill="none" stroke="currentColor" stroke-width="1.3"/></svg>';
  els.viewToggleBtn.title = isGrid ? 'List view' : 'Grid view';
  if (entries.length > 0) renderCurrentView();
  requestAnimationFrame(() => fileHScroll.update());
}

function renderCurrentView() {
  const selectedPaths = new Set([...selectedIndices].map((index) => entries[index]?.path).filter(Boolean));
  const activePath = entries[selectedIndex]?.path ?? null;
  const [key, direction] = sortMode.split('-');
  const sign = direction === 'desc' ? -1 : 1;
  entries = [...entries].sort((left, right) => {
    if (left.isDir !== right.isDir) return left.isDir ? -1 : 1;
    let difference = 0;
    if (key === 'size') difference = (Number(left.size) || 0) - (Number(right.size) || 0);
    else if (key === 'created') difference = (Number(left.birthtimeMs) || 0) - (Number(right.birthtimeMs) || 0);
    else if (key === 'modified') difference = (Number(left.mtimeMs) || 0) - (Number(right.mtimeMs) || 0);
    else difference = left.name.localeCompare(right.name, undefined, { sensitivity: 'base', numeric: true });
    if (difference) return difference * sign;
    return left.name.localeCompare(right.name, undefined, { sensitivity: 'base', numeric: true });
  });
  selectedIndices = new Set(entries.flatMap((entry, index) => selectedPaths.has(entry.path) ? [index] : []));
  selectedIndex = activePath ? entries.findIndex((entry) => entry.path === activePath) : (selectedIndices.values().next().value ?? -1);
  if (viewMode === 'grid') renderGrid(entries);
  else renderRows(entries);
  requestAnimationFrame(() => fileHScroll.update());
}

const MIME_EXTENSIONS = {
  'image/jpeg': ['.jpg', '.jpeg'], 'image/png': ['.png'], 'image/gif': ['.gif'],
  'image/webp': ['.webp'], 'image/avif': ['.avif'], 'image/svg+xml': ['.svg'],
  'image/bmp': ['.bmp'], 'image/x-icon': ['.ico'], 'image/x-nikon-nef': ['.nef'], 'application/pdf': ['.pdf'],
  'text/plain': ['.txt', '.log', '.conf', '.ini', '.md', '.csv'],
  'application/json': ['.json'], 'application/zip': ['.zip'],
  'audio/mpeg': ['.mp3'], 'audio/ogg': ['.ogg', '.opus'], 'audio/wav': ['.wav'],
  'audio/flac': ['.flac'], 'video/mp4': ['.mp4', '.m4v'], 'video/webm': ['.webm'],
  'video/quicktime': ['.mov'], 'application/octet-stream': [],
};

const MIME_GROUP_EXTENSIONS = {
  'image/*': ['.png', '.jpg', '.jpeg', '.gif', '.webp', '.avif', '.svg', '.bmp', '.ico', '.nef'],
  'audio/*': ['.mp3', '.ogg', '.wav', '.flac', '.m4a', '.aac', '.opus', '.wma', '.aiff', '.mid', '.midi'],
  'video/*': ['.mp4', '.webm', '.mkv', '.mov', '.avi', '.m4v', '.ogv', '.ts', '.mts', '.m2ts'],
  'text/*': ['.txt', '.md', '.markdown', '.json', '.js', '.ts', '.css', '.html', '.xml', '.yml', '.yaml', '.csv', '.log'],
};

function makeChooserMatcher(filter) {
  const rules = (filter?.rules ?? []).map(({ type, pattern, extensions }) => {
    if (type === 0) {
      const glob = String(pattern);
      let regex = '^';
      for (let i = 0; i < glob.length; i += 1) {
        const char = glob[i];
        if (char === '*') regex += '.*';
        else if (char === '?') regex += '.';
        else if (char === '[') {
          const end = glob.indexOf(']', i + 1);
          if (end > i + 1) {
            regex += `[${glob.slice(i + 1, end).replace(/\\/g, '\\\\')}]`;
            i = end;
          } else regex += '\\\\[';
        } else regex += /[|\\{}()[\]^$+?.]/.test(char) ? `\\${char}` : char;
      }
      return { type, regex: new RegExp(`${regex}$`, 'i') };
    }
    if (type === 1) {
      const mime = String(pattern).toLocaleLowerCase();
      const choices = extensions?.length ? extensions : MIME_GROUP_EXTENSIONS[mime] ?? MIME_EXTENSIONS[mime] ?? [];
      return { type, extensions: new Set(choices.map((ext) => ext.toLocaleLowerCase())) };
    }
    return { type, pattern: String(pattern) };
  });
  if (!rules.length) return () => true;
  return (entry) => {
    if (entry.isDir) return true;
    const name = entry.name;
    const ext = name.includes('.') ? `.${name.split('.').pop().toLocaleLowerCase()}` : '';
    return rules.some((rule) => rule.type === 0
      ? rule.regex.test(name)
      : rule.type === 1 && rule.extensions.has(ext));
  };
}

async function filterChooserEntries(source, filter) {
  if (!activeChooser) return source;
  const matches = makeChooserMatcher(filter);
  if (source.length <= 800) return source.filter(matches);
  const filtered = [];
  for (let i = 0; i < source.length; i += 800) {
    filtered.push(...source.slice(i, i + 800).filter(matches));
    await new Promise((resolve) => setTimeout(resolve, 0));
  }
  return filtered;
}

async function applyChooserFilter() {
  const filter = getChooserFilter(activeChooser);
  baseEntries = await filterChooserEntries(allEntries, filter);
  entries = filterSearchEntries(baseEntries);
  selectEntry(-1);
  renderCurrentView();
}

function getChooserFilter(request) {
  if (!request) return null;
  const filters = Array.isArray(request.filters) ? request.filters : [];
  if (request.currentFilter) {
    const currentIndex = filters.findIndex((filter) => filter.name === request.currentFilter.name);
    if (currentIndex >= 0) return filters[currentIndex];
    return request.currentFilter;
  }
  return filters[activeFilterIndex] ?? null;
}

function extensionFromGlob(pattern) {
  const glob = String(pattern);
  const wildcardIndex = Math.max(glob.lastIndexOf('*'), glob.lastIndexOf('?'));
  const suffix = glob.slice(wildcardIndex + 1);
  if (!suffix.startsWith('.')) return null;
  return suffix.replace(/\[([^\]]+)\]/g, (_match, choices) => choices[0] ?? '').toLocaleLowerCase();
}

function setupChooserFilters(request) {
  const filters = Array.isArray(request.filters) ? request.filters : [];
  activeFilterIndex = 0;
  const current = request.currentFilter;
  if (current) {
    const currentIndex = filters.findIndex((filter) => filter.name === current.name);
    if (currentIndex >= 0) activeFilterIndex = currentIndex;
  }
  const filter = getChooserFilter(request);
  const extensions = filter?.rules?.flatMap(({ type, pattern, extensions: mimeExtensions }) => {
    if (type === 0) {
      const suffix = extensionFromGlob(pattern);
      // Preserve a non-extension glob as readable filter text instead of
      // silently showing an empty row (for example, "report-*").
      return [suffix || String(pattern)];
    }
    if (type === 1) {
      const mime = String(pattern).toLocaleLowerCase();
      const grouped = MIME_GROUP_EXTENSIONS[mime];
      const known = grouped ?? (mimeExtensions?.length ? mimeExtensions : MIME_EXTENSIONS[mime]);
      return known?.length ? known : [mime];
    }
    return [];
  }) ?? [];
  els.chooserFilterText.textContent = [...new Set(extensions)].join(', ') || 'All files';
  els.chooserFilterRow.hidden = false;
  els.chooserNameWrap.hidden = request.mode !== 'save';
  els.chooserName.value = request.currentName ?? '';
}

els.viewToggleBtn.addEventListener('click', () => {
  viewMode = viewMode === 'list' ? 'grid' : 'list';
  localStorage.setItem('tmf-view', viewMode);
  applyViewMode();
});

$('#diskManagerBtn').addEventListener('click', () => {
  window.open('/disks.html', 'tmf-disk-manager', 'width=1080,height=760,resizable=yes');
});
$('#docsBtn').addEventListener('click', () => {
  els.guideFrame.src = '/guide.html';
  els.guideModal.hidden = false;
  els.guideCloseBtn.focus();
});
function closeGuide() {
  if (!els.guideModal.hidden) {
    els.guideModal.hidden = true;
    els.guideFrame.src = 'about:blank';
    $('#docsBtn').focus();
  }
}
els.guideCloseBtn.addEventListener('click', closeGuide);
els.guideModal.addEventListener('click', (event) => {
  if (event.target === els.guideModal) closeGuide();
});

// ---------- load ----------

async function loadDir(p) {
  const loadId = ++directoryLoadId;
  currentPath = p;
  selectEntry(-1);
  clearPreview();
  els.errorState.hidden = true;
  els.loadingState.hidden = false;
  els.fileRows.innerHTML = '';
  els.gridWrap.innerHTML = '';

  try {
    const data = await apiGet(`/api/fs/list?path=${encodeURIComponent(p)}`);
    if (loadId !== directoryLoadId) return;
    allEntries = data.entries ?? [];
    directorySnapshot = JSON.stringify(allEntries.map((entry) => [entry.path, entry.mtimeMs, entry.size, entry.isDir]));
    baseEntries = await filterChooserEntries(allEntries, getChooserFilter(activeChooser));
    entries = filterSearchEntries(baseEntries);
    if (loadId !== directoryLoadId) return;
    homedir = data.home ?? homedir;
    currentPath = data.path;
    renderBreadcrumb(currentPath);
    renderCurrentView();
    markQuickLink(currentPath);
    if (pendingDirectoryNotice) {
      els.errorState.textContent = pendingDirectoryNotice;
      els.errorState.hidden = false;
      pendingDirectoryNotice = '';
    }
    if (els.searchInput.value.trim()) await refreshRecursiveSearch();
  } catch (err) {
    if (loadId !== directoryLoadId) return;
    els.errorState.textContent = err.message;
    els.errorState.hidden = false;
    els.emptyState.hidden = true;
  } finally {
    if (loadId === directoryLoadId) els.loadingState.hidden = true;
  }
}

function parentPath(p) {
  if (!p || p === '/') return null;
  const trimmed = p.replace(/\/+$/, '');
  const separator = trimmed.lastIndexOf('/');
  return separator <= 0 ? '/' : trimmed.slice(0, separator);
}

async function recoverDeletedDirectory(path, loadId) {
  let candidate = parentPath(path);
  while (candidate) {
    try {
      const data = await apiGet(`/api/fs/list?path=${encodeURIComponent(candidate)}`);
      if (loadId !== directoryLoadId || path !== currentPath) return;
      pendingDirectoryNotice = `This folder was removed outside TMF. Opened its nearest available parent: ${data.path}.`;
      navigate(data.path, {replace: true});
      return;
    } catch (error) {
      if (loadId !== directoryLoadId || path !== currentPath) return;
      if (error.code !== 'FILE_NOT_FOUND' && error.status !== 404) {
        const message = `Could not check parent folder ${candidate}: ${error.message}`;
        if (externalRefreshError !== message) {
          externalRefreshError = message;
          els.errorState.textContent = message;
          els.errorState.hidden = false;
        }
        return;
      }
      candidate = parentPath(candidate);
    }
  }
  const message = `The current folder was removed and no accessible parent folder was found.`;
  if (loadId === directoryLoadId && path === currentPath) {
    els.errorState.textContent = message;
    els.errorState.hidden = false;
  }
}

function markQuickLink(p) {
  const btns = els.quickLinks.querySelectorAll('.nav-item');
  btns.forEach((b) => {
    const target = resolveQuickPath(b.dataset.path);
    b.classList.toggle('is-active', target === p);
  });
}

function resolveQuickPath(raw) {
  if (!raw) return '/';
  if (raw === '__HOME__') return homedir ?? '/';
  if (raw.startsWith('__HOME__/')) return (homedir ?? '/') + raw.slice('__HOME__'.length);
  return raw;
}

// ---------- preview ----------

let currentPreviewPlayer = null;

function clearPreview() {
  if (currentPreviewPlayer?._destroy) currentPreviewPlayer._destroy();
  currentPreviewPlayer = null;
  els.previewPanel.classList.remove('preview-video-active', 'preview-image-active');
  els.previewPanel.style.removeProperty('height');
  els.previewPanel.hidden = false;
  els.previewCloseBtn.hidden = true;
  els.previewBody.innerHTML = '<div class="preview-empty">No preview</div>';
  els.previewTitle.textContent = 'Preview';
}

function showPreview(entry) {
  if (currentPreviewPlayer?._destroy) currentPreviewPlayer._destroy();
  currentPreviewPlayer = null;
  els.previewPanel.classList.remove('preview-video-active', 'preview-image-active');
  els.previewPanel.style.removeProperty('height');

  els.previewPanel.hidden = false;
  els.previewCloseBtn.hidden = false;
  els.previewTitle.textContent = entry.name;
  els.previewBody.innerHTML = '';

  if (entry.kind === 'image') {
    const zoom = createZoomableImage(`/api/fs/content?path=${encodeURIComponent(entry.path)}`, entry.name);
    currentPreviewPlayer = zoom;
    els.previewBody.appendChild(zoom);
    const img = zoom.querySelector('.zoom-img');
    const panel = els.previewPanel;
    let disposed = false;
    let fitFrame = 0;
    let lastFit = '';
    const fitImagePreview = () => {
      if (disposed || !img.naturalWidth || !img.naturalHeight) return;
      if (fitFrame) return;
      fitFrame = requestAnimationFrame(() => {
        fitFrame = 0;
        if (disposed) return;
        const bodyWidth = Math.max(1, els.previewBody.clientWidth - 16);
        const sidebar = panel.closest('.sidebar');
        const sideRect = sidebar?.getBoundingClientRect();
        const panelRect = panel.getBoundingClientRect();
        const paddingBottom = Number.parseFloat(sidebar ? getComputedStyle(sidebar).paddingBottom : '0') || 0;
        const remaining = sidebar && sideRect
          ? sidebar.clientHeight - (panelRect.top - sideRect.top) - paddingBottom - 4
          : window.innerHeight * 0.6;
        const bar = zoom.querySelector('.zoom-bar');
        const barStyle = bar ? getComputedStyle(bar) : null;
        const barSpace = (bar?.offsetHeight ?? 0)
          + (Number.parseFloat(barStyle?.marginTop) || 0)
          + (Number.parseFloat(barStyle?.marginBottom) || 0);
        const head = panel.querySelector('.preview-head');
        const overhead = (head?.offsetHeight ?? 40) + barSpace + 17;
        const maxHeight = Math.max(80, remaining - overhead);
        const fitKey = `${bodyWidth}:${maxHeight}:${img.naturalWidth}:${img.naturalHeight}`;
        if (fitKey === lastFit) return;
        lastFit = fitKey;
        const scale = Math.min(bodyWidth / img.naturalWidth, maxHeight / img.naturalHeight);
        const width = img.naturalWidth * scale;
        const height = img.naturalHeight * scale;
        panel.classList.add('preview-image-active');
        panel.style.height = `${Math.ceil(height + overhead)}px`;
        const area = zoom.querySelector('.zoom-image-area');
        area.style.height = `${height}px`;
        area.style.flex = '0 0 auto';
        const frame = zoom.querySelector('.zoom-image-frame');
        frame.style.width = `${width}px`;
        frame.style.height = `${height}px`;
        img.style.width = '100%';
        img.style.height = '100%';
      });
    };
    const imageObserver = new ResizeObserver(fitImagePreview);
    imageObserver.observe(els.previewBody);
    img.addEventListener('load', fitImagePreview);
    if (img.complete) fitImagePreview();
    const originalDestroy = zoom._destroy;
    zoom._destroy = () => {
      disposed = true;
      if (fitFrame) cancelAnimationFrame(fitFrame);
      img.removeEventListener('load', fitImagePreview);
      imageObserver.disconnect();
      originalDestroy?.();
    };
  } else if (entry.kind === 'video') {
    const player = createVideoPlayer(entry.path, { width: 320, fps: 24, fitPreview: true });
    currentPreviewPlayer = player;
    els.previewBody.appendChild(player);
  } else if (entry.kind === 'audio') {
    const player = createAudioPlayer(entry.path);
    currentPreviewPlayer = player;
    els.previewBody.appendChild(player);
  }
}

els.previewCloseBtn.addEventListener('click', clearPreview);

// ---------- open in new window (TMA toplevel) ----------

const ownedViewerWindows = new Set();
window.addEventListener('pagehide', () => {
  clearPreview();
  for (const viewer of ownedViewerWindows) {
    try {
      if (!viewer.closed) viewer.close();
    } catch {
      // The viewer also checks its recorded owner session and closes itself.
    }
  }
  ownedViewerWindows.clear();
}, { once: true });

function openInWindow(entry, asText) {
  const q = new URLSearchParams({ path: entry.path });
  q.set('owner', windowSessionId);
  if (asText) q.set('text', '1');
  const viewer = window.open(`/viewer.html?${q}`, '_blank');
  if (viewer) ownedViewerWindows.add(viewer);
}

function openEntry(entry) {
  if (chooserCompleting) return;
  openInWindow(entry, !['image', 'video', 'audio'].includes(entry.kind));
}

async function runEntry(entry) {
  try {
    await apiPost('/api/fs/run', { path: entry.path });
  } catch (err) {
    alert(`Could not run file: ${err.message}`);
  }
}

async function finishChooser(cancelled = false) {
  if (!activeChooser || chooserCompleting) return;
  const request = activeChooser;
  const selected = entries[selectedIndex];
  const paths = [];
  let name = '';
  if (!cancelled) {
    if (request.mode === 'save') {
      name = els.chooserName.value.trim() || request.currentName;
      if (!name) { els.chooserName.focus(); return; }
      paths.push(`${currentPath.replace(/\/$/, '')}/${name}`.replace(/^\/$/, '/'));
    } else if (request.mode === 'savefiles') {
      paths.push(selected?.isDir ? selected.path : currentPath);
    } else if (request.directory) {
      const folder = selected?.isDir ? selected.path : currentPath;
      paths.push(folder);
    } else if (selected && !selected.isDir) {
      const indices = request.multiple ? [...selectedIndices] : [selectedIndex];
      paths.push(...indices.map((index) => entries[index]).filter((entry) => entry && !entry.isDir).map((entry) => entry.path));
      if (!paths.length) return;
    } else {
      return;
    }
  }
  chooserCompleting = true;
  try {
    await apiPost('/api/chooser/complete', {
      id: request.id, cancelled, paths, name,
      currentFilter: getChooserFilter(request),
    });
  } catch (err) {
    console.error('Could not complete file chooser request', err);
    chooserCompleting = false;
    return;
  }
  activeChooser = null;
  const shouldClose = !cancelled && paths.length > 0;
  if (shouldClose) {
    // Keep the chooser UI intact until the response is delivered, then close
    // the dedicated window without first hiding its filter row.
    window.close();
    return;
  }
  chooserCompleting = false;
  els.chooserFilterRow.hidden = true;
  els.openBtn.textContent = 'Open';
  entries = [...baseEntries];
  entries = filterSearchEntries(entries);
  renderCurrentView();
  selectEntry(selectedIndex);
}

async function pollChooserRequests() {
  try {
    const { requests = [] } = await apiGet('/api/chooser/pending');
    const request = requests.find((item) => !item.separateWindow && !seenChooserIds.has(item.id));
    if (request && !activeChooser) {
      seenChooserIds.add(request.id);
      document.documentElement.classList.add('app-booting');
      activeChooser = request;
      setupChooserFilters(request);
      els.openBtn.textContent = request.mode === 'save' ? 'Save here' : request.mode === 'savefiles' ? 'Choose folder' : 'Select';
      try {
        await loadDir(request.currentFolder || '/');
      } finally {
        document.documentElement.classList.remove('app-booting');
      }
    }
  } catch { /* TMF server may still be starting */ }
}

window.addEventListener('beforeunload', () => {
  if (!activeChooser) return;
  fetch('/api/chooser/complete', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ id: activeChooser.id, cancelled: true }),
    keepalive: true,
  }).catch(() => {});
});

els.openBtn.addEventListener('click', () => {
  const e = entries[selectedIndex];
  if (activeChooser) { finishChooser(false); return; }
  if (e && !e.isDir) openEntry(e);
});

async function copyPathToClipboard(filePath) {
  try {
    await navigator.clipboard.writeText(filePath);
    els.copyPathBtn.textContent = 'Copied!';
    setTimeout(() => { els.copyPathBtn.textContent = 'Copy Path'; }, 1200);
  } catch {
    // Fallback for TMA builds without the Clipboard API.
    const ta = document.createElement('textarea');
    ta.value = filePath;
    ta.style.position = 'fixed';
    ta.style.opacity = '0';
    document.body.appendChild(ta);
    ta.select();
    document.execCommand('copy');
    ta.remove();
    els.copyPathBtn.textContent = 'Copied!';
    setTimeout(() => { els.copyPathBtn.textContent = 'Copy Path'; }, 1200);
  }
}

els.copyPathBtn.addEventListener('click', async () => {
  const e = entries[selectedIndex];
  if (!e) return;
  await copyPathToClipboard(e.path);
});

// ---------- terminal ----------

els.terminalBtn.addEventListener('click', async () => {
  if (!currentPath) return;
  try {
    await apiPost('/api/fs/terminal', { path: currentPath });
  } catch (err) {
    alert(`Terminal failed: ${err.message}`);
  }
});

function refreshRenameHistoryButtons() {
  els.undoBtn.disabled = renameHistoryBusy || !renameHistory.canUndo;
  els.redoBtn.disabled = renameHistoryBusy || !renameHistory.canRedo;
}

async function applyRenameHistory(direction) {
  if (renameHistoryBusy) return;
  renameHistoryBusy = true;
  refreshRenameHistoryButtons();
  try {
    const changed = direction === 'undo' ? await renameHistory.undo() : await renameHistory.redo();
    if (changed && currentPath) await loadDir(currentPath);
  } catch (err) {
    alert(`${direction === 'undo' ? 'Undo' : 'Redo'} rename failed: ${err.message}`);
  } finally {
    renameHistoryBusy = false;
    refreshRenameHistoryButtons();
  }
}

els.undoBtn.addEventListener('click', () => { void applyRenameHistory('undo'); });
els.redoBtn.addEventListener('click', () => { void applyRenameHistory('redo'); });

// ---------- create folder/file / explorer context menu ----------

function openCreateDialog(kind) {
  createKind = kind;
  els.createTitle.textContent = kind === 'folder' ? 'New Folder' : 'New File';
  els.createName.value = '';
  els.createName.placeholder = kind === 'folder' ? 'Folder name' : 'File name';
  els.createConfirmBtn.textContent = kind === 'folder' ? 'Create Folder' : 'Create File';
  els.createModal.hidden = false;
  els.fileContextMenu.hidden = true;
  els.createName.focus();
}

els.createCancelBtn.addEventListener('click', () => { els.createModal.hidden = true; });
els.createForm.addEventListener('submit', async (event) => {
  event.preventDefault();
  const name = els.createName.value.trim();
  if (!name || !currentPath) return;
  els.createConfirmBtn.disabled = true;
  try {
    await apiPost(createKind === 'folder' ? '/api/fs/mkdir' : '/api/fs/touch', {
      parent: currentPath, name,
    });
    els.createModal.hidden = true;
    await loadDir(currentPath);
  } catch (err) {
    alert(`Could not create ${createKind}: ${err.message}`);
  } finally {
    els.createConfirmBtn.disabled = false;
  }
});

function showFileContextMenu(event) {
  event.preventDefault();
  const item = event.target.closest('tr[data-path], .grid-item[data-path]');
  let clickedEntry = null;
  if (item) {
    const index = entries.findIndex((entry) => entry.path === item.dataset.path);
    if (index >= 0) {
      clickedEntry = entries[index];
      if (!selectedIndices.has(index)) selectEntry(index, { suppressPreview: true });
      if (clickedEntry.kind === 'image' || clickedEntry.kind === 'video' || clickedEntry.kind === 'audio') clearPreview();
    }
  }
  contextTarget = clickedEntry;
  contextSelection = [...selectedIndices].map((i) => entries[i]).filter(Boolean);
  const single = contextSelection.length === 1 ? contextSelection[0] : null;
  const owned = contextSelection.length > 0 && contextSelection.every((entry) => entry.owned);
  const canArchive = owned && contextSelection.every((entry) => !entry.isSymlink);
  const archive = single && /\.(zip|tar|tar\.gz|tgz|tar\.bz2|tbz2|tar\.xz|txz|tar\.zst|tzst)$/i.test(single.name);
  const canRun = isRunnableEntry(contextTarget);
  els.fileContextMenu.querySelector('[data-action="check-size"]').hidden = !single?.isDir;
  els.fileContextMenu.querySelector('[data-action="archive"]').hidden = !canArchive;
  els.fileContextMenu.querySelector('[data-action="show-path"]').hidden = !single;
  els.fileContextMenu.querySelector('[data-action="copy-path"]').hidden = !single;
  els.fileContextMenu.querySelector('[data-action="copy"]').hidden = !owned;
  els.fileContextMenu.querySelector('[data-action="move"]').hidden = !owned;
  els.fileContextMenu.querySelector('[data-action="paste"]').hidden = !clipboardEntries.length;
  els.fileContextMenu.querySelector('[data-action="extract"]').hidden = !single || !single.owned || single.isDir || single.isSymlink || !archive;
  els.fileContextMenu.querySelector('[data-action="run"]').hidden = !canRun;
  els.fileContextMenu.querySelector('[data-action="rename"]').hidden = !single || !single.owned;
  els.fileContextMenu.querySelector('[data-action="delete"]').hidden = !owned;
  const hasSelectionActions = [...els.fileContextMenu.querySelectorAll('[data-action="copy"], [data-action="move"], [data-action="paste"], [data-action="check-size"], [data-action="archive"], [data-action="extract"], [data-action="run"], [data-action="rename"], [data-action="delete"]')]
    .some((button) => !button.hidden);
  els.fileContextMenu.querySelector('[data-role="selection-separator"]').hidden = !hasSelectionActions;
  els.fileContextMenu.hidden = false;
  const rect = els.fileContextMenu.getBoundingClientRect();
  els.fileContextMenu.style.left = `${Math.min(event.clientX, innerWidth - rect.width - 8)}px`;
  els.fileContextMenu.style.top = `${Math.min(event.clientY, innerHeight - rect.height - 8)}px`;
}

$('#tableWrap').addEventListener('contextmenu', showFileContextMenu);
els.fileContextMenu.addEventListener('click', (event) => {
  const action = event.target.closest('[data-action]')?.dataset.action;
  if (!action) return;
  els.fileContextMenu.hidden = true;
  if (action === 'new-folder') openCreateDialog('folder');
  else if (action === 'new-file') openCreateDialog('file');
  else if (action === 'show-path' && contextTarget) alert(contextTarget.path);
  else if (action === 'copy-path' && contextTarget) copyPathToClipboard(contextTarget.path);
  else if (action === 'copy' && contextSelection.length) setClipboard(contextSelection.map(({ path, name }) => ({ path, name })), 'copy');
  else if (action === 'move' && contextSelection.length) setClipboard(contextSelection.map(({ path, name }) => ({ path, name })), 'cut');
  else if (action === 'paste') void pasteClipboard();
  else if (action === 'check-size' && contextTarget?.isDir) void checkFolderSize(contextTarget);
  else if (action === 'archive') void openArchiveDialog();
  else if (action === 'extract' && contextSelection[0]) extractSelectedArchive(contextSelection[0]);
  else if (action === 'run' && contextTarget) runEntry(contextTarget);
  else if (action === 'rename') openRenameDialog(contextSelection[0]);
  else if (action === 'delete') els.deleteBtn.click();
});

async function extractSelectedArchive(entry) {
  els.operationTitle.textContent = `Extracting ${entry.name}`;
  els.extractOverlay.setAttribute('aria-label', 'Extracting archive');
  els.extractOverlay.hidden = false;
  els.extractProgress.value = 0;
  els.extractPercent.textContent = '0%';
  transferInProgress = true;
  try {
    const { id } = await apiPost('/api/fs/extract', { archive: entry.path, destination: currentPath });
    let result;
    while (true) {
      const job = await apiGet(`/api/fs/extract/${encodeURIComponent(id)}`);
      const progress = Math.max(0, Math.min(100, Number(job.progress) || 0));
      els.extractProgress.value = progress;
      els.extractPercent.textContent = `${progress}%`;
      if (job.status === 'error') throw new Error(job.error || 'Could not extract archive');
      if (job.status === 'complete') {
        result = job.result;
        break;
      }
      await new Promise((resolve) => setTimeout(resolve, 250));
    }
    await new Promise((resolve) => setTimeout(resolve, 250));
    els.extractOverlay.hidden = true;
    await loadDir(currentPath);
    if (result.extracted?.length) {
      els.selectionSummary.textContent = `Extracted ${result.extracted.length} item${result.extracted.length === 1 ? '' : 's'}`;
    }
  } catch (err) {
    els.extractOverlay.hidden = true;
    alert(`Could not extract "${entry.name}".\nReason: ${err.message}`);
  } finally {
    transferInProgress = false;
    void refreshExternalChanges();
  }
}

function defaultArchiveName(selection) {
  if (selection.length !== 1) return 'Archive';
  const entry = selection[0];
  if (entry.isDir) return entry.name;
  return entry.name.replace(/\.[^.]+$/, '') || entry.name;
}

async function openArchiveDialog() {
  archiveSelection = [...contextSelection];
  if (!archiveSelection.length || archiveSelection.some((entry) => !entry.owned || entry.isSymlink)) return;
  try {
    const { formats = [] } = await apiGet('/api/fs/archive-formats');
    if (!formats.length) throw new Error('No archive tools are installed on this system.');
    els.archiveFormat.replaceChildren(...formats.map((format) => {
      const option = document.createElement('option');
      option.value = format.id;
      option.textContent = format.label;
      option.dataset.extension = format.extension;
      return option;
    }));
    if (els.archiveFormat.dataset.customDropdown === 'true') els.archiveFormat.refreshCustomDropdown();
    else enhanceSelect(els.archiveFormat);
    els.archiveName.value = defaultArchiveName(archiveSelection);
    els.archiveSelectionSummary.textContent = `${archiveSelection.length} item${archiveSelection.length === 1 ? '' : 's'} selected`;
    updateArchiveExtension();
    els.archiveModal.hidden = false;
    els.archiveName.focus();
    els.archiveName.select();
  } catch (err) {
    alert(`Could not load archive formats: ${err.message}`);
  }
}

function updateArchiveExtension() {
  const option = els.archiveFormat.selectedOptions[0];
  els.archiveExtension.textContent = option ? `The output file will end with ${option.dataset.extension}.` : '';
}

els.archiveFormat.addEventListener('change', updateArchiveExtension);
els.archiveCancelBtn.addEventListener('click', () => { els.archiveModal.hidden = true; });
els.archiveModal.addEventListener('click', (event) => {
  if (event.target === els.archiveModal) els.archiveModal.hidden = true;
});
els.archiveForm.addEventListener('submit', async (event) => {
  event.preventDefault();
  if (!archiveSelection.length || !currentPath) return;
  const name = els.archiveName.value.trim();
  const format = els.archiveFormat.value;
  if (!name || !format) return;
  els.archiveConfirmBtn.disabled = true;
  els.archiveModal.hidden = true;
  transferInProgress = true;
  els.operationTitle.textContent = `Creating ${archiveSelection.length} item${archiveSelection.length === 1 ? '' : 's'} archive`;
  els.extractOverlay.setAttribute('aria-label', 'Creating archive');
  els.extractOverlay.hidden = false;
  els.extractProgress.value = 0;
  els.extractPercent.textContent = '0%';
  try {
    const { id } = await apiPost('/api/fs/archive', {
      sources: archiveSelection.map((entry) => entry.path),
      destination: currentPath,
      name,
      format,
    });
    let result;
    while (true) {
      const job = await apiGet(`/api/fs/archive/${encodeURIComponent(id)}`);
      const progress = Math.max(0, Math.min(100, Number(job.progress) || 0));
      els.extractProgress.value = progress;
      els.extractPercent.textContent = `${progress}%`;
      if (job.status === 'error') throw new Error(job.error || 'Could not create archive');
      if (job.status === 'complete') {
        result = job.result;
        break;
      }
      await new Promise((resolve) => setTimeout(resolve, 250));
    }
    await new Promise((resolve) => setTimeout(resolve, 250));
    els.extractOverlay.hidden = true;
    await loadDir(currentPath);
    els.selectionSummary.textContent = `Created ${result.archive.split('/').at(-1)}`;
    archiveSelection = [];
  } catch (err) {
    els.extractOverlay.hidden = true;
    alert(`Could not create archive: ${err.message}`);
  } finally {
    els.archiveConfirmBtn.disabled = false;
    transferInProgress = false;
    void refreshExternalChanges();
  }
});
document.addEventListener('click', (event) => {
  if (!event.target.closest('#fileContextMenu')) els.fileContextMenu.hidden = true;
});
document.addEventListener('keydown', (event) => {
  if (event.key === 'Escape') {
    closeGuide();
    els.fileContextMenu.hidden = true;
    els.createModal.hidden = true;
    els.archiveModal.hidden = true;
    if (!els.conflictModal.hidden) resolveTransferConflict(null);
  }
});

let resolveTransferConflict = null;
function askTransferConflict(name, mode, count = 1) {
  els.conflictMessage.textContent = count > 1
    ? `${count} selected names already exist, starting with “${name}”. Overwrite all conflicts or keep all copies? (${mode === 'move' ? 'Move' : 'Copy'})`
    : `“${name}” already exists. Overwrite it or keep both? (${mode === 'move' ? 'Move' : 'Copy'})`;
  els.conflictModal.hidden = false;
  return new Promise((resolve) => { resolveTransferConflict = resolve; });
}
function finishTransferConflict(choice) {
  if (!resolveTransferConflict) return;
  els.conflictModal.hidden = true;
  const resolve = resolveTransferConflict;
  resolveTransferConflict = null;
  resolve(choice);
}
els.conflictCancelBtn.addEventListener('click', () => finishTransferConflict(null));
els.conflictSeparateBtn.addEventListener('click', () => finishTransferConflict('separate'));
els.conflictOverwriteBtn.addEventListener('click', () => finishTransferConflict('overwrite'));
els.conflictModal.addEventListener('click', (event) => {
  if (event.target === els.conflictModal) finishTransferConflict(null);
});

async function transferClipboardBatch(items, mode) {
  let conflict = null;
  while (true) {
    const names = items.map((item) => item.name);
    els.operationTitle.textContent = `${mode === 'move' ? 'Moving' : 'Copying'} ${names.length} item${names.length === 1 ? '' : 's'}`;
    els.extractProgress.value = 0;
    els.extractPercent.textContent = '0%';
    els.extractOverlay.hidden = false;
    const { id } = await apiPost('/api/fs/transfer', {
      sources: items.map((item) => item.path), toDir: currentPath, mode, conflict,
    });
    let job;
    while (true) {
      job = await apiGet(`/api/fs/transfer/${encodeURIComponent(id)}`);
      const progress = Math.max(0, Math.min(100, Number(job.progress) || 0));
      els.extractProgress.value = progress;
      els.extractPercent.textContent = `${progress}%`;
      if (job.status !== 'running') break;
      await new Promise((resolve) => setTimeout(resolve, 200));
    }
    els.extractOverlay.hidden = true;
    if (job.status === 'error') throw new Error(job.error || 'Could not copy or move files');
    if (job.status === 'complete') return job.result;
    const firstName = job.conflict?.name || names[0];
    conflict = await askTransferConflict(firstName, mode, job.conflicts?.length ?? 1);
    if (!conflict) return null;
  }
}

async function pasteClipboard() {
  if (!clipboardEntries.length || !currentPath) return;
  const mode = clipboardMode === 'cut' ? 'move' : 'copy';
  const items = clipboardEntries.filter((item) => `${currentPath.replace(/\/$/, '')}/${item.name}` !== item.path);
  if (!items.length) return;
  transferInProgress = true;
  try {
    const result = await transferClipboardBatch(items, mode);
    if (mode === 'move' && result) setClipboard([], 'copy');
    if (result?.warnings?.length) alert(result.warnings.join('\n'));
    if (result) await loadDir(currentPath);
  } catch (err) {
    els.extractOverlay.hidden = true;
    alert(`Paste failed: ${err.message}`);
    await loadDir(currentPath);
  } finally {
    transferInProgress = false;
    void refreshExternalChanges();
  }
}

// ---------- rename / move ----------

let renameTargetEntry = null;

function openRenameDialog(e) {
  if (!e || !e.owned) return;
  renameTargetEntry = e;
  els.renameFrom.textContent = e.path;
  els.renameInput.value = e.name;
  els.renameModal.hidden = false;
  els.renameInput.focus();
  els.renameInput.setSelectionRange(0, renameSelectionEnd(e));
}

els.renameCancelBtn.addEventListener('click', () => { els.renameModal.hidden = true; });

els.renameConfirmBtn.addEventListener('click', async () => {
  const newName = els.renameInput.value.trim();
  if (!renameTargetEntry || !newName) return;
  if (newName === '.' || newName === '..' || newName.includes('/')) {
    alert('Enter a name only. Folder paths are not allowed.');
    els.renameInput.focus();
    return;
  }
  const parent = renameTargetEntry.path.replace(/\/+$/, '').split('/').slice(0, -1).join('/') || '/';
  const to = parent === '/' ? `/${newName}` : `${parent}/${newName}`;
  els.renameConfirmBtn.disabled = true;
  try {
    await apiPost('/api/fs/rename', { from: renameTargetEntry.path, to });
    renameHistory.record(renameTargetEntry.path, to);
    refreshRenameHistoryButtons();
    els.renameModal.hidden = true;
    await loadDir(parent);
  } catch (err) {
    alert(`Rename failed: ${err.message}`);
  } finally {
    els.renameConfirmBtn.disabled = false;
  }
});

els.renameInput.addEventListener('keydown', (ev) => {
  if (ev.key === 'Enter') els.renameConfirmBtn.click();
});

// ---------- delete ----------

els.clearSelectionBtn.addEventListener('click', () => {
  selectEntry(-1);
});

let deleteTargetEntries = [];

els.deleteBtn.addEventListener('click', () => {
  if (transferInProgress || !els.deleteModal.hidden || document.querySelector('.modal-backdrop:not([hidden])')) return;
  const chosen = [...selectedIndices].map((i) => entries[i]).filter(Boolean);
  if (!chosen.length || chosen.some((item) => !item.owned)) return;
  deleteTargetEntries = chosen;
  els.deleteMessage.textContent = chosen.length === 1
    ? `Delete ${chosen[0].isDir ? 'folder' : 'file'} "${chosen[0].name}"?`
    : `Delete these ${chosen.length} items?`;
  els.deleteModal.hidden = false;
});

els.deleteCancelBtn.addEventListener('click', () => { els.deleteModal.hidden = true; });

els.deleteConfirmBtn.addEventListener('click', async () => {
  if (!deleteTargetEntries.length || transferInProgress) return;
  els.deleteConfirmBtn.disabled = true;
  transferInProgress = true;
  const selected = [...deleteTargetEntries];
  els.deleteModal.hidden = true;
  els.operationTitle.textContent = selected.length === 1
    ? `Deleting ${selected[0].name}`
    : `Deleting ${selected.length} items`;
  els.extractOverlay.setAttribute('aria-label', 'Deleting files');
  els.extractOverlay.hidden = false;
  els.extractProgress.removeAttribute('value');
  els.extractPercent.textContent = 'Counting…';
  els.extractDetails.textContent = 'Scanning selected files';
  try {
    const { id } = await apiPost('/api/fs/delete-jobs', { paths: selected.map((entry) => entry.path) });
    let job;
    while (true) {
      job = await apiGet(`/api/fs/delete-jobs/${encodeURIComponent(id)}`);
      if (job.phase === 'scan') {
        els.extractProgress.removeAttribute('value');
        els.extractPercent.textContent = 'Counting…';
        els.extractDetails.textContent = 'Scanning selected files';
      } else {
        const progress = Math.max(0, Math.min(99, Number(job.progress) || 0));
        els.extractProgress.value = progress;
        els.extractPercent.textContent = `${progress}%`;
        const currentName = String(job.current || '').split('/').filter(Boolean).at(-1) || '';
        els.extractDetails.textContent = `${currentName ? `Deleting ${currentName} · ` : ''}${job.completed} / ${job.total ?? 0} items`;
      }
      if (job.status !== 'running') break;
      await new Promise((resolve) => setTimeout(resolve, 200));
    }
    if (job.status === 'error') {
      const failed = (job.errors || []).slice(0, 4)
        .map((item) => `${item.path || '(selected item)'}: ${item.error}`)
        .join('\n');
      throw new Error(`${job.error || 'Delete failed'}${failed ? `\n${failed}` : ''}`);
    }
    els.extractProgress.value = 100;
    els.extractPercent.textContent = '100%';
    deleteTargetEntries = [];
    await new Promise((resolve) => setTimeout(resolve, 180));
    els.extractOverlay.hidden = true;
    await loadDir(currentPath);
    els.selectionSummary.textContent = `Deleted ${job.deleted} item${job.deleted === 1 ? '' : 's'}`;
  } catch (err) {
    els.extractOverlay.hidden = true;
    await loadDir(currentPath).catch(() => {});
    alert(`Delete failed: ${err.message}`);
  } finally {
    transferInProgress = false;
    els.deleteConfirmBtn.disabled = false;
    void refreshExternalChanges();
  }
});

// ---------- path input + nav ----------

els.pathInput.addEventListener('keydown', (ev) => {
  if (ev.key === 'Enter') {
    const p = els.pathInput.value.trim();
    if (p) navigate(p);
  }
});

els.pathInput.addEventListener('blur', () => {
  requestAnimationFrame(() => {
    els.pathInput.scrollLeft = els.pathInput.scrollWidth;
  });
});

els.searchBtn.addEventListener('click', () => {
  if (els.searchInput.hidden) openSearch();
  else closeSearch();
});

els.searchInput.addEventListener('input', () => {
  clearTimeout(searchDebounceTimer);
  searchDebounceTimer = setTimeout(() => { void refreshRecursiveSearch(); }, 220);
});

async function refreshExternalChanges() {
  if (!currentPath || transferInProgress || document.visibilityState === 'hidden') return;
  if (externalRefreshInFlight) {
    externalRefreshQueued = true;
    return;
  }
  externalRefreshInFlight = true;
  const requestedPath = currentPath;
  const loadId = directoryLoadId;
  try {
    const data = await apiGet(`/api/fs/list?path=${encodeURIComponent(requestedPath)}`);
    if (loadId !== directoryLoadId || requestedPath !== currentPath) return;
    const nextEntries = data.entries ?? [];
    const nextSnapshot = JSON.stringify(nextEntries.map((entry) => [entry.path, entry.mtimeMs, entry.size, entry.isDir]));
    if (nextSnapshot !== directorySnapshot) {
      const selectedPaths = new Set([...selectedIndices].map((index) => entries[index]?.path).filter(Boolean));
      const scrollTop = els.tableWrap.scrollTop;
      const scrollLeft = els.tableWrap.scrollLeft;
      allEntries = nextEntries;
      directorySnapshot = nextSnapshot;
      baseEntries = await filterChooserEntries(allEntries, getChooserFilter(activeChooser));
      if (loadId !== directoryLoadId || requestedPath !== currentPath) return;
      if (els.searchInput.value.trim()) {
        await refreshRecursiveSearch();
        return;
      }
      entries = [...baseEntries];
      selectedIndices = new Set(entries.flatMap((entry, index) => selectedPaths.has(entry.path) ? [index] : []));
      selectedIndex = selectedIndices.values().next().value ?? -1;
      const selectionWasRemoved = [...selectedPaths].some((path) => !entries.some((entry) => entry.path === path));
      renderCurrentView();
      if (selectionWasRemoved) clearPreview();
      refreshSelectionState(selectedIndex, {suppressPreview: true});
      requestAnimationFrame(() => {
        if (loadId === directoryLoadId && requestedPath === currentPath) {
          els.tableWrap.scrollTop = scrollTop;
          els.tableWrap.scrollLeft = scrollLeft;
        }
      });
    } else if (els.searchInput.value.trim()) {
      await refreshRecursiveSearch();
    }
    if (externalRefreshError) {
      externalRefreshError = '';
      if (!pendingDirectoryNotice) els.errorState.hidden = true;
    }
  } catch (error) {
    if (loadId !== directoryLoadId || requestedPath !== currentPath) return;
    if (error.code === 'FILE_NOT_FOUND' || error.status === 404) {
      allEntries = [];
      baseEntries = [];
      entries = [];
      directorySnapshot = '';
      selectedIndices.clear();
      selectedIndex = -1;
      clearPreview();
      renderCurrentView();
      await recoverDeletedDirectory(requestedPath, loadId);
      return;
    }
    const message = `Cannot refresh ${requestedPath}: ${error.message}`;
    if (externalRefreshError !== message) {
      externalRefreshError = message;
      els.errorState.textContent = message;
      els.errorState.hidden = false;
    }
  } finally {
    externalRefreshInFlight = false;
    if (externalRefreshQueued) {
      externalRefreshQueued = false;
      queueMicrotask(() => { void refreshExternalChanges(); });
    }
  }
}

setInterval(() => { void refreshExternalChanges(); }, 1000);
window.addEventListener('focus', () => { void refreshExternalChanges(); });
window.addEventListener('pageshow', () => { void refreshExternalChanges(); });
document.addEventListener('visibilitychange', () => {
  if (document.visibilityState === 'visible') void refreshExternalChanges();
});

els.searchInput.addEventListener('blur', () => {
  setTimeout(() => {
    if (!els.searchInput.hidden && !els.searchInput.value.trim() && document.activeElement !== els.searchInput) {
      closeSearch({ focusButton: false, render: false });
    }
  }, 0);
});

els.searchInput.addEventListener('keydown', (ev) => {
  if (ev.key === 'Escape') {
    ev.preventDefault();
    closeSearch();
  }
});

els.breadcrumb.addEventListener('wheel', (ev) => {
  if (els.breadcrumb.scrollWidth <= els.breadcrumb.clientWidth) return;
  const delta = ev.deltaX || ev.deltaY;
  if (!delta) return;
  els.breadcrumb.scrollLeft += delta;
  if (ev.deltaX === 0) ev.preventDefault();
}, { passive: false });

els.chooserFilterRow.addEventListener('wheel', (ev) => {
  if (els.chooserFilterRow.scrollWidth <= els.chooserFilterRow.clientWidth) return;
  const delta = ev.deltaX || ev.deltaY;
  if (!delta) return;
  els.chooserFilterRow.scrollLeft += delta;
  if (ev.deltaX === 0) ev.preventDefault();
}, { passive: false });

els.upBtn.addEventListener('click', () => {
  if (!currentPath) return;
  const parent = currentPath.replace(/\/+$/, '').split('/').slice(0, -1).join('/') || '/';
  navigate(parent);
});

els.quickLinks.addEventListener('click', (ev) => {
  const btn = ev.target.closest('.nav-item');
  if (!btn) return;
  navigate(resolveQuickPath(btn.dataset.path));
});

// Disable the context menu to prevent opening DevTools or Inspect.
document.addEventListener('contextmenu', (ev) => ev.preventDefault());

// ---------- keyboard ----------

document.addEventListener('keydown', (ev) => {
  const mod = ev.ctrlKey;
  if (mod && (ev.key.toLowerCase() === 'f' || ev.code === 'KeyF')) {
    ev.preventDefault();
    openSearch();
    return;
  }
  if (ev.target.tagName === 'INPUT' || ev.target.tagName === 'TEXTAREA' || ev.target.isContentEditable) return;
  if (ev.key === 'Delete') {
    ev.preventDefault();
    if (!ev.repeat && !transferInProgress && els.deleteModal.hidden && !document.querySelector('.modal-backdrop:not([hidden])')) {
      els.deleteBtn.click();
    }
    return;
  }
  if (ev.ctrlKey && ev.key.toLowerCase() === 'z') {
    ev.preventDefault();
    void applyRenameHistory('undo');
    return;
  }
  if (ev.ctrlKey && ev.key.toLowerCase() === 'y') {
    ev.preventDefault();
    void applyRenameHistory('redo');
    return;
  }
  if (mod && (ev.key.toLowerCase() === 'a' || ev.code === 'KeyA')) {
    if (entries.length) {
      ev.preventDefault();
      selectedIndices = new Set(entries.map((_, index) => index));
      selectedIndex = entries.length - 1;
      refreshSelectionState(selectedIndex);
    }
    return;
  }
  if (mod && ['c', 'x'].includes(ev.key.toLowerCase())) {
    const chosen = [...selectedIndices].map((i) => entries[i]).filter(Boolean);
    if (chosen.length) {
      ev.preventDefault();
      if (chosen.some((item) => !item.owned)) {
        alert('Some selected items cannot be copied or moved because they are not owned by you.');
        return;
      }
      setClipboard(chosen.map(({ path, name }) => ({ path, name })),
        ev.key.toLowerCase() === 'x' ? 'cut' : 'copy');
    }
    return;
  }
  if (mod && ev.key.toLowerCase() === 'v') {
    if (clipboardEntries.length) { ev.preventDefault(); pasteClipboard(); }
    return;
  }
  if (ev.key === 'F2') {
    const selected = selectedIndices.size === 1 ? entries[selectedIndex] : null;
    if (selected?.owned) {
      ev.preventDefault();
      openRenameDialog(selected);
    }
    return;
  }
  if (ev.key === 'ArrowDown') {
    ev.preventDefault();
    const next = Math.min(selectedIndex + 1, entries.length - 1);
    while (viewMode === 'list' && listRenderOffset <= next && listRenderOffset < listRenderEntries.length) appendRowsBatch();
    const row = els.fileRows.querySelector(`tr[data-index="${next}"]`);
    if (next >= 0 && row) { row.focus(); row.scrollIntoView({ block: 'nearest' }); selectEntry(next); }
  } else if (ev.key === 'ArrowUp') {
    ev.preventDefault();
    const next = Math.max(selectedIndex - 1, 0);
    const row = els.fileRows.querySelector(`tr[data-index="${next}"]`);
    if (next >= 0 && row) { row.focus(); row.scrollIntoView({ block: 'nearest' }); selectEntry(next); }
  } else if (ev.key === 'Backspace' && selectedIndex < 0) {
    els.upBtn.click();
  } else if (ev.key === 'F5') {
    loadDir(currentPath);
  }
}, { capture: true });

// ---------- boot ----------

window.addEventListener('hashchange', () => {
  const p = pathFromHash();
  if (p !== currentPath) loadDir(p);
});

async function boot() {
  let pendingRequest = null;
  try {
    const cfg = await apiGet('/api/config');
    homedir = cfg.home ?? null;
    downloadsPath = cfg.downloads ?? (homedir ? `${homedir.replace(/\/$/, '')}/Downloads` : null);
  } catch { /* ignore */ }

  try {
    const { id: assignedId } = await apiGet('/api/chooser/claim-window');
    const { requests = [] } = await apiGet('/api/chooser/pending?includeSeparate=true');
    pendingRequest = assignedId
      ? requests.find((request) => request.id === assignedId) ?? null
      : requests.find((request) => !request.separateWindow && !seenChooserIds.has(request.id)) ?? null;
  } catch { /* ignore */ }

  if (pendingRequest) {
    seenChooserIds.add(pendingRequest.id);
    activeChooser = pendingRequest;
    setupChooserFilters(pendingRequest);
    els.openBtn.textContent = pendingRequest.mode === 'save' ? 'Save here' : pendingRequest.mode === 'savefiles' ? 'Choose folder' : 'Select';
  }
  let launchEntries = [];
  const revealTargets = new URLSearchParams(location.search).getAll('reveal');
  if (!pendingRequest && !revealTargets.length) {
    try { ({ entries: launchEntries = [] } = await apiGet('/api/launch/claim')); }
    catch { /* Normal launches also work with older servers. */ }
  }
  const launchFolders = groupLaunchEntries(launchEntries);
  const requested = launchEntries[0];
  const requestedFolder = requested?.isDir ? requested.path
    : requested ? requested.path.slice(0, requested.path.lastIndexOf('/')) || '/' : null;
  const initial = pendingRequest?.currentFolder || requestedFolder ||
    (location.hash.startsWith('#p=') ? pathFromHash() : null) || downloadsPath || '/Downloads';
  applyViewMode();
  history.replaceState(null, '', `#p=${encodePath(initial)}`);
  try {
    await loadDir(initial);
    const targets = launchFolders[0]?.paths ?? revealTargets;
    revealFiles(targets, {
      entries,
      materialize(index) {
        while (viewMode === 'list' && listRenderOffset <= index && listRenderOffset < listRenderEntries.length) appendRowsBatch();
      },
      select: selectEntry,
      element(index) {
        return viewMode === 'list'
          ? els.fileRows.querySelector(`tr[data-index="${index}"]`)
          : els.gridWrap.querySelectorAll('.grid-item')[index];
      },
    });
    // Each additional folder gets a file-manager view with its own highlights.
    for (const group of launchFolders.slice(1)) {
      const query = new URLSearchParams();
      for (const path of group.paths) query.append('reveal', path);
      window.open(`/${query.size ? '?' + query : ''}#p=${encodePath(group.folder)}`, '_blank');
    }
    // Reveal hints are one-shot; refresh should not reselect a stale request.
    if (revealTargets.length) history.replaceState(null, '', `#p=${encodePath(currentPath)}`);
  } finally {
    document.documentElement.classList.remove('app-booting');
    setInterval(pollChooserRequests, 700);
  }
}

boot();
