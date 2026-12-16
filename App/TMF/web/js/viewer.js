// Owner: Time And Time Studio
// Date: 2026-10-11 19:30 +0700

import { createVideoPlayer, createAudioPlayer, createZoomableImage } from './media.js?v=2';
import './window-session.js';

const $ = (sel) => document.querySelector(sel);

const els = {
  name: $('#viewerName'),
  meta: $('#viewerMeta'),
  loading: $('#viewerLoading'),
  error: $('#viewerError'),
  content: $('#viewerContent'),
  findToggle: $('#viewerFindToggle'),
  findBar: $('#viewerFind'),
  findInput: $('#viewerFindInput'),
  findCount: $('#viewerFindCount'),
  findPrevious: $('#viewerFindPrevious'),
  findNext: $('#viewerFindNext'),
  findClose: $('#viewerFindClose'),
  save: $('#viewerSave'),
  saveStatus: $('#viewerSaveStatus'),
};

let editor = null;
let editablePath = null;

function qs(name) {
  return new URLSearchParams(location.search).get(name);
}

async function fetchJson(url) {
  const res = await fetch(url);
  const data = await res.json().catch(() => ({}));
  if (!res.ok) throw new Error(data?.error?.message ?? `HTTP ${res.status}`);
  return data;
}

function formatMtime(iso) {
  if (!iso) return '';
  return new Date(iso).toLocaleString();
}

function renderText(data, editable = false) {
  els.content.classList.add('viewer-scrollable');
  if (data.isBinary) {
    const head = document.createElement('div');
    head.className = 'viewer-note';
    head.textContent = 'Binary file — hex dump (first 4 KB)';
    const hex = document.createElement('pre');
    hex.className = 'viewer-hex';
    hex.textContent = data.hex;
    els.content.append(head, hex);
    setupTextFind(hex);
  } else {
    if (data.truncated) {
      const note = document.createElement('div');
      note.className = 'viewer-note';
      note.textContent = 'Showing first 32 MB — this file exceeds the editor limit';
      els.content.appendChild(note);
    }
    if (editable) {
      editor = document.createElement('textarea');
      editor.className = 'viewer-editor';
      editor.spellcheck = false;
      editor.value = data.text;
      els.content.appendChild(editor);
      setupEditorFind(editor);
      els.save.hidden = false;
    } else {
      const pre = document.createElement('pre');
      pre.className = 'viewer-text';
      pre.textContent = data.text;
      els.content.appendChild(pre);
      setupTextFind(pre);
    }
  }
}

function setupEditorFind(textarea) {
  els.findToggle.hidden = false;
  const matches = () => {
    const query = els.findInput.value;
    const haystack = textarea.value.toLocaleLowerCase();
    const needle = query.toLocaleLowerCase();
    const found = [];
    if (needle) {
      let position = 0;
      while (found.length < 5000) {
        position = haystack.indexOf(needle, position);
        if (position < 0) break;
        found.push(position);
        position += Math.max(needle.length, 1);
      }
    }
    els.findCount.textContent = found.length ? `${found.length}${found.length === 5000 ? '+' : ''} matches` : (needle ? 'No matches' : '');
    return found;
  };
  let index = -1;
  const go = (direction) => {
    const found = matches();
    if (!found.length) return;
    index = (index + direction + found.length) % found.length;
    const start = found[index];
    textarea.focus();
    textarea.setSelectionRange(start, start + els.findInput.value.length);
    els.findCount.textContent = `${index + 1} / ${found.length}${found.length === 5000 ? '+' : ''}`;
  };
  els.findInput.addEventListener('input', () => { index = -1; matches(); });
  els.findInput.addEventListener('keydown', (event) => {
    if (event.key === 'Enter') { event.preventDefault(); go(event.shiftKey ? -1 : 1); }
    else if (event.key === 'Escape') { event.preventDefault(); closeTextFind(); }
  });
  els.findNext.addEventListener('click', () => go(1));
  els.findPrevious.addEventListener('click', () => go(-1));
}

els.save.addEventListener('click', async () => {
  if (!editor || !editablePath) return;
  els.save.disabled = true;
  els.saveStatus.textContent = 'Saving…';
  try {
    const response = await fetch(`/api/fs/text/save?path=${encodeURIComponent(editablePath)}`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ path: editablePath, text: editor.value }),
    });
    const result = await response.json().catch(() => ({}));
    if (!response.ok) throw new Error(result?.error?.message ?? `HTTP ${response.status}`);
    els.saveStatus.textContent = 'Saved';
    setTimeout(() => { els.saveStatus.textContent = ''; }, 1600);
  } catch (error) {
    els.saveStatus.textContent = error.message;
  } finally {
    els.save.disabled = false;
  }
});

document.addEventListener('keydown', (event) => {
  if (event.ctrlKey && event.key.toLowerCase() === 's' && editor) {
    event.preventDefault();
    els.save.click();
  }
});

