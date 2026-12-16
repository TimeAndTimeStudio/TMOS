// TMSystem — Client Entry & Hash Router
// Date: 2026-11-16

import { api } from './api.js';
import { el, fill, errorState, toast } from './ui.js';

let appConfig = null;
let prefillParams = null;

// Read and strip prefill parameters from search query (e.g. ?name=...&cwd=...&command=...#startup)
function consumePrefillParams() {
  const url = new URL(window.location.href);
  const name = url.searchParams.get('name');
  const cwd = url.searchParams.get('cwd');
  const command = url.searchParams.get('command');

  if (name || cwd || command) {
    prefillParams = { name, cwd, command };
    // Clean up URL query parameters without triggering reload
    const cleanUrl = window.location.pathname + window.location.hash;
    window.history.replaceState(null, '', cleanUrl);
  }
}

export function getPrefillParams() {
  const params = prefillParams;
  prefillParams = null; // consume once
  return params;
}

export function getConfig() {
  return appConfig;
}

function updateNav(activeTab) {
  const tabFiles = document.getElementById('tab-files');
  const tabStartup = document.getElementById('tab-startup');
  const tabTerminal = document.getElementById('tab-terminal');

  if (tabFiles) tabFiles.setAttribute('aria-selected', String(activeTab === 'files'));
  if (tabStartup) tabStartup.setAttribute('aria-selected', String(activeTab === 'startup'));
  if (tabTerminal) tabTerminal.setAttribute('aria-selected', String(activeTab === 'terminal'));

  const navFiles = document.getElementById('nav-files');
  const navStartup = document.getElementById('nav-startup');
  if (navFiles) navFiles.classList.toggle('active', activeTab === 'files');
  if (navStartup) navStartup.classList.toggle('active', activeTab === 'startup');
}

function formatSessionDate(ts) {
  if (!ts) return '';
  const d = new Date(ts);
  if (isNaN(d.getTime())) return '';
  const yyyy = d.getFullYear();
  const mm = String(d.getMonth() + 1).padStart(2, '0');
  const dd = String(d.getDate()).padStart(2, '0');
  const hh = String(d.getHours()).padStart(2, '0');
  const min = String(d.getMinutes()).padStart(2, '0');
  return `${yyyy}-${mm}-${dd} ${hh}:${min}`;
}

async function renderTerminalSessions(container) {
  fill(container, el('div', { class: 'empty', style: 'padding: 24px; color: var(--muted);' }, ['Loading terminal sessions']));

  try {
    const data = await api('GET', '/tmt/api/terminal');
    const sessions = (data && data.sessions) || [];

    if (sessions.length === 0) {
      fill(container, el('div', { class: 'empty', style: 'text-align: center; padding: 40px 16px;' }, [
        el('h2', { style: 'margin-bottom: 8px;' }, ['No active terminal sessions']),
        el('p', { class: 'hint' }, ['No terminal sessions are currently running.']),
      ]));
      return;
    }

    // Sort newest first
    sessions.sort((a, b) => (b.createdAt || 0) - (a.createdAt || 0));

    const rows = el('div', { class: 'rows' }, sessions.map((sess, idx) => {
      const shortId = (sess.id || '').slice(0, 8);
      const isRunning = sess.state === 'running';

      return el('div', { class: 'item' }, [
        el('div', { class: 'item-main' }, [
          el('div', { style: 'display: flex; align-items: center; gap: 8px;' }, [
            el('span', { class: 'mono-hash', style: 'font-weight: 600;' }, [`Session #${sessions.length - idx} (${shortId})`]),
            el('span', { class: 'badge muted', style: 'font-size: 11px;' }, [sess.state.toUpperCase()]),
          ]),
          el('div', { class: 'item-meta', style: 'margin-top: 4px; font-size: 12px; color: var(--muted);' }, [
            el('span', { class: 'mono' }, [`${sess.cols || 80}x${sess.rows || 24}`]),
            el('span', { class: 'mono' }, [sess.shell || '/bin/bash']),
            el('span', { class: 'meta-date' }, [formatSessionDate(sess.createdAt)]),
          ]),
        ]),
        el('div', { class: 'item-side', style: 'display: flex; gap: 8px;' }, [
          el('button', {
            type: 'button',
            class: 'btn primary btn-sm',
            onClick: () => {
              window.open(`/terminal?session=${encodeURIComponent(sess.id)}`, '_blank');
            },
          }, ['Continue']),
          el('button', {
            type: 'button',
            class: 'btn danger btn-sm',
            onClick: async () => {
              try {
                await api('DELETE', `/tmt/api/terminal/${encodeURIComponent(sess.id)}`);
                toast(`Session ${shortId} closed`);
                await renderTerminalSessions(container);
              } catch (err) {
                toast(err.message, true);
              }
            },
          }, ['Close']),
        ]),
      ]);
    }));

    fill(container, rows);
  } catch (err) {
    fill(container, el('div', { class: 'empty err' }, [`Failed to load sessions: ${err.message}`]));
  }
}

