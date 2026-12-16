// TMSystem — UI Helpers & Components
// Date: 2026-11-16

export function el(tag, attrs = {}, children = []) {
  const element = document.createElement(tag);

  for (const [key, val] of Object.entries(attrs)) {
    if (val === undefined || val === null) continue;
    if (key.startsWith('on') && typeof val === 'function') {
      element.addEventListener(key.slice(2).toLowerCase(), val);
    } else if (key === 'className' || key === 'class') {
      element.className = val;
    } else if (key === 'text') {
      element.textContent = String(val);
    } else if (key === 'dataset' && typeof val === 'object') {
      for (const [dKey, dVal] of Object.entries(val)) {
        element.dataset[dKey] = dVal;
      }
    } else if (key === 'value') {
      element.value = val;
    } else if (key === 'checked' || key === 'disabled' || key === 'selected' || key === 'hidden') {
      element[key] = Boolean(val);
    } else {
      element.setAttribute(key, val === true ? '' : String(val));
    }
  }

  const childList = Array.isArray(children) ? children : [children];
  for (const child of childList) {
    if (child === null || child === undefined || child === false) continue;
    if (typeof child === 'string' || typeof child === 'number') {
      element.appendChild(document.createTextNode(String(child)));
    } else if (child instanceof Node) {
      element.appendChild(child);
    }
  }

  return element;
}

export function fill(container, ...nodes) {
  while (container.firstChild) {
    container.removeChild(container.firstChild);
  }
  for (const node of nodes) {
    if (node) container.appendChild(node);
  }
}

export function clear(node) {
  while (node.firstChild) {
    node.removeChild(node.firstChild);
  }
  return node;
}

export function toast(message, isError = false, duration = 3000) {
  const isErr = isError === true || isError === 'error';
  const container = document.getElementById('toast-container') || document.getElementById('toast');
  if (!container) return;

  const item = el('div', { className: `toast ${isErr ? 'toast-error' : ''}` }, [
    message
  ]);

  container.appendChild(item);

  setTimeout(() => {
    item.style.opacity = '0';
    item.style.transition = 'opacity 150ms ease-out';
    setTimeout(() => {
      if (item.parentNode) item.parentNode.removeChild(item);
    }, 150);
  }, duration);
}

export function dialog({ title, body, confirmText = 'Confirm', cancelText = 'Cancel', isDanger = false, input = null }) {
  return new Promise((resolve) => {
    const dialogElem = document.getElementById('app-dialog');
    const content = document.getElementById('dialog-content');
    if (!dialogElem || !content) {
      resolve(false);
      return;
    }

    let inputElem = null;
    const bodyChildren = [];

    if (typeof body === 'string') {
      bodyChildren.push(el('div', { className: 'dialog-body' }, [body]));
    } else if (body instanceof Node) {
      bodyChildren.push(body);
    }

    if (input) {
      inputElem = el('input', {
        type: 'text',
        className: 'form-control form-control-mono',
        value: input.value || '',
        placeholder: input.placeholder || '',
      });
      bodyChildren.push(el('div', { className: 'form-group', style: 'margin-top: 12px;' }, [inputElem]));
    }

    const onCancel = () => {
      dialogElem.close();
      resolve(false);
    };

    const onConfirm = () => {
      dialogElem.close();
      if (inputElem) {
        resolve(inputElem.value.trim());
      } else {
        resolve(true);
      }
    };

    const modal = el('div', {}, [
      el('h3', { className: 'dialog-title' }, [title]),
      ...bodyChildren,
      el('div', { className: 'dialog-actions' }, [
        el('button', { type: 'button', className: 'btn btn-secondary', onClick: onCancel }, [cancelText]),
        el('button', {
          type: 'button',
          className: `btn ${isDanger ? 'btn-danger' : 'btn-primary'}`,
          onClick: onConfirm,
        }, [confirmText]),
      ]),
    ]);

    fill(content, modal);
    dialogElem.showModal();

    if (inputElem) {
      inputElem.focus();
      inputElem.select();
      inputElem.addEventListener('keydown', (e) => {
        if (e.key === 'Enter') {
          e.preventDefault();
          onConfirm();
        }
      });
    }
  });
}

export function formatBytes(bytes) {
  if (bytes === null || bytes === undefined || isNaN(bytes)) return '—';
  if (bytes === 0) return '0 B';
  const k = 1024;
  const sizes = ['B', 'KB', 'MB', 'GB', 'TB'];
  const i = Math.floor(Math.log(bytes) / Math.log(k));
  const val = bytes / Math.pow(k, i);
  return `${val.toFixed(i === 0 ? 0 : 1)} ${sizes[i]}`;
}

