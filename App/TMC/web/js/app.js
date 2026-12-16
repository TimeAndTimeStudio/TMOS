const $ = (id) => document.getElementById(id);
let apps = [];
const managedIds = new Set(['tmc', 'tmg', 'tml', 'tms', 'tmv']);
const services = new Map();
const pending = new Map();
let serviceCheckError = '';
let servicesRequest = null;
async function api(url, options = {}) {
  const response = await fetch(url, { ...options, headers: { ...(options.body ? { 'Content-Type':'application/json' } : {}), ...(options.headers || {}) } });
  const body = await response.json().catch(() => ({}));
  if (!response.ok) throw new Error(body.error || `Request failed (${response.status})`);
  return body;
}

function setupScrollbar() {
  const scroller = $('app-list');
  const rail = $('scrollbar');
  const thumb = $('scrollbar-thumb');
  let dragging = false;
  let pointerStart = 0;
  let scrollStart = 0;
  let thumbHeight = 0;
  const update = () => {
    const viewport = scroller.clientHeight;
    const content = scroller.scrollHeight;
    const maxScroll = Math.max(0, content - viewport);
    rail.hidden = maxScroll <= 1;
    if (rail.hidden) return;
    thumbHeight = Math.max(24, viewport * viewport / content);
    const travel = Math.max(0, rail.clientHeight - thumbHeight);
    const top = maxScroll ? scroller.scrollTop / maxScroll * travel : 0;
    thumb.style.height = `${thumbHeight}px`;
    thumb.style.transform = `translateY(${top}px)`;
    rail.setAttribute('aria-valuemax', String(Math.round(maxScroll)));
    rail.setAttribute('aria-valuenow', String(Math.round(scroller.scrollTop)));
  };
  scroller.addEventListener('scroll', update, { passive:true });
  window.addEventListener('resize', update);
  new MutationObserver(update).observe(scroller, { childList:true, subtree:true });
  rail.addEventListener('pointerdown', (event) => {
    if (rail.hidden) return;
    const bounds = rail.getBoundingClientRect();
    const maxScroll = Math.max(0, scroller.scrollHeight - scroller.clientHeight);
    if (event.target === thumb) {
      dragging = true;
      pointerStart = event.clientY;
      scrollStart = scroller.scrollTop;
    } else {
      const travel = Math.max(1, bounds.height - thumbHeight);
      scroller.scrollTop = Math.max(0, Math.min(maxScroll, (event.clientY - bounds.top - thumbHeight / 2) / travel * maxScroll));
      update();
    }
    rail.setPointerCapture(event.pointerId);
    event.preventDefault();
  });
  rail.addEventListener('pointermove', (event) => {
    if (!dragging) return;
    const travel = Math.max(1, rail.clientHeight - thumbHeight);
    const maxScroll = Math.max(0, scroller.scrollHeight - scroller.clientHeight);
    scroller.scrollTop = scrollStart + (event.clientY - pointerStart) / travel * maxScroll;
  });
  const stopDragging = () => { dragging = false; };
  rail.addEventListener('pointerup', stopDragging);
  rail.addEventListener('pointercancel', stopDragging);
  rail.addEventListener('keydown', (event) => {
    const page = scroller.clientHeight;
    const actions = { ArrowUp: -40, ArrowDown: 40, PageUp: -page, PageDown: page, Home: -Infinity, End: Infinity };
    if (!(event.key in actions)) return;
    event.preventDefault();
    scroller.scrollTop = actions[event.key] === -Infinity ? 0 : actions[event.key] === Infinity ? scroller.scrollHeight : scroller.scrollTop + actions[event.key];
  });
  update();
}

function stripEmoji(value) {
  return String(value || '').replace(/[\p{Extended_Pictographic}\p{Emoji_Modifier}\u{1F1E6}-\u{1F1FF}\uFE0E\uFE0F\u200D]/gu, '').replace(/\s{2,}/g, ' ').trim();
}