export function openTerminalModal() {
  const modal = document.getElementById('terminalModal');
  const listContainer = document.getElementById('terminalSessionsList');
  const closeBtn = document.getElementById('terminalModalClose');
  const newBtn = document.getElementById('terminalModalNew');

  if (!modal || !listContainer) return;

  if (closeBtn && !closeBtn._bound) {
    closeBtn._bound = true;
    closeBtn.addEventListener('click', () => modal.close());
  }

  if (newBtn && !newBtn._bound) {
    newBtn._bound = true;
    newBtn.addEventListener('click', () => {
      window.open('/terminal', '_blank');
      setTimeout(() => {
        if (modal.open) renderTerminalSessions(listContainer);
      }, 600);
      setTimeout(() => {
        if (modal.open) renderTerminalSessions(listContainer);
      }, 1500);
    });
  }

  if (!modal._focusBound) {
    modal._focusBound = true;
    window.addEventListener('focus', () => {
      if (modal.open) renderTerminalSessions(listContainer);
    });
  }

  if (!modal._escBound) {
    modal._escBound = true;
    modal.addEventListener('cancel', () => modal.close());
  }

  renderTerminalSessions(listContainer);
  modal.showModal();
}

function renderHomePage(view) {
  document.title = 'TMSystem';

  const menuItems = [
    {
      id: 'files',
      title: 'Files',
      subtitle: 'Browse, manage, and upload server files across the system',
      badge: 'FILES',
      href: '#files',
      action: () => { window.location.hash = '#files'; },
    },
    {
      id: 'disks',
      title: 'Disks',
      subtitle: 'Mount, auto-mount, format, and partition non-system disks',
      badge: 'DISKS',
      href: '#disks',
      action: () => { window.location.hash = '#disks'; },
    },
    {
      id: 'startup',
      title: 'Startup',
      subtitle: 'Configure and monitor commands run at boot in persistent sessions',
      badge: 'STARTUP',
      href: '#startup',
      action: () => { window.location.hash = '#startup'; },
    },
    {
      id: 'firewall',
      title: 'Firewall',
      subtitle: 'Allow and manage open firewall ports and services (22, 8000, 8005, and custom)',
      badge: 'FIREWALL',
      href: '#firewall',
      action: () => { window.location.hash = '#firewall'; },
    },
    {
      id: 'settings',
      title: 'Settings',
      subtitle: 'Schedule server shutdown and sync system time to UTC+7 (Asia/Bangkok)',
      badge: 'SETTINGS',
      href: '#settings',
      action: () => { window.location.hash = '#settings'; },
    },
    {
      id: 'terminal',
      title: 'Terminal',
      subtitle: 'Manage and connect to active shell sessions with full terminal access',
      badge: 'TERMINAL',
      href: 'javascript:void(0)',
      action: () => { openTerminalModal(); },
    },
  ];

  const rows = el('div', { class: 'rows', style: 'margin-top: 24px;' }, menuItems.map((item) => {
    return el('a', {
      class: 'item',
      href: item.href,
      style: 'padding: 18px 24px; cursor: pointer; text-decoration: none;',
      onClick: (e) => {
        if (item.id === 'terminal') {
          e.preventDefault();
        }
        item.action();
      },
    }, [
      el('div', { class: 'item-main' }, [
        el('div', { style: 'display: flex; align-items: center; gap: 12px;' }, [
          el('span', { class: 'item-title', style: 'font-size: var(--fs-4); font-weight: 600;' }, [item.title]),
        ]),
        el('span', { class: 'item-meta', style: 'margin-top: 6px; color: var(--muted); font-size: var(--fs-2);' }, [item.subtitle]),
      ]),
    ]);
  }));

  const page = el('div', { class: 'page' }, [
    el('div', { class: 'page-head' }, [
      el('div', { class: 'eyebrow' }, ['Overview']),
      el('h1', { class: 'page-title' }, ['TMSystem']),
      el('p', { class: 'page-desc' }, ['Server management console — select a tool below.']),
    ]),
    rows,
  ]);

  fill(view, page);
}

