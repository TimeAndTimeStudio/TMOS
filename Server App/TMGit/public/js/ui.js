// TMGit — DOM helpers and UI states (el, fill, states, confirmDialog, tabbed).
// Every server-provided string is inserted as text — never innerHTML.

/** Build an element. Text is always inserted with textContent — never innerHTML. */
export function el(tag, attrs, ...children) {
  const node = document.createElement(tag);
  if (attrs && typeof attrs === "object" && !(attrs instanceof Node) && !Array.isArray(attrs)) {
    for (const [key, value] of Object.entries(attrs)) {
      if (value === null || value === undefined || value === false) continue;
      if (key === "class") node.className = value;
      else if (key === "text") node.textContent = String(value);
      else if (key === "dataset") Object.assign(node.dataset, value);
      else if (key.startsWith("on") && typeof value === "function") {
        node.addEventListener(key.slice(2).toLowerCase(), value);
      } else if (key === "value") node.value = value;
      else if (key === "checked" || key === "disabled" || key === "selected" || key === "hidden") {
        node[key] = Boolean(value);
      } else node.setAttribute(key, value === true ? "" : String(value));
    }
  }
  append(node, children);
  return node;
}

function append(node, children) {
  for (const child of children) {
    if (child === null || child === undefined || child === false) continue;
    if (Array.isArray(child)) append(node, child);
    else if (child instanceof Node) node.appendChild(child);
    else node.appendChild(document.createTextNode(String(child)));
  }
}

export function clear(node) {
  while (node.firstChild) node.removeChild(node.firstChild);
  return node;
}

// ── toast ──────────────────────────────────────────────────────────────
let toastTimer = null;

export function toast(message, variant = "ok") {
  const node = document.getElementById("toast");
  if (!node) return;
  node.textContent = message;
  node.classList.toggle("error", variant === "error");
  node.classList.add("show");
  if (toastTimer) clearTimeout(toastTimer);
  toastTimer = setTimeout(() => {
    node.classList.remove("show");
    toastTimer = null;
  }, 3200);
}

// ── states ─────────────────────────────────────────────────────────────
export function skeleton(count = 3) {
  const wrap = el("div", { class: "stack", "aria-hidden": "true" });
  for (let i = 0; i < count; i++) wrap.append(el("div", { class: "skeleton" }));
  return wrap;
}

export function emptyState(title, hint) {
  return el(
    "div",
    { class: "empty" },
    el("h2", { text: title }),
    hint ? el("p", { class: "hint", text: hint }) : null,
  );
}

export function errorState(message, onRetry) {
  return el(
    "div",
    { class: "empty" },
    el("h2", { text: "Something went wrong" }),
    el("p", { class: "hint", text: message }),
    onRetry
      ? el(
          "button",
          { class: "btn secondary", type: "button", onClick: onRetry, text: "Retry" },
        )
      : null,
  );
}

/**
 * Load data into `container`: skeleton → content | empty | error+Retry.
 * `load` may be a promise or a function returning one (retried on Retry).
 * @param {Promise<any>|(()=>Promise<any>)} load
 * @param {(value:any)=>Node|null} render returns null for the empty state
 * @param {{skeleton?: number, empty?: () => Node}} [opts]
 */
export async function fill(container, load, opts = {}) {
  const promise = typeof load === "function" ? load() : load;
  clear(container);
  container.append(skeleton(opts.skeleton ?? 3));
  try {
    const value = await promise;
    clear(container);
    const node = await opts.render(value);
    if (node === null) {
      const emptyNode = opts.empty ? opts.empty() : emptyState("Nothing here yet.");
      if (emptyNode instanceof Node) {
        container.append(emptyNode);
      }
    } else if (node instanceof Node) {
      container.append(node);
    }
    return value;
  } catch (err) {
    clear(container);
    container.append(errorState(errorMessage(err), () => fill(container, load, opts)));
    return null;
  }
}

export function errorMessage(err) {
  if (!err) return "Unknown error.";
  if (typeof err === "string") return err;
  if (err.message) return err.message;
  return "Unknown error.";
}

// ── confirm dialog ─────────────────────────────────────────────────────
/**
 * Promise-returning confirmation built on the shell's <dialog>.
 * @param {{title:string, body:string, confirm?:string, cancel?:string, danger?:boolean}} opts
 */
export function confirmDialog(opts) {
  const dialog = document.getElementById("confirm");
  const title = document.getElementById("confirmTitle");
  const body = document.getElementById("confirmBody");
  const ok = document.getElementById("confirmOk");
  const cancel = document.getElementById("confirmCancel");
  if (!dialog) return Promise.resolve(false);

  title.textContent = opts.title || "Are you sure?";
  body.textContent = opts.body || "";
  body.hidden = !opts.body;
  ok.textContent = opts.confirm || "Confirm";
  cancel.textContent = opts.cancel || "Cancel";
  ok.className = `btn ${opts.danger ? "danger" : "primary"}`;

  return new Promise((resolve) => {
    const done = (result) => {
      dialog.removeEventListener("close", onClose);
      resolve(result);
    };
    const onClose = () => done(dialog.returnValue === "confirm");
    dialog.addEventListener("close", onClose);
    dialog.returnValue = "cancel";
    if (typeof dialog.showModal === "function") dialog.showModal();
    else dialog.setAttribute("open", "");
    // Keep focus inside the dialog; Escape closes it natively.
  });
}