function setupTextFind(textElement) {
  const source = textElement.textContent;
  let matches = [];
  let active = -1;
  els.findToggle.hidden = false;

  const moveTo = (index) => {
    const marks = textElement.querySelectorAll('.viewer-match');
    if (!marks.length) return;
    active = (index + marks.length) % marks.length;
    marks.forEach((mark, i) => mark.classList.toggle('is-current', i === active));
    els.findCount.textContent = `${active + 1} / ${matches.length}${matches.length === 5000 ? '+' : ''}`;
    marks[active].scrollIntoView({ block: 'center' });
  };

  const search = () => {
    const query = els.findInput.value;
    const needle = query.toLocaleLowerCase();
    const haystack = source.toLocaleLowerCase();
    matches = [];
    if (needle) {
      let cursor = 0;
      while (matches.length < 5000) {
        const at = haystack.indexOf(needle, cursor);
        if (at < 0) break;
        matches.push(at);
        cursor = at + Math.max(needle.length, 1);
      }
    }

    textElement.replaceChildren();
    if (!matches.length) {
      textElement.textContent = source;
      active = -1;
      els.findCount.textContent = needle ? 'No matches' : '';
      return;
    }

    let cursor = 0;
    matches.forEach((at, index) => {
      textElement.append(document.createTextNode(source.slice(cursor, at)));
      const mark = document.createElement('mark');
      mark.className = 'viewer-match';
      mark.textContent = source.slice(at, at + query.length);
      mark.dataset.match = String(index);
      textElement.append(mark);
      cursor = at + query.length;
    });
    textElement.append(document.createTextNode(source.slice(cursor)));
    active = -1;
    els.findCount.textContent = matches.length === 5000 ? '5000+ matches' : `${matches.length} matches`;
    moveTo(0);
  };

  els.findInput.addEventListener('input', search);
  els.findInput.addEventListener('keydown', (event) => {
    if (event.key === 'Enter') {
      event.preventDefault();
      moveTo(active + (event.shiftKey ? -1 : 1));
    } else if (event.key === 'Escape') {
      event.preventDefault();
      closeTextFind();
    }
  });
  els.findNext.addEventListener('click', () => moveTo(active + 1));
  els.findPrevious.addEventListener('click', () => moveTo(active - 1));
}

function openTextFind() {
  if (els.findToggle.hidden) return;
  els.findBar.hidden = false;
  els.findInput.focus();
  els.findInput.select();
  els.findInput.dispatchEvent(new Event('input'));
}

function closeTextFind() {
  els.findBar.hidden = true;
  els.findInput.value = '';
  els.findInput.dispatchEvent(new Event('input'));
  els.findToggle.focus();
}

els.findToggle.addEventListener('click', openTextFind);
els.findClose.addEventListener('click', closeTextFind);
document.addEventListener('keydown', (event) => {
  if (event.ctrlKey && event.key.toLowerCase() === 'f') {
    event.preventDefault();
    openTextFind();
  } else if (event.key === 'Escape' && !els.findBar.hidden) {
    closeTextFind();
  }
});

let currentMediaPlayer = null;

function renderMedia(entry) {
  if (entry.kind === 'image') {
    const zoom = createZoomableImage(`/api/fs/content?path=${encodeURIComponent(entry.path)}`, entry.name);
    els.content.appendChild(zoom);
  } else if (entry.kind === 'video') {
    const player = createVideoPlayer(entry.path, { width: 960, fps: 24 });
    currentMediaPlayer = player;
    els.content.appendChild(player);
  } else if (entry.kind === 'audio') {
    const player = createAudioPlayer(entry.path);
    currentMediaPlayer = player;
    els.content.appendChild(player);
  }
}

// Stop ffplay and streams when the viewer closes, even while the page is unloading.
window.addEventListener('pagehide', () => {
  if (currentMediaPlayer?._destroy) currentMediaPlayer._destroy();
  currentMediaPlayer = null;
});

// Disable the context menu to prevent opening DevTools or Inspect.
document.addEventListener('contextmenu', (ev) => ev.preventDefault());

async function boot() {
  const rawPath = qs('path');
  const forceText = qs('text') === '1';

  if (!rawPath) {
    els.loading.hidden = true;
    els.error.textContent = 'Missing ?path= parameter';
    els.error.hidden = false;
    return;
  }

  try {
    const entry = await fetchJson(`/api/fs/stat?path=${encodeURIComponent(rawPath)}`);
    els.name.textContent = entry.name;
    els.meta.textContent = `${entry.sizeText ?? ''} · ${formatMtime(entry.mtime)}`;
    document.title = `${entry.name} — TMF`;

    if (entry.isDir) {
      els.loading.hidden = true;
      els.error.textContent = 'This is a folder — open it in the main window';
      els.error.hidden = false;
      return;
    }

    els.loading.hidden = true;
    els.content.hidden = false;

    if (forceText || entry.kind === 'other') {
      const data = await fetchJson(`/api/fs/text?path=${encodeURIComponent(entry.path)}`);
      editablePath = forceText && !data.isBinary && !data.truncated ? entry.path : null;
      renderText(data, Boolean(editablePath));
    } else if (entry.kind === 'image' || entry.kind === 'video' || entry.kind === 'audio') {
      renderMedia(entry);
    } else {
      const data = await fetchJson(`/api/fs/text?path=${encodeURIComponent(entry.path)}`);
      renderText(data);
    }
  } catch (err) {
    els.loading.hidden = true;
    els.error.textContent = err.message;
    els.error.hidden = false;
  }
}

boot();
