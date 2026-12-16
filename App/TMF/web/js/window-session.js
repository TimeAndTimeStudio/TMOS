export const sessionId = globalThis.crypto?.randomUUID?.()
  ?? `${Date.now()}-${Math.random().toString(36).slice(2)}`;
const role = location.pathname === '/' || location.pathname === '/index.html' ? 'main' : 'auxiliary';
const ownerId = role === 'auxiliary'
  ? new URLSearchParams(location.search).get('owner')
  : null;
const ownsParentedViewer = location.pathname === '/viewer.html' && Boolean(ownerId);
const ownerWindow = ownsParentedViewer ? window.opener : null;
let closed = false;
let ownerCheck = 0;

async function pingWindow() {
  if (closed) return;
  try {
    const response = await fetch('/api/window/ping', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ id: sessionId, role, ownerId }),
      keepalive: true,
    });
    if (ownsParentedViewer && response.ok) {
      const result = await response.json();
      if (result.parentAlive === false) window.close();
    }
  } catch {
    // A temporary API restart must not close an otherwise-live viewer.
  }
}

function checkOwnerWindow() {
  if (!ownsParentedViewer || closed) return;
  try {
    if (!ownerWindow || ownerWindow.closed) window.close();
  } catch {
    window.close();
  }
}

function closeWindow() {
  if (closed) return;
  closed = true;
  clearInterval(heartbeat);
  if (ownerCheck) clearInterval(ownerCheck);
  const body = new Blob([JSON.stringify({ id: sessionId, role })], { type: 'application/json' });
  if (!navigator.sendBeacon?.('/api/window/close', body)) {
    fetch('/api/window/close', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ id: sessionId, role }),
      keepalive: true,
    }).catch(() => {});
  }
}

pingWindow();
const heartbeat = setInterval(pingWindow, 2000);
if (ownsParentedViewer) ownerCheck = setInterval(checkOwnerWindow, 500);
window.addEventListener('pagehide', closeWindow, { once: true });