// ── tabs ───────────────────────────────────────────────────────────────
/**
 * Underline tabs with proper ARIA roles. Arrow keys move between tabs.
 * @param {{id:string,label:string}[]} tabs
 * @param {string} activeId
 * @param {(id:string)=>void} onSelect
 */
export function tabbed(tabs, activeId, onSelect) {
  const bar = el("div", { class: "tabs", role: "tablist" });
  const buttons = tabs.map((tab) =>
    el(
      "button",
      {
        type: "button",
        role: "tab",
        id: `tab-${tab.id}`,
        "aria-controls": `panel-${tab.id}`,
        "aria-selected": String(tab.id === activeId),
        tabindex: tab.id === activeId ? "0" : "-1",
        text: tab.label,
        onClick: () => onSelect(tab.id),
      },
    ),
  );
  buttons.forEach((b) => bar.append(b));

  bar.addEventListener("keydown", (event) => {
    const keys = ["ArrowLeft", "ArrowRight", "Home", "End"];
    if (!keys.includes(event.key)) return;
    event.preventDefault();
    const index = buttons.indexOf(document.activeElement);
    if (index < 0) return;
    let next = index;
    if (event.key === "ArrowLeft") next = (index - 1 + buttons.length) % buttons.length;
    if (event.key === "ArrowRight") next = (index + 1) % buttons.length;
    if (event.key === "Home") next = 0;
    if (event.key === "End") next = buttons.length - 1;
    buttons[next].focus();
    onSelect(tabs[next].id);
  });

  return bar;
}

// ── formatters ─────────────────────────────────────────────────────────
export function formatDate(iso) {
  if (!iso) return "—";
  const date = new Date(iso);
  if (Number.isNaN(date.getTime())) return String(iso).replace(/,/g, "");
  return date
    .toLocaleString(undefined, {
      year: "numeric",
      month: "short",
      day: "numeric",
      hour: "2-digit",
      minute: "2-digit",
    })
    .replace(/,/g, "");
}

export function formatBytes(bytes) {
  const n = Number(bytes);
  if (!Number.isFinite(n) || n < 0) return "—";
  if (n < 1024) return `${n} B`;
  const units = ["KB", "MB", "GB", "TB"];
  let value = n / 1024;
  let i = 0;
  while (value >= 1024 && i < units.length - 1) {
    value /= 1024;
    i++;
  }
  return `${value.toFixed(value >= 10 || i === 0 ? 0 : 1)} ${units[i]}`;
}

export function commitWord(count) {
  return `${count} ${count === 1 ? "commit" : "commits"}`;
}

export function createUrlBox(gitUrl) {
  const text = el("span", { class: "mono repo-url-text", text: gitUrl });
  const copyBtn = el(
    "button",
    {
      class: "btn secondary copy-btn-square",
      type: "button",
      title: "Copy .git URL",
      "aria-label": "Copy .git URL",
      onClick: async () => {
        try {
          await navigator.clipboard.writeText(gitUrl);
          toast("Copied .git URL to clipboard!");
          clear(copyBtn);
          copyBtn.append(svgIcon("check", 13));
          setTimeout(() => {
            clear(copyBtn);
            copyBtn.append(svgIcon("copy", 13));
          }, 2000);
        } catch {
          toast("Could not copy URL.", "error");
        }
      },
    },
    svgIcon("copy", 13),
  );

  return el("div", { class: "repo-url-box" }, text, copyBtn);
}

// ── SVG icons (no external requests, no innerHTML, no emojis) ───────────
const SVG_NS = ["http:", "", "www.w3.org", "2000", "svg"].join("/");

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
  "chevron-up": [
    ["polyline", { points: "3,10 8,5 13,10" }],
  ],
  "chevron-down": [
    ["polyline", { points: "3,6 8,11 13,6" }],
  ],
  folder: [
    ["path", { d: "M2 3h4l2 2h6a1 1 0 0 1 1 1v7a1 1 0 0 1-1 1H2a1 1 0 0 1-1-1V4a1 1 0 0 1 1-1z" }],
  ],
  file: [
    ["path", { d: "M3 2h7l4 4v8a1 1 0 0 1-1 1H3a1 1 0 0 1-1-1V3a1 1 0 0 1 1-1z" }],
    ["polygon", { points: "10,2 10,6 14,6", fill: "currentColor" }],
  ],
  plus: [
    ["line", { x1: "8", y1: "2", x2: "8", y2: "14" }],
    ["line", { x1: "2", y1: "8", x2: "14", y2: "8" }],
  ],
  upload: [
    ["path", { d: "M3 12v1a1 1 0 0 0 1 1h8a1 1 0 0 0 1-1v-1" }],
    ["line", { x1: "8", y1: "11", x2: "8", y2: "3" }],
    ["polyline", { points: "5,6 8,3 11,6" }],
  ],
  tag: [
    ["path", { d: "M1.5 1.5h5l8 8-5 5-8-8v-5z" }],
    ["circle", { cx: "4.5", cy: "4.5", r: "1" }],
  ],
  archive: [
    ["rect", { x: "2", y: "2", width: "12", height: "4" }],
    ["path", { d: "M3 6v7a1 1 0 0 0 1 1h8a1 1 0 0 0 1-1V6" }],
    ["line", { x1: "6.5", y1: "9.5", x2: "9.5", y2: "9.5" }],
  ],
  spinner: [
    ["circle", { cx: "8", cy: "8", r: "6", "stroke-dasharray": "28", "stroke-dashoffset": "10" }],
  ],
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