function initials(name) { return name.trim().split(/\s+/).slice(0,2).map((part) => part[0] || '').join('').toUpperCase(); }
function render() {
  const query = $('search').value.trim().toLocaleLowerCase();
  const visible = apps.filter((app) => `${app.name} ${app.comment} ${app.categories.join(' ')}`.toLocaleLowerCase().includes(query));
  $('grid').replaceChildren(...visible.map((app) => {
    const card = document.createElement('article'); card.className = 'app-card';
    const managedAppId = managedIds.has(app.managedAppId) && app.singleInstance ? app.managedAppId : '';
    if (managedAppId) card.dataset.managedId = managedAppId;
    const icon = document.createElement('span'); icon.className = 'app-icon'; icon.setAttribute('aria-hidden','true');
    if (app.iconUrl) {
      icon.classList.add('has-image');
      const image = document.createElement('img'); image.src = app.iconUrl; image.alt = '';
      image.addEventListener('error', () => { image.remove(); icon.classList.remove('has-image'); icon.textContent = initials(app.name); }, { once:true });
      icon.append(image);
    } else icon.textContent = initials(app.name);
    const title = document.createElement('span'); title.className = 'app-title'; title.textContent = app.name;
    const heading = document.createElement('span'); heading.className = 'launch'; heading.append(icon, title);
    const desc = document.createElement('p'); desc.className = 'app-desc'; desc.textContent = app.comment || app.categories.join(' · ') || 'Installed application';
    const category = document.createElement('div'); category.className = 'app-category'; category.textContent = app.categories[0] || 'Application';
    const open = document.createElement('button'); open.type = 'button'; open.className = 'app-open';
    open.setAttribute('aria-label', `Open ${app.name}`); open.append(heading, desc, category);
    open.addEventListener('click', () => openApp(app, managedAppId));
    card.append(open);
    if (managedAppId) {
      const footer = document.createElement('div'); footer.className = 'app-actions';
      const status = document.createElement('span'); status.className = 'app-status'; status.dataset.status = managedAppId;
      status.setAttribute('aria-live', 'polite');
      const serviceError = document.createElement('small'); serviceError.className = 'app-status-error'; serviceError.dataset.statusError = managedAppId; serviceError.hidden = true;
      const retry = document.createElement('button'); retry.type = 'button'; retry.className = 'app-status-retry'; retry.textContent = 'Retry status';
      retry.addEventListener('click', () => { retry.disabled = true; void refreshServices().finally(() => { retry.disabled = false; }); });
      const close = document.createElement('button'); close.type = 'button'; close.className = 'app-close'; close.dataset.close = managedAppId;
      close.textContent = 'Close'; close.setAttribute('aria-label', `Close ${app.name}`);
      close.addEventListener('click', () => closeApp(app, managedAppId));
      footer.append(status, close); card.append(footer, serviceError, retry);
    }
    return card;
  }));
  $('empty').hidden = visible.length > 0;
  updateManagedCards();
}
function currentState(id) {
  const action = pending.get(id);
  const service = services.get(id);
  if (action && action.until > Date.now()) {
    if (action.state === 'starting' && (service?.uiRunning || service?.launcherRunning)) pending.delete(id);
    else if (action.state === 'stopping' && service && !service.uiRunning && !service.launcherRunning) pending.delete(id);
    else return action.state;
  } else if (action) pending.delete(id);
  if (serviceCheckError) return 'unavailable';
  if (!service) return 'checking';
  if (service.available === false) return 'unavailable';
  if (service.uiRunning || service.launcherRunning) return 'running';
  if (service.serverRunning || service.lockRunning) return 'server';
  return 'stopped';
}
function updateManagedCards() {
  for (const card of $('grid').querySelectorAll('[data-managed-id]')) {
    const id = card.dataset.managedId;
    const state = currentState(id);
    const label = ({ checking:'Checking…', unavailable:'Status unavailable', starting:'Starting', running:'Running', server:'Server ready', stopping:'Stopping', stopped:'Stopped' })[state] || state;
    const status = card.querySelector(`[data-status="${id}"]`);
    const open = card.querySelector('.app-open');
    const close = card.querySelector(`[data-close="${id}"]`);
    const reason = card.querySelector(`[data-status-error="${id}"]`);
    const retry = card.querySelector('.app-status-retry');
    const service = services.get(id);
    if (status) status.textContent = label;
    if (reason) {
      reason.hidden = state !== 'unavailable';
      reason.textContent = state === 'unavailable' ? (serviceCheckError || service?.error || 'The app status could not be checked.') : '';
    }
    if (retry) retry.hidden = state !== 'unavailable';
    if (open) open.disabled = !['stopped', 'server'].includes(state);
    if (close) {
      close.hidden = !(service?.uiRunning || service?.launcherRunning);
      close.disabled = state === 'stopping' || state === 'unavailable';
    }
    card.dataset.state = state;
    card.setAttribute('aria-busy', String(state === 'starting' || state === 'stopping' || state === 'checking'));
  }
}
async function refreshServices() {
  if (servicesRequest) return servicesRequest;
  servicesRequest = (async () => {
    try {
      const result = await api('/api/services');
      services.clear();
      for (const item of result.apps || []) services.set(item.id, item);
      serviceCheckError = '';
      for (const [id, action] of pending) {
        const service = services.get(id);
        if ((action.state === 'starting' && (service?.uiRunning || service?.launcherRunning)) ||
            (action.state === 'stopping' && service && !service.uiRunning && !service.launcherRunning) ||
            action.until <= Date.now()) pending.delete(id);
      }
    } catch (error) {
      serviceCheckError = error.message || 'Could not read app status';
      console.error('Could not check managed application status:', error);
    }
    updateManagedCards();
  })().finally(() => { servicesRequest = null; });
  return servicesRequest;
}
function beginAction(id, state) {
  pending.set(id, { state, until: Date.now() + 20000 });
  updateManagedCards();
}
async function openApp(app, managedAppId = '') {
  if (managedAppId && (serviceCheckError || !['stopped', 'server'].includes(currentState(managedAppId)))) return;
  $('launch-error').hidden = true;
  $('launch-error').textContent = '';
  if (managedAppId) beginAction(managedAppId, 'starting');
  try {
    const result = await api('/api/launch', { method:'POST', body:JSON.stringify({ id:app.id }) });
    if (managedAppId && result.alreadyRunning) pending.delete(managedAppId);
  } catch (error) {
    if (managedAppId) pending.delete(managedAppId);
    $('launch-error').textContent = `Could not open ${app.name}: ${error.message || String(error)}`;
    $('launch-error').hidden = false;
    console.error(`Could not open ${app.name}:`, error);
  }
  await refreshServices();
  updateManagedCards();
}
async function closeApp(app, managedAppId) {
  const state = currentState(managedAppId);
  if (state !== 'running' || serviceCheckError) return;
  beginAction(managedAppId, 'stopping');
  try {
    await api('/api/services/close', { method:'POST', body:JSON.stringify({ appId:managedAppId }) });
  } catch (error) {
    pending.delete(managedAppId);
    console.error(`Could not close ${app.name}:`, error);
  }
  await refreshServices();
  updateManagedCards();
}
async function load() {
  try { const result = await api('/api/apps'); apps = result.apps.map((app) => ({ ...app, name: stripEmoji(app.name), comment: stripEmoji(app.comment), categories: app.categories.map(stripEmoji) })).filter((app) => app.name).sort((a, b) => a.name.localeCompare(b.name, undefined, { sensitivity:'base' })); render(); await refreshServices(); }
  catch (error) { console.error('Could not load installed applications:', error); }
}
$('search').addEventListener('input', () => { render(); $('app-list').scrollTop = 0; });
setupScrollbar();
load();
window.addEventListener('focus', () => { void refreshServices(); });
document.addEventListener('visibilitychange', () => { if (!document.hidden) void refreshServices(); });
setInterval(() => { if (!document.hidden) void refreshServices(); }, 1000);

// TMC is a focused app launcher; do not expose Chromium's page inspection menu.
document.addEventListener('contextmenu', (event) => event.preventDefault());

// System pages open in singleton windows (named window.open reuses an open
// window instead of stacking duplicates — same pattern as tmf-disk-manager).
const subPages = [
  ['btn-wallpapers', '/wallpaper.html', 'tmc-wallpapers'],
  ['btn-servers', '/servers.html', 'tmc-servers'],
  ['btn-dnf', '/dnf.html', 'tmc-dnf'],
];
for (const [buttonId, url, name] of subPages) {
  document.getElementById(buttonId)?.addEventListener('click', () => {
    const win = window.open(url, name);
    if (win) win.focus();
  });
}
