// Keep select elements as the settings model; render every menu in TMS style.
export function initDropdowns(root = document) {
  let closeCurrent = () => {};
  for (const select of root.querySelectorAll('select')) {
    const wrap = document.createElement('div'); wrap.className = 'custom-select';
    const trigger = document.createElement('button'); trigger.type = 'button'; trigger.className = 'dropdown-trigger';
    trigger.setAttribute('aria-haspopup', 'listbox'); trigger.setAttribute('aria-expanded', 'false');
    const label = root.querySelector(`label[for="${select.id}"]`);
    trigger.setAttribute('aria-label', label?.textContent.trim() || (select.id === 'androidDevice' ? 'Android device' : 'Choose option'));
    const menu = document.createElement('div'); menu.className = 'dropdown-menu'; menu.role = 'listbox'; menu.id = `${select.id}-menu`; menu.hidden = true;
    trigger.setAttribute('aria-controls', menu.id);
    select.before(wrap); wrap.append(select, trigger); document.body.append(menu); select.classList.add('native-select-model'); select.tabIndex = -1; select.setAttribute('aria-hidden', 'true');
    let open = false, rendered = null;
    const close = () => { open = false; menu.hidden = true; trigger.setAttribute('aria-expanded', 'false'); };
    const sync = () => {
      trigger.textContent = select.selectedOptions[0]?.textContent || 'Choose option'; trigger.disabled = select.disabled;
      if (select.disabled) close();
      if (!open) return;
      const signature = JSON.stringify([...select.options].map(o => [o.value, o.textContent, o.disabled, o.selected]));
      if (signature === rendered) return;
      rendered = signature;
      menu.replaceChildren();
      for (const option of select.options) {
        const item = document.createElement('button'); item.type = 'button'; item.role = 'option'; item.textContent = option.textContent; item.disabled = option.disabled;
        item.setAttribute('aria-selected', String(option.selected));
        item.onclick = () => { select.value = option.value; select.dispatchEvent(new Event('change', { bubbles: true })); close(); sync(); trigger.focus(); };
        menu.append(item);
      }
    };
    const show = (focusOption = false) => {
      if (select.disabled) return; closeCurrent(); closeCurrent = close; open = true; menu.hidden = false; trigger.setAttribute('aria-expanded', 'true'); sync();
      const r = trigger.getBoundingClientRect(); menu.style.width = `${Math.min(r.width, innerWidth - 16)}px`; menu.style.left = `${Math.max(8, Math.min(r.left, innerWidth - r.width - 8))}px`;
      const below = innerHeight - r.bottom - 8, above = r.top - 8, upward = below < 160 && above > below;
      menu.style.maxHeight = `${Math.max(40, Math.min(280, upward ? above : below))}px`;
      menu.style.top = upward ? 'auto' : `${r.bottom + 4}px`; menu.style.bottom = upward ? `${innerHeight - r.top + 4}px` : 'auto';
      if (focusOption) (menu.querySelector('[aria-selected="true"]') || menu.querySelector('button:not(:disabled)'))?.focus();
    };
    trigger.onclick = () => open ? close() : show(false);
    trigger.onkeydown = event => { if (['ArrowDown', 'ArrowUp', 'Enter', ' '].includes(event.key)) { event.preventDefault(); show(true); } };
    menu.onkeydown = event => {
      if (event.key === 'Escape') { event.preventDefault(); close(); trigger.focus(); }
      const items = [...menu.querySelectorAll('button:not(:disabled)')], index = items.indexOf(document.activeElement);
      if (['ArrowDown','ArrowUp','Home','End'].includes(event.key)) {
        event.preventDefault(); const next = event.key === 'Home' ? 0 : event.key === 'End' ? items.length - 1 : (index + (event.key === 'ArrowDown' ? 1 : -1) + items.length) % items.length; items[next]?.focus();
      }
    };
    document.addEventListener('pointerdown', event => { if (!wrap.contains(event.target) && !menu.contains(event.target)) close(); });
    document.addEventListener('focusin', event => { if (!wrap.contains(event.target) && !menu.contains(event.target)) close(); });
    window.addEventListener('resize', close); document.addEventListener('scroll', event => { if (!menu.contains(event.target)) close(); }, true);
    label?.addEventListener('click', event => { event.preventDefault(); trigger.focus(); });
    select.addEventListener('change', sync); new MutationObserver(sync).observe(select, { subtree: true, childList: true, attributes: true, characterData: true }); sync();
  }
}
