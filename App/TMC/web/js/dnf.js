'use strict';

const $ = (id) => document.getElementById(id);
const api = async (url, options = {}) => {
  const response = await fetch(url, { ...options, headers: { ...(options.body && typeof options.body === 'string' ? { 'Content-Type': 'application/json' } : {}), ...(options.headers || {}) } });
  const result = await response.json().catch(() => ({}));
  if (!response.ok) throw new Error(result.error || `Request failed (${response.status})`);
  return result;
};

const applyButton = $('apply-button');
const trigger = $('mirror-trigger');
const menu = $('mirror-menu');
const hint = $('mirror-hint');
const statusLine = $('status-line');
const appliedState = $('applied-state');

let options = [];       // { id, label, current, disabled }
let selectedId = '';
let dirty = false;

const optionById = (id) => options.find((entry) => entry.id === id);

/* ---------------- mirror dropdown (mirrors wallpaper.js) ---------------- */
function closeMenu() {
  menu.hidden = true;
  trigger.setAttribute('aria-expanded', 'false');
}

function openMenu(focusOption = false) {
  if (!options.length) return;
  closeMenu();
  menu.replaceChildren(...options.map((entry) => {
    const item = document.createElement('button');
    item.type = 'button';
    item.className = 'mirror-select-option';
    item.setAttribute('role', 'option');
    item.setAttribute('aria-selected', String(entry.id === selectedId));
    item.disabled = entry.disabled;
    const label = document.createElement('span');
    label.textContent = entry.label;
    item.append(label);
    if (entry.current) {
      const mark = document.createElement('span');
      mark.className = 'mirror-select-mark';
      mark.textContent = 'current';
      item.append(mark);
    }
    item.addEventListener('click', () => {
      if (!entry.disabled && entry.id !== selectedId) select(entry.id);
      closeMenu();
      trigger.focus();
    });
    item.addEventListener('keydown', (event) => {
      const list = [...menu.querySelectorAll('.mirror-select-option:not(:disabled)')];
      const index = list.indexOf(item);
      let next = null;
      if (event.key === 'ArrowDown') next = list[Math.min(list.length - 1, index + 1)];
      if (event.key === 'ArrowUp') next = list[Math.max(0, index - 1)];
      if (event.key === 'Home') next = list[0];
      if (event.key === 'End') next = list.at(-1);
      if (next) { event.preventDefault(); next.focus(); }
      if (event.key === 'Escape') { event.preventDefault(); closeMenu(); trigger.focus(); }
      if (event.key === 'Enter') { event.preventDefault(); item.click(); }
    });
    return item;
  }));
  menu.hidden = false;
  trigger.setAttribute('aria-expanded', 'true');
  const rect = trigger.getBoundingClientRect();
  const width = Math.min(Math.max(rect.width, 260), innerWidth - 16);
  menu.style.width = `${width}px`;
  menu.style.left = `${Math.max(8, Math.min(rect.left, innerWidth - width - 8))}px`;
  const below = innerHeight - rect.bottom - 8;
  const above = rect.top - 8;
  const upward = below < 180 && above > below;
  menu.style.maxHeight = `${Math.max(48, Math.min(280, upward ? above : below))}px`;
  menu.style.top = upward ? 'auto' : `${rect.bottom + 4}px`;
  menu.style.bottom = upward ? `${innerHeight - rect.top + 4}px` : 'auto';
  if (focusOption) (menu.querySelector('[aria-selected="true"]') || menu.querySelector('button:not(:disabled)'))?.focus();
}

trigger.addEventListener('click', () => (menu.hidden ? openMenu(false) : closeMenu()));
trigger.addEventListener('keydown', (event) => {
  if (['ArrowDown', 'ArrowUp', 'Enter', ' '].includes(event.key)) { event.preventDefault(); openMenu(true); }
  if (event.key === 'Escape') closeMenu();
});
document.addEventListener('pointerdown', (event) => {
  if (!menu.hidden && !trigger.contains(event.target) && !menu.contains(event.target)) closeMenu();
});
window.addEventListener('resize', closeMenu);
document.addEventListener('scroll', closeMenu, true);

/* ---------------- page state ---------------- */
function syncLabel() {
  const entry = optionById(selectedId);
  trigger.textContent = entry ? entry.label : 'Choose mirror…';
}

function setHint() {
  const entry = optionById(selectedId);
  if (!entry) { hint.textContent = ''; return; }
  if (entry.current) {
    hint.textContent = `${entry.label} is already active. System downloads already use this server.`;
  } else {
    hint.textContent = `Switch all system package downloads to ${entry.label} only.`;
  }
}

function refreshApply() {
  applyButton.disabled = !dirty;
}

function select(id) {
  selectedId = id;
  dirty = true;
  syncLabel();
  setHint();
  refreshApply();
}

function showStatus(message, kind) {
  statusLine.textContent = message || '';
  statusLine.classList.toggle('error', kind === 'error');
  statusLine.classList.toggle('ok', kind === 'ok');
}

/* ---------------- load + apply ---------------- */
async function loadState() {
  const state = await api('/api/dnf-mirror');
  const presets = state.presets || [];
  options = presets.map((entry) => ({ id: entry.id, label: entry.label, current: Boolean(entry.selected), disabled: false }));
  const defaultId = presets.some((entry) => entry.id === state.default) ? state.default : options[0]?.id;

  const currentEntry = options.find((entry) => entry.current);
  selectedId = (currentEntry || (defaultId ? optionById(defaultId) : null) || options[0]).id;
  // When the repository matches no preset (e.g. it was hand-edited), arm
  // Apply so the configured default preset can be restored in one click.
  dirty = !currentEntry;

  appliedState.textContent = state.applied && state.applied.preset
    ? `Last applied: ${state.applied.preset}`
    : '';

  syncLabel();
  setHint();
  refreshApply();
}

async function apply() {
  showStatus('', '');
  applyButton.disabled = true;
  try {
    const body = { preset: selectedId };
    const result = await api('/api/dnf-mirror', { method: 'POST', body: JSON.stringify(body) });
    showStatus(result.message || 'DNF mirror updated', 'ok');
    await loadState();
  } catch (error) {
    showStatus(error.message || 'Apply failed', 'error');
    applyButton.disabled = false;
  }
}

applyButton.addEventListener('click', apply);

loadState().catch((error) => {
  showStatus(`Could not load mirror state: ${error.message}`, 'error');
});
