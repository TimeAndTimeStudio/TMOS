const $ = (id) => document.getElementById(id);
let state = { items:[], displays:[], config:{assignments:[]}, applied:{revision:0,displays:[]}, gdm:{assignments:[]}, lock:{assignments:[]}, target:'desktop', selected:'' };
const api = async (url, options = {}) => {
  const response = await fetch(url, { ...options, headers:{ ...(options.body && typeof options.body === 'string' ? {'Content-Type':'application/json'} : {}), ...(options.headers || {}) } });
  const result = await response.json().catch(() => ({}));
  if (!response.ok) throw new Error(result.error || `Request failed (${response.status})`);
  return result;
};
const activeConfig = () => state.target === 'gdm' ? state.gdm : state.target === 'lock' ? state.lock : state.config;
let activeWallpaperDropdown = null;
let wallpaperDropdownHandlersInstalled = false;
function enhanceWallpaperSelect(select, label) {
  const wrap = document.createElement('div'); wrap.className = 'wallpaper-select';
  const trigger = document.createElement('button'); trigger.type = 'button'; trigger.className = 'wallpaper-select-trigger';
  trigger.setAttribute('role', 'combobox'); trigger.setAttribute('aria-haspopup', 'listbox'); trigger.setAttribute('aria-expanded', 'false');
  trigger.setAttribute('aria-label', label);
  const menu = document.createElement('div'); menu.className = 'wallpaper-select-menu'; menu.setAttribute('role', 'listbox'); menu.hidden = true;
  menu.id = 'wallpaper-select-' + Math.random().toString(36).slice(2); trigger.setAttribute('aria-controls', menu.id);
  select.before(wrap); wrap.append(select, trigger); document.body.append(menu);
  select.classList.add('wallpaper-select-model'); select.tabIndex = -1; select.setAttribute('aria-hidden', 'true');
  const nativeValue = Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, 'value');
  const sync = () => { trigger.textContent = select.selectedOptions[0]?.textContent || 'Choose option'; trigger.disabled = select.disabled; };
  Object.defineProperty(select, 'value', { configurable: true, get() { return nativeValue.get.call(select); }, set(value) { nativeValue.set.call(select, value); sync(); } });
  select.addEventListener('change', sync);
  const close = () => { menu.hidden = true; trigger.setAttribute('aria-expanded', 'false'); if (activeWallpaperDropdown?.select === select) activeWallpaperDropdown = null; };
  const open = (focusOption = false) => {
    if (select.disabled) return;
    activeWallpaperDropdown?.close();
    menu.replaceChildren(...[...select.options].map((option) => {
      const item = document.createElement('button'); item.type = 'button'; item.className = 'wallpaper-select-option'; item.setAttribute('role', 'option');
      item.setAttribute('aria-selected', String(option.selected)); item.disabled = option.disabled; item.textContent = option.textContent;
      item.addEventListener('click', () => { const changed = select.value !== option.value; select.value = option.value; if (changed) select.dispatchEvent(new Event('change', { bubbles: true })); close(); trigger.focus(); });
      item.addEventListener('keydown', (event) => {
        const options = [...menu.querySelectorAll('.wallpaper-select-option:not(:disabled)')];
        const index = options.indexOf(item);
        let next = null;
        if (event.key === 'ArrowDown') next = options[Math.min(options.length - 1, index + 1)];
        if (event.key === 'ArrowUp') next = options[Math.max(0, index - 1)];
        if (event.key === 'Home') next = options[0];
        if (event.key === 'End') next = options.at(-1);
        if (next) { event.preventDefault(); next.focus(); }
        if (event.key === 'Escape') { event.preventDefault(); close(); trigger.focus(); }
      });
      return item;
    }));
    menu.hidden = false; trigger.setAttribute('aria-expanded', 'true');
    const rect = trigger.getBoundingClientRect(), width = Math.min(Math.max(rect.width, 180), innerWidth - 16);
    menu.style.width = width + 'px'; menu.style.left = Math.max(8, Math.min(rect.left, innerWidth - width - 8)) + 'px';
    const below = innerHeight - rect.bottom - 8, above = rect.top - 8, upward = below < 180 && above > below;
    menu.style.maxHeight = Math.max(48, Math.min(280, upward ? above : below)) + 'px';
    menu.style.top = upward ? 'auto' : (rect.bottom + 4) + 'px'; menu.style.bottom = upward ? (innerHeight - rect.top + 4) + 'px' : 'auto';
    activeWallpaperDropdown = { select, wrap, menu, close };
    if (focusOption) (menu.querySelector('[aria-selected="true"]') || menu.querySelector('button:not(:disabled)'))?.focus();
  };
  trigger.addEventListener('click', () => menu.hidden ? open(false) : close());
  trigger.addEventListener('focus', () => { state.focusedDisplay = select.dataset.displayId; });
  trigger.addEventListener('keydown', (event) => {
    if (['ArrowDown', 'ArrowUp', 'Enter', ' '].includes(event.key)) { event.preventDefault(); open(true); }
    if (event.key === 'Escape') close();
  });
  if (!wallpaperDropdownHandlersInstalled) {
    wallpaperDropdownHandlersInstalled = true;
    document.addEventListener('pointerdown', (event) => { const active = activeWallpaperDropdown; if (active && !active.wrap.contains(event.target) && !active.menu.contains(event.target)) active.close(); });
    window.addEventListener('resize', () => activeWallpaperDropdown?.close());
    document.addEventListener('scroll', () => activeWallpaperDropdown?.close(), true);
  }
  sync();
  return wrap;
}
function showStatus(message, bad = false) { $('status').textContent = message; $('status').style.color = bad ? '#ff8b8b' : '#aaa'; }
function render() {
  activeWallpaperDropdown?.close();
  document.querySelectorAll('.wallpaper-select-menu').forEach((menu) => menu.remove());
  const config = activeConfig();
  const assignmentByDisplay = new Map(config.assignments.map((item) => [item.displayId,item]));
  $('target-description').textContent = state.target === 'desktop'
    ? 'Desktop wallpaper. Each monitor can use a different image.'
    : state.target === 'lock'
        ? 'Lock screen (Super+L). With no selection here it uses the GDM wallpaper; changes apply at the next lock.'
        : 'GDM uses its own wallpapers, separately from Desktop and Lock Screen. Changes take effect at the next GDM start.';
  $('apply').textContent = state.target === 'gdm' ? 'Apply to GDM' : state.target === 'lock' ? 'Apply to Lock Screen' : 'Apply to Desktop';
  const displays = state.displays;
  if (!displays.length) {
    const empty = document.createElement('p'); empty.className = 'wallpaper-empty';
    empty.textContent = state.displayError || 'GNOME has not reported an active display yet.';
    $('display-list').replaceChildren(empty);
    $('library-count').textContent = `${state.items.length} items`;
    $('apply').disabled = state.target === 'desktop' || state.target === 'lock';
    renderGrid();
    return;
  }
  $('apply').disabled = false;
  $('display-list').replaceChildren(...displays.map((display) => {
    const card = document.createElement('article'); card.className = 'display-card';
    const label = document.createElement('div'); label.className = 'display-name'; label.textContent = display.name || 'Display';
    const geometry = document.createElement('span'); geometry.className = 'display-geometry'; geometry.textContent = `${display.width || 0} × ${display.height || 0}`; label.append(geometry);
    const asset = document.createElement('select'); asset.className = 'asset-select'; asset.dataset.displayId = display.id;
    const defaultOption = new Option('Use system wallpaper', ''); asset.add(defaultOption);
    for (const item of state.items) asset.add(new Option(item.name, item.id));
    const current = assignmentByDisplay.get(display.id); asset.value = current?.id || '';
    asset.addEventListener('focus', () => { state.focusedDisplay = display.id; });
    asset.addEventListener('change', () => { state.focusedDisplay = display.id; state.selected = asset.value; renderGrid(); });
    const assetDropdown = enhanceWallpaperSelect(asset, (display.name || 'Display') + ' wallpaper');
    const fit = document.createElement('select'); fit.className = 'fit-select'; fit.dataset.displayId = display.id;
    for (const [value,labelText] of [['cover','Fill screen'],['contain','Fit entire image'],['stretch','Stretch']]) fit.add(new Option(labelText,value));
    fit.value = current?.fit || 'cover';
    const fitDropdown = enhanceWallpaperSelect(fit, (display.name || 'Display') + ' scaling');
    card.append(label,assetDropdown,fitDropdown); return card;
  }));
  $('library-count').textContent = `${state.items.length} items`;
  renderGrid();
}
function renderGrid() {
  const grid = $('wallpaper-grid');
  if (!state.items.length) { const empty = document.createElement('div'); empty.className = 'wallpaper-empty'; empty.textContent = 'No local wallpapers found.'; grid.replaceChildren(empty); return; }
  grid.replaceChildren(...state.items.map((item) => {
    const card = document.createElement('button'); card.type='button'; card.className='wallpaper-card';
    if (state.selected === item.id) card.classList.add('selected');
    const src = `/api/wallpapers/file/${item.id}`;
    const preview = document.createElement(item.kind === 'video' || item.kind === 'animated' ? 'video' : 'img');
    preview.src=src;
    if (preview.tagName === 'VIDEO') { preview.muted=true; preview.loop=true; preview.autoplay=true; preview.playsInline=true; }
    else preview.alt='';
    const name = document.createElement('strong'); name.textContent=item.name;
    const detail = document.createElement('small'); detail.textContent=item.kind === 'video' ? 'Video · muted · loops' : item.kind === 'animated' ? 'Animated GIF · muted · loops' : 'Image';
    card.append(preview,name,detail);
    card.addEventListener('click', () => {
      state.selected = item.id;
      const displayId = state.focusedDisplay || state.displays[0]?.id;
      const select = [...document.querySelectorAll('.asset-select')].find((entry) => entry.dataset.displayId === displayId);
      if (select) select.value = item.id;
      renderGrid();
    });
    return card;
  }));
}
function selectedAssignments() {
  const assignments=[];
  for (const select of document.querySelectorAll('.asset-select')) {
    if (!select.value) continue;
    const fit = document.querySelector(`.fit-select[data-display-id="${CSS.escape(select.dataset.displayId)}"]`);
    assignments.push({displayId:select.dataset.displayId,id:select.value,fit:fit?.value || 'cover'});
  }
  return {version:1,assignments};
}
async function reload() {
  try { state={...state,...await api('/api/wallpapers')}; render(); }
  catch (error) { showStatus(error.message,true); }
}
async function waitForWallpaperApply(revision) {
  const deadline = Date.now() + 10_000;
  let latest = null;
  while (Date.now() < deadline) {
    latest = await api('/api/wallpapers');
    state = { ...state, ...latest };
    if (Number(latest.applied?.revision || 0) === revision) {
      const displays = latest.applied?.displays || [];
      const failed = displays.find((display) => display.error);
      if (failed) throw new Error(`${failed.id}: ${failed.error}`);
      if (displays.length && displays.every((display) => display.applied === true)) return latest.applied;
      if (latest.applied?.error && !String(latest.applied.error).startsWith('Waiting for'))
        throw new Error(latest.applied.error);
    }
    await new Promise((resolve) => setTimeout(resolve, 200));
  }
  throw new Error(latest?.applied?.error || 'GNOME did not confirm the wallpaper within 10 seconds.');
}
document.querySelectorAll('.wallpaper-tabs button').forEach((button) => button.addEventListener('click', () => {
  state.target=button.dataset.target;
  document.querySelectorAll('.wallpaper-tabs button').forEach((item) => item.classList.toggle('selected',item===button));
  state.selected=''; render(); showStatus('');
}));
$('import-button').addEventListener('click', () => $('file-input').click());
$('file-input').addEventListener('change', async (event) => {
  const files=[...event.target.files];
  for (const file of files) {
    showStatus(`Importing ${file.name}…`);
    try { await api(`/api/wallpapers/import?name=${encodeURIComponent(file.name)}`,{method:'POST',body:file,headers:{'Content-Type':'application/octet-stream'}}); }
    catch (error) { showStatus(error.message,true); return; }
  }
  event.target.value=''; await reload(); showStatus('Wallpaper added to the local library.');
});
$('apply').addEventListener('click', async () => {
  const data=selectedAssignments();
  if ((state.target === 'desktop' || state.target === 'lock') && !state.displays.length) {
    showStatus(state.displayError || 'No active GNOME display is available.',true);
    return;
  }
  showStatus('Saving wallpaper selection…');
  try {
    if (state.target==='gdm') {
      await api('/api/wallpapers/gdm',{method:'POST',body:JSON.stringify(data)});
      await reload(); showStatus('Saved for GDM. It will take effect at the next GDM start.');
    } else if (state.target==='lock') {
      await api('/api/wallpapers/lock',{method:'POST',body:JSON.stringify(data)});
      await reload(); showStatus('Saved for the lock screen. It will take effect at the next lock.');
    } else {
      const saved = await api('/api/wallpapers/desktop',{method:'POST',body:JSON.stringify(data)});
      await waitForWallpaperApply(saved.config.revision);
      await reload(); showStatus('Applied to the desktop.');
    }
  } catch (error) { showStatus(error.message,true); }
});
reload();
