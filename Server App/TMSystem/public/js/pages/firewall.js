// TMSystem — Firewall Page (manage firewalld allowed ports & services)
import { api } from '../api.js';
import { el, fill, toast, errorState } from '../ui.js';

function createCustomSelect(options, initialValue) {
  let value = initialValue;
  let open = false;

  const labelEl = el('span', { class: 'mono' }, [
    (options.find((o) => o.value === value) || options[0]).label,
  ]);
  const arrowEl = el('span', { style: 'display: inline-flex; align-items: center; opacity: 0.7; transition: transform 120ms ease;' });
  arrowEl.innerHTML = '<svg width="12" height="12" viewBox="0 0 12 12" fill="none" stroke="currentColor" stroke-width="1.75" stroke-linecap="square" aria-hidden="true"><polyline points="2,4 6,8 10,4"/></svg>';

  const trigger = el('button', {
    type: 'button',
    class: 'input form-control-mono',
    style: 'width: 100%; display: flex; align-items: center; justify-content: space-between; cursor: pointer; text-align: left;',
    'aria-haspopup': 'listbox',
    'aria-expanded': 'false',
  }, [labelEl, arrowEl]);

  const menu = el('div', {
    role: 'listbox',
    style: 'display: none; position: absolute; top: calc(100% + 4px); left: 0; right: 0; z-index: 40; background: #141416; border: 1px solid #303030; box-shadow: 0 8px 24px rgba(0,0,0,0.55);',
  });

  const renderOptions = () => {
    fill(menu, ...options.map((opt) => {
      const selected = opt.value === value;
      return el('button', {
        type: 'button',
        role: 'option',
        'aria-selected': String(selected),
        class: 'mono',
        style: `width: 100%; display: block; text-align: left; padding: 10px 12px; border: none; cursor: pointer; font-size: 13px; background: ${selected ? '#26262c' : 'transparent'}; color: ${selected ? '#ff8a1e' : '#eee'};`,
        onMouseEnter: (e) => { if (opt.value !== value) e.currentTarget.style.background = '#1e1e22'; },
        onMouseLeave: (e) => { if (opt.value !== value) e.currentTarget.style.background = 'transparent'; },
        onClick: () => {
          value = opt.value;
          labelEl.textContent = opt.label;
          close();
          renderOptions();
        },
      }, [opt.label]);
    }));
  };

  const close = () => {
    open = false;
    menu.style.display = 'none';
    trigger.setAttribute('aria-expanded', 'false');
    arrowEl.style.transform = 'rotate(0deg)';
  };

  trigger.addEventListener('click', (e) => {
    e.stopPropagation();
    open = !open;
    menu.style.display = open ? 'block' : 'none';
    trigger.setAttribute('aria-expanded', String(open));
    arrowEl.style.transform = open ? 'rotate(180deg)' : 'rotate(0deg)';
  });

  document.addEventListener('click', (e) => {
    if (open && !wrap.contains(e.target)) close();
  });

  renderOptions();
  const wrap = el('div', { style: 'position: relative; width: 130px;' }, [trigger, menu]);
  return { element: wrap, getValue: () => value };
}

