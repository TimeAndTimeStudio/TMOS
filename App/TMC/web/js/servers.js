const list = document.querySelector('#services');
const statusLine = document.querySelector('#status');
let refreshInFlight = null;
const cards = new Map();

function element(tag, className, text) {
  const node = document.createElement(tag);
  if (className) node.className = className;
  if (text !== undefined) node.textContent = text;
  return node;
}

function createCard(id) {
  const card = element('article', 'service-card');
  const name = element('strong', 'service-name'); card.append(name);
  const statusElements = {};
  for (const [key, label] of [['server','Server'],['ui','App window']]) {
    const block = element('div', 'service-status');
    block.append(element('span', 'service-label', label));
    const state = element('span', 'service-state');
    state.append(element('i', 'service-dot'), document.createTextNode(''));
    const pid = element('small', 'service-pid');
    block.append(state,pid); card.append(block);
    statusElements[key] = { block, state, pid };
  }
  const error = element('small', 'service-error'); card.append(error);
  const stop = element('button', 'server-button', 'Kill');
  stop.type = 'button'; stop.setAttribute('aria-label', `Kill ${id} server and app window`);
  stop.addEventListener('click', async () => {
    const service = card.service;
    if (!service || !service.available) return;
    stop.disabled = true;
    statusLine.classList.remove('error'); statusLine.textContent = `Stopping ${service.name} server and window…`;
    try {
      const response = await fetch('/api/services/stop', { method:'POST', headers:{'Content-Type':'application/json'}, body:JSON.stringify({appId:service.id}) });
      const data = await response.json();
      if (!response.ok) throw new Error(data.error || 'Stop request failed');
      statusLine.textContent = `Stop requested for ${data.targets} process(es) in ${service.name}.`;
      setTimeout(refresh, 500);
    } catch (cause) {
      statusLine.classList.add('error'); statusLine.textContent = cause.message; stop.disabled = false;
    }
  });
  card.append(stop);
  const record = { card, name, statusElements, error, stop };
  cards.set(id, record);
  return record;
}

function setState(node, value, running) {
  node.classList.toggle('running', running);
  node.classList.toggle('unavailable', value === 'Unavailable');
  node.lastChild.textContent = value;
}

function render(services) {
  const wanted = new Set();
  services.forEach((service, index) => {
    wanted.add(service.id);
    const record = cards.get(service.id) || createCard(service.id);
    const { card, name, statusElements, error, stop } = record;
    card.service = service; name.textContent = service.name;
    const available = service.available !== false;
    for (const [key, runningKey, pidsKey, label] of [
      ['server','serverRunning','serverPids','Running'], ['ui','uiRunning','uiPids','Running'],
    ]) {
      const item = statusElements[key];
      setState(item.state, available ? (service[runningKey] ? label : key === 'ui' ? 'Closed' : 'Stopped') : 'Unavailable', available && service[runningKey]);
      const pids = available && Array.isArray(service[pidsKey]) ? service[pidsKey] : [];
      item.pid.textContent = pids.length ? `PID ${pids.join(', ')}` : '';
      item.pid.hidden = !pids.length;
    }
    error.textContent = available ? '' : (service.error || 'Process status could not be checked.');
    error.hidden = available;
    stop.disabled = !available || (!service.serverRunning && !service.uiRunning);
    if (list.children[index] !== card) list.insertBefore(card, list.children[index] || null);
  });
  for (const [id, record] of cards) {
    if (!wanted.has(id)) { record.card.remove(); cards.delete(id); }
  }
}

async function refresh() {
  if (refreshInFlight) return refreshInFlight;
  refreshInFlight = (async () => {
    try {
      const response = await fetch('/api/services', { cache: 'no-store' });
      const data = await response.json();
      if (!response.ok) throw new Error(data.error || 'Could not read app status');
      render(data.apps);
      const unavailable = (data.apps || []).filter((app) => app.available === false);
      statusLine.classList.toggle('error', unavailable.length > 0);
      statusLine.textContent = unavailable.length ? `Status unavailable for ${unavailable.map((app) => app.name).join(', ')}.` : '';
    } catch (error) {
      statusLine.classList.add('error');
      statusLine.textContent = `Status unavailable: ${error.message}`;
    }
  })().finally(() => { refreshInFlight = null; });
  return refreshInFlight;
}

document.querySelector('#refresh').addEventListener('click', refresh);
document.addEventListener('visibilitychange', () => { if (!document.hidden) refresh(); });
refresh();
setInterval(() => { if (!document.hidden) refresh(); }, 2000);