export function formatDate(isoString) {
  if (!isoString) return '—';
  try {
    const d = new Date(isoString);
    if (isNaN(d.getTime())) return '—';
    const year = d.getFullYear();
    const month = String(d.getMonth() + 1).padStart(2, '0');
    const day = String(d.getDate()).padStart(2, '0');
    const hours = String(d.getHours()).padStart(2, '0');
    const mins = String(d.getMinutes()).padStart(2, '0');
    return `${year}-${month}-${day} ${hours}:${mins}`;
  } catch {
    return '—';
  }
}

export function errorState(message, onRetry) {
  return el('div', { className: 'output-box', style: 'text-align: center; padding: 48px 16px;' }, [
    el('p', { style: 'color: var(--danger); font-weight: 600; margin-bottom: 16px;' }, [message]),
    onRetry ? el('button', { type: 'button', className: 'btn btn-secondary', onClick: onRetry }, ['Retry']) : null,
  ]);
}

const SVG_NS = "http://www.w3.org/2000/svg";

const ICONS = {
  commit: [
    ["circle", { cx: "8", cy: "8", r: "3" }],
    ["line", { x1: "1", y1: "8", x2: "5", y2: "8" }],
    ["line", { x1: "11", y1: "8", x2: "15", y2: "8" }],
  ],
  "arrow-left": [
    ["line", { x1: "13", y1: "8", x2: "3", y2: "8" }],
    ["polyline", { points: "7,4 3,8 7,12" }],
  ],
  search: [
    ["circle", { cx: "7", cy: "7", r: "4" }],
    ["line", { x1: "10", y1: "10", x2: "14", y2: "14" }],
  ],
  close: [
    ["line", { x1: "4", y1: "4", x2: "12", y2: "12" }],
    ["line", { x1: "12", y1: "4", x2: "4", y2: "12" }],
  ],
  download: [
    ["path", { d: "M3 11v2a1 1 0 0 0 1 1h8a1 1 0 0 0 1-1v-2" }],
    ["line", { x1: "8", y1: "2", x2: "8", y2: "9" }],
    ["polyline", { points: "5,6 8,9 11,6" }],
  ],
  view: [
    ["path", { d: "M1 8s3-5 7-5 7 5 7 5-3 5-7 5-7-5-7-5z" }],
    ["circle", { cx: "8", cy: "8", r: "2.5" }],
  ],
  trash: [
    ["polyline", { points: "2,4 14,4" }],
    ["line", { x1: "6", y1: "4", x2: "6", y2: "2" }],
    ["line", { x1: "10", y1: "4", x2: "10", y2: "2" }],
    ["path", { d: "M3 4l1 9a1 1 0 0 0 1 1h6a1 1 0 0 0 1-1l1-9" }],
  ],
  edit: [
    ["path", { d: "M11 2l3 3-9 9H2v-3l9-9z" }],
  ],
  copy: [
    ["rect", { x: "5", y: "5", width: "9", height: "9" }],
    ["path", { d: "M11 5V3a1 1 0 0 0-1-1H3a1 1 0 0 0-1 1v7a1 1 0 0 0 1 1h2" }],
  ],
  check: [
    ["polyline", { points: "3,8 6,11 13,4" }],
  ],
  folder: [
    ["path", { d: "M2 3a1 1 0 0 0-1 1v8a1 1 0 0 0 1 1h12a1 1 0 0 0 1-1V6a1 1 0 0 0-1-1H8L6.5 3H2z" }]
  ],
  file: [
    ["path", { d: "M3 2h7l4 4v8a1 1 0 0 1-1 1H3a1 1 0 0 1-1-1V3a1 1 0 0 1 1-1z" }],
    ["polygon", { points: "10,2 10,6 14,6", fill: "currentColor", stroke: "currentColor" }]
  ],
  spinner: [
    ["circle", { cx: "8", cy: "8", r: "6", "stroke-dasharray": "28", "stroke-dashoffset": "10" }]
  ]
};

export function svgIcon(name, size = 14) {
  const svg = document.createElementNS(SVG_NS, "svg");
  svg.setAttribute("width", String(size));
  svg.setAttribute("height", String(size));
  svg.setAttribute("viewBox", "0 0 16 16");
  svg.setAttribute("fill", "none");
  svg.setAttribute("stroke", "currentColor");
  svg.setAttribute("stroke-width", "1.75");
  svg.setAttribute("stroke-linecap", "round");
  svg.setAttribute("stroke-linejoin", "round");
  svg.setAttribute("aria-hidden", "true");
  svg.classList.add("icon");

  const elements = ICONS[name] || [];
  for (const [tag, attrs] of elements) {
    const node = document.createElementNS(SVG_NS, tag);
    for (const [k, v] of Object.entries(attrs)) {
      node.setAttribute(k, v);
    }
    svg.appendChild(node);
  }
  return svg;
}