export async function renderFirewallPage(container) {
  const portInput = el('input', {
    type: 'text',
    class: 'input form-control-mono',
    placeholder: 'e.g. 8080 or 3000-3010',
  });
  const protoDropdown = createCustomSelect([
    { value: 'tcp', label: 'TCP' },
    { value: 'udp', label: 'UDP' },
  ], 'tcp');
  const formErr = el('div', { class: 'form-err', style: 'display: none;' });
  const addBtn = el('button', { type: 'submit', class: 'btn primary' }, ['Allow Port']);

  const rulesList = el('div', { style: 'display: flex; flex-direction: column; gap: 12px; margin-top: 24px;' }, [
    el('div', { style: 'padding: 24px; color: var(--muted);' }, ['Loading firewall rules...']),
  ]);

  let currentState = null;

  const renderRules = () => {
    const rules = (currentState && currentState.rules) || [];
    if (rules.length === 0) {
      fill(rulesList, el('div', { class: 'empty', style: 'padding: 24px; color: var(--muted);' }, ['No allowed ports or services in public zone.']));
      return;
    }
    fill(rulesList, el('div', { class: 'rows' }, rules.map((rule) => {
      const badgeText = rule.type === 'service' ? 'SERVICE' : 'PORT';
      return el('div', { class: 'item' }, [
        el('div', { class: 'item-main' }, [
          el('div', { style: 'display: flex; align-items: center; gap: 10px;' }, [
            el('span', { class: 'mono', style: 'font-weight: 600; font-size: var(--fs-3);' }, [rule.label || rule.value]),
            el('span', { class: 'badge muted', style: 'font-size: 11px;' }, [badgeText]),
          ]),
          el('div', { class: 'item-meta', style: 'margin-top: 4px; font-size: 12px; color: var(--muted);' }, [
            el('span', { class: 'mono' }, [`zone: ${currentState.zone || 'public'} · rule: ${rule.value}`]),
          ]),
        ]),
        el('div', { class: 'item-side', style: 'display: flex; gap: 8px;' }, [
          el('button', {
            type: 'button',
            class: 'btn danger btn-sm',
            onClick: async (e) => {
              const btn = e.currentTarget;
              btn.disabled = true;
              try {
                currentState = await api('DELETE', '/api/firewall/rules', { type: rule.type, value: rule.value });
                toast(`Removed ${rule.value}`);
                renderRules();
              } catch (err) {
                toast(err.message, true);
                btn.disabled = false;
              }
            },
          }, ['Remove']),
        ]),
      ]);
    })));
  };

  const loadRules = async () => {
    try {
      currentState = await api('GET', '/api/firewall');
      renderRules();
    } catch (err) {
      fill(rulesList, errorState(`Could not load firewall rules: ${err.message}`, loadRules));
    }
  };

  const addForm = el('form', {
    class: 'output-box',
    style: 'padding: 24px; margin-bottom: 28px;',
    onSubmit: async (e) => {
      e.preventDefault();
      formErr.style.display = 'none';
      const port = portInput.value.trim();
      const protocol = protoDropdown.getValue();
      if (!port) {
        formErr.textContent = 'Port is required';
        formErr.style.display = 'block';
        return;
      }
      addBtn.disabled = true;
      try {
        currentState = await api('POST', '/api/firewall/ports', { port, protocol });
        toast(`Allowed ${port}/${protocol}`);
        portInput.value = '';
        renderRules();
      } catch (err) {
        formErr.textContent = err.message;
        formErr.style.display = 'block';
      } finally {
        addBtn.disabled = false;
      }
    },
  }, [
    el('div', { class: 'eyebrow', style: 'margin-bottom: 16px;' }, ['Allow Firewall Port']),
    el('div', { class: 'form-inline', style: 'gap: 16px; align-items: flex-end;' }, [
      el('div', { style: 'flex: 1; min-width: 220px;' }, [
        el('label', { class: 'form-label' }, ['Port']),
        portInput,
      ]),
      el('div', {}, [
        el('label', { class: 'form-label' }, ['Protocol']),
        protoDropdown.element,
      ]),
      addBtn,
    ]),
    formErr,
  ]);

  const page = el('div', {}, [
    el('div', { class: 'page-head', style: 'margin-bottom: 32px;' }, [
      el('div', { class: 'eyebrow' }, ['Firewall']),
      el('h1', { class: 'page-title' }, ['Firewall Ports']),
      el('p', { class: 'page-desc' }, ['Allow or remove firewalld ports and services (including 22/SSH, 8000/TMGit, 8005/TMSystem).']),
    ]),
    addForm,
    rulesList,
  ]);

  fill(container, page);
  await loadRules();
}
