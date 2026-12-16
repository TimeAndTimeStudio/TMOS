// Render app-owned dropdowns while retaining the native select as their value model.
let activeDropdown = null;
let documentHandlersInstalled = false;

function closeActive() {
  activeDropdown?.close();
  activeDropdown = null;
}

function installDocumentHandlers() {
  if (documentHandlersInstalled) return;
  documentHandlersInstalled = true;
  document.addEventListener('pointerdown', (event) => {
    if (activeDropdown && !activeDropdown.wrap.contains(event.target) && !activeDropdown.menu.contains(event.target)) closeActive();
  });
  window.addEventListener('resize', closeActive);
  document.addEventListener('scroll', closeActive, true);
}

export function enhanceSelect(select) {
  if (!(select instanceof HTMLSelectElement) || select.dataset.customDropdown === 'true') return;
  installDocumentHandlers();
  select.dataset.customDropdown = 'true';

  const wrap = document.createElement('div');
  wrap.className = 'custom-select';
  const trigger = document.createElement('button');
  trigger.type = 'button';
  trigger.className = 'custom-select-trigger';
  trigger.setAttribute('aria-haspopup', 'listbox');
  trigger.setAttribute('aria-expanded', 'false');
  const label = select.labels?.[0]?.textContent?.trim();
  trigger.setAttribute('aria-label', select.getAttribute('aria-label') || label || 'Choose option');
  const menu = document.createElement('div');
  menu.className = 'custom-select-menu';
  menu.id = (select.id || 'select') + '-options-' + Math.random().toString(36).slice(2);
  menu.setAttribute('role', 'listbox');
  menu.hidden = true;
  trigger.setAttribute('aria-controls', menu.id);

  select.before(wrap);
  wrap.append(select, trigger);
  document.body.append(menu);
  select.classList.add('custom-select-model');
  select.tabIndex = -1;
  select.setAttribute('aria-hidden', 'true');

  const nativeValue = Object.getOwnPropertyDescriptor(HTMLSelectElement.prototype, 'value');
  const sync = () => {
    trigger.textContent = select.selectedOptions[0]?.textContent || 'Choose option';
    trigger.disabled = select.disabled;
    if (activeDropdown?.select === select) renderOptions();
  };
  Object.defineProperty(select, 'value', {
    configurable: true,
    get() { return nativeValue.get.call(select); },
    set(value) { nativeValue.set.call(select, value); sync(); },
  });
  select.addEventListener('change', sync);
  select.refreshCustomDropdown = sync;

  function renderOptions() {
    menu.replaceChildren();
    [...select.options].forEach((option, index) => {
      const item = document.createElement('button');
      item.type = 'button';
      item.className = 'custom-select-option';
      item.setAttribute('role', 'option');
      item.setAttribute('aria-selected', String(option.selected));
      item.disabled = option.disabled;
      item.textContent = option.textContent;
      item.addEventListener('click', () => {
        const changed = select.value !== option.value;
        select.value = option.value;
        if (changed) select.dispatchEvent(new Event('change', { bubbles: true }));
        close();
        trigger.focus();
      });
      item.addEventListener('keydown', (event) => {
        const options = [...menu.querySelectorAll('.custom-select-option:not(:disabled)')];
        const current = options.indexOf(item);
        let next = null;
        if (event.key === 'ArrowDown') next = options[Math.min(options.length - 1, current + 1)];
        if (event.key === 'ArrowUp') next = options[Math.max(0, current - 1)];
        if (event.key === 'Home') next = options[0];
        if (event.key === 'End') next = options.at(-1);
        if (next) { event.preventDefault(); next.focus(); }
        if (event.key === 'Escape') { event.preventDefault(); close(); trigger.focus(); }
      });
      menu.append(item);
      if (index === select.selectedIndex) item.dataset.selected = 'true';
    });
  }

  function close() {
    menu.hidden = true;
    trigger.setAttribute('aria-expanded', 'false');
    if (activeDropdown?.select === select) activeDropdown = null;
  }
  select.destroyCustomDropdown = () => { close(); menu.remove(); };
  function open(focusOption = false) {
    if (select.disabled) return;
    closeActive();
    renderOptions();
    menu.hidden = false;
    trigger.setAttribute('aria-expanded', 'true');
    const rect = trigger.getBoundingClientRect();
    const width = Math.min(Math.max(rect.width, 180), innerWidth - 16);
    const left = Math.max(8, Math.min(rect.left, innerWidth - width - 8));
    menu.style.width = `${width}px`;
    menu.style.left = `${left}px`;
    const below = innerHeight - rect.bottom - 8;
    const above = rect.top - 8;
    const placeAbove = below < 180 && above > below;
    menu.style.maxHeight = `${Math.max(48, Math.min(280, placeAbove ? above : below))}px`;
    menu.style.top = placeAbove ? 'auto' : `${rect.bottom + 4}px`;
    menu.style.bottom = placeAbove ? `${innerHeight - rect.top + 4}px` : 'auto';
    activeDropdown = { select, wrap, menu, close };
    if (focusOption) (menu.querySelector('[aria-selected="true"]') || menu.querySelector('button:not(:disabled)'))?.focus();
  }
  trigger.addEventListener('click', () => menu.hidden ? open(false) : close());
  trigger.addEventListener('keydown', (event) => {
    if (['ArrowDown', 'ArrowUp', 'Enter', ' '].includes(event.key)) { event.preventDefault(); open(true); }
    if (event.key === 'Escape') close();
  });
  sync();
}