function setupNavEvents() {
  const tabFiles = document.getElementById('tab-files');
  const tabStartup = document.getElementById('tab-startup');
  const tabTerminal = document.getElementById('tab-terminal');

  if (tabFiles && !tabFiles._bound) {
    tabFiles._bound = true;
    tabFiles.addEventListener('click', () => {
      window.location.hash = '#files';
    });
  }
  if (tabStartup && !tabStartup._bound) {
    tabStartup._bound = true;
    tabStartup.addEventListener('click', () => {
      window.location.hash = '#startup';
    });
  }
  if (tabTerminal && !tabTerminal._bound) {
    tabTerminal._bound = true;
    tabTerminal.addEventListener('click', () => {
      openTerminalModal();
    });
  }
}

async function renderRoute() {
  const view = document.getElementById('view');
  if (!view) return;

  const hash = window.location.hash || '';
  const cleanHash = hash.replace(/^#/, '');
  const [baseRoute, ...rest] = cleanHash.split('/');
  const routeParam = rest.join('/');

  window.scrollTo(0, 0);
  view.focus();

  if (baseRoute === '' || baseRoute === 'home') {
    updateNav('');
    renderHomePage(view);
    return;
  }

  if (baseRoute === 'terminal') {
    openTerminalModal();
    window.location.hash = '#';
    return;
  }

  if (baseRoute === 'files') {
    updateNav('files');
    document.title = 'Files — TMSystem';

    try {
      const { renderFilesPage } = await import('./pages/files.js');
      renderFilesPage(view, routeParam);
    } catch {
      fill(view, el('div', {}, [
        el('div', { className: 'page-header' }, [
          el('div', { className: 'eyebrow' }, ['Files']),
          el('h1', { className: 'page-title' }, ['Files']),
          el('p', { className: 'page-desc' }, ['Browse, manage, and upload server files.']),
        ]),
        el('div', { className: 'output-box' }, [
          el('p', { style: 'color: var(--muted);' }, ['File manager will be loaded here.']),
        ]),
      ]));
    }
  } else if (baseRoute === 'startup') {
    updateNav('startup');
    document.title = 'Startup Commands — TMSystem';

    try {
      const { renderStartupPage } = await import('./pages/startup.js');
      renderStartupPage(view);
    } catch {
      fill(view, el('div', {}, [
        el('div', { className: 'page-header' }, [
          el('div', { className: 'eyebrow' }, ['Startup']),
          el('h1', { className: 'page-title' }, ['Startup Commands']),
          el('p', { className: 'page-desc' }, ['Commands run when the machine boots, each in its own terminal session.']),
        ]),
        el('div', { className: 'output-box' }, [
          el('p', { style: 'color: var(--muted);' }, ['Startup commands manager will be loaded here.']),
        ]),
      ]));
    }
  } else if (baseRoute === 'firewall') {
    updateNav('firewall');
    document.title = 'Firewall — TMSystem';
    const { renderFirewallPage } = await import('./pages/firewall.js');
    renderFirewallPage(view);
  } else if (baseRoute === 'disks') {
    updateNav('disks');
    document.title = 'Disks — TMSystem';
    const { renderDisksPage } = await import('./pages/disks.js');
    renderDisksPage(view);
  } else if (baseRoute === 'settings') {
    updateNav('settings');
    document.title = 'Settings — TMSystem';
    const { renderSettingsPage } = await import('./pages/settings.js');
    renderSettingsPage(view);
  } else {
    updateNav('');
    document.title = 'Not Found — TMSystem';
    fill(view, el('div', { className: 'output-box', style: 'text-align: center; padding: 48px 16px;' }, [
      el('h2', { style: 'margin-bottom: 8px;' }, ['404 — Page Not Found']),
      el('p', { style: 'color: var(--muted); margin-bottom: 16px;' }, ['The requested section does not exist.']),
      el('a', { href: '#', className: 'btn btn-primary' }, ['Go to Home']),
    ]));
  }
}

async function boot() {
  consumePrefillParams();
  setupNavEvents();

  const brandLink = document.querySelector('.brand');
  if (brandLink && !brandLink._bound) {
    brandLink._bound = true;
    brandLink.addEventListener('click', (e) => {
      e.preventDefault();
      window.location.hash = '';
      const view = document.getElementById('view');
      if (view) renderHomePage(view);
    });
  }

  const view = document.getElementById('view');

  try {
    appConfig = await api('GET', '/api/config');

    window.addEventListener('hashchange', renderRoute);
    await renderRoute();
  } catch (err) {
    if (view) {
      fill(view, errorState(`Failed to connect to TMSystem: ${err.message}`, boot));
    }
  }
}

// Start application
boot();
