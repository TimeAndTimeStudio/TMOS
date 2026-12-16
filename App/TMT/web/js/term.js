// Owner: Time And Time Studio
// Date: 2026-10-15 15:40 +0700
//
// A minimal VT100/xterm-subset terminal screen: pure screen-model logic,
// no DOM, so the same file runs in the browser and in node --test.
// Cell = { c, f, b, a }: character, foreground, background, attribute bits.

import { graphicToHtml } from './glyphs.js';

export const A_BOLD = 1;
export const A_DIM = 2;
export const A_ITALIC = 4;
export const A_UNDERLINE = 8;
export const A_INVERSE = 16;
export const A_STRIKE = 32;
export const A_HIDDEN = 64;

const GROUND = 0;
const ESC = 1;
const CSI = 2;
const OSC = 3;
const OSC_ESC = 4;
const DCS = 5;
const DCS_ESC = 6;
const ESC_NEXT = 7;

const MAX_OSC = 8192;
const DEFAULT_SCROLLBACK = 500;
const DEC_GRAPHICS = {
  '`': '◆', a: '▒', f: '°', g: '±', j: '┘', k: '┐', l: '┌', m: '└',
  n: '┼', o: '⎺', p: '⎻', q: '─', r: '⎼', s: '⎽', t: '├', u: '┤',
  v: '┴', w: '┬', x: '│', y: '≤', z: '≥', '{': 'π', '|': '≠', '}': '£', '~': '·',
};

// --- character widths ---------------------------------------------------------
// wcwidth in spirit: combining marks take no cell of their own (Thai vowels
// ride on their consonant), East-Asian wide characters and emoji take two.

const COMBINING = [
  [0x0300, 0x036f], [0x0483, 0x0489], [0x0591, 0x05bd], [0x05bf, 0x05bf],
  [0x05c1, 0x05c2], [0x05c4, 0x05c5], [0x05c7, 0x05c7], [0x0610, 0x061a],
  [0x064b, 0x065f], [0x0670, 0x0670], [0x06d6, 0x06dc], [0x06df, 0x06e4],
  [0x06e7, 0x06e8], [0x06ea, 0x06ed], [0x0711, 0x0711], [0x0730, 0x074a],
  [0x07a6, 0x07b0], [0x07eb, 0x07f3], [0x0816, 0x0819], [0x081b, 0x0823],
  [0x0825, 0x0827], [0x0829, 0x082d], [0x0859, 0x085b], [0x08e3, 0x0902],
  [0x093a, 0x093a], [0x093c, 0x093c], [0x0941, 0x0948], [0x094d, 0x094d],
  [0x0951, 0x0957], [0x0962, 0x0963], [0x0e31, 0x0e31], [0x0e34, 0x0e3a],
  [0x0e47, 0x0e4e], [0x0eb1, 0x0eb1], [0x0eb4, 0x0ebc], [0x0ec8, 0x0ecd],
  [0x0f18, 0x0f19], [0x0f35, 0x0f35], [0x0f37, 0x0f37], [0x0f39, 0x0f39],
  [0x0f71, 0x0f7e], [0x0f80, 0x0f84], [0x0f86, 0x0f87], [0x0f8d, 0x0f97],
  [0x0f99, 0x0fbc], [0x0fc6, 0x0fc6], [0x102d, 0x1030], [0x1032, 0x1037],
  [0x1039, 0x103a], [0x103d, 0x103e], [0x1058, 0x1059], [0x105e, 0x1060],
  [0x1071, 0x1074], [0x1082, 0x1082], [0x1085, 0x1086], [0x108d, 0x108d],
  [0x135d, 0x135f], [0x1712, 0x1714], [0x1732, 0x1734], [0x1752, 0x1753],
  [0x1772, 0x1773], [0x17b4, 0x17b5], [0x17b7, 0x17bd], [0x17c6, 0x17c6],
  [0x17c9, 0x17d3], [0x17dd, 0x17dd], [0x180b, 0x180e], [0x18a9, 0x18a9],
  [0x1920, 0x1922], [0x1927, 0x1928], [0x1932, 0x1932], [0x1939, 0x193b],
  [0x1a17, 0x1a18], [0x1a1b, 0x1a1b], [0x1a56, 0x1a56], [0x1a58, 0x1a5e],
  [0x1a60, 0x1a60], [0x1a62, 0x1a62], [0x1a65, 0x1a6c], [0x1a73, 0x1a7c],
  [0x1a7f, 0x1a7f], [0x1ab0, 0x1abe], [0x1b00, 0x1b03], [0x1b34, 0x1b34],
  [0x1b36, 0x1b3a], [0x1b3c, 0x1b3c], [0x1b42, 0x1b42], [0x1b6b, 0x1b73],
  [0x1b80, 0x1b81], [0x1ba2, 0x1ba5], [0x1ba8, 0x1ba9], [0x1bab, 0x1bad],
  [0x1be6, 0x1be6], [0x1be8, 0x1be9], [0x1bed, 0x1bed], [0x1bef, 0x1bf1],
  [0x1c2c, 0x1c33], [0x1c36, 0x1c37], [0x1cd0, 0x1cd2], [0x1cd4, 0x1ce0],
  [0x1ce2, 0x1ce8], [0x1ced, 0x1ced], [0x1cf4, 0x1cf4], [0x1cf8, 0x1cf9],
  [0x1dc0, 0x1df5], [0x1dfc, 0x1dff], [0x20d0, 0x20f0], [0x2cef, 0x2cf1],
  [0x2d7f, 0x2d7f], [0x2de0, 0x2dff], [0x302a, 0x302d], [0x3099, 0x309a],
  [0xa66f, 0xa672], [0xa674, 0xa67d], [0xa69e, 0xa69f], [0xa6f0, 0xa6f1],
  [0xa802, 0xa802], [0xa806, 0xa806], [0xa80b, 0xa80b], [0xa825, 0xa826],
  [0xa8c4, 0xa8c4], [0xa8e0, 0xa8f1], [0xa926, 0xa92d], [0xa947, 0xa951],
  [0xa980, 0xa982], [0xa9b3, 0xa9b3], [0xa9b6, 0xa9b9], [0xa9bc, 0xa9bc],
  [0xa9e5, 0xa9e5], [0xaa29, 0xaa2e], [0xaa31, 0xaa32], [0xaa35, 0xaa36],
  [0xaa43, 0xaa43], [0xaa4c, 0xaa4c], [0xaa7c, 0xaa7c], [0xaab0, 0xaab0],
  [0xaab2, 0xaab4], [0xaab7, 0xaab8], [0xaabe, 0xaabf], [0xaac1, 0xaac1],
  [0xaaec, 0xaaed], [0xaaf6, 0xaaf6], [0xabe5, 0xabe5], [0xabe8, 0xabe8],
  [0xabed, 0xabed], [0xfb1e, 0xfb1e], [0xfe00, 0xfe0f], [0xfe20, 0xfe2f],
  [0x101fd, 0x101fd], [0x102e0, 0x102e0], [0x1d167, 0x1d169],
  [0x1d173, 0x1d182], [0x1d185, 0x1d18b], [0x1d1aa, 0x1d1ad],
  [0x1d242, 0x1d244], [0xe0100, 0xe01ef],
  [0x200b, 0x200f], [0x2028, 0x202e], [0x2060, 0x2064], [0xfeff, 0xfeff],
];

const WIDE = [
  [0x1100, 0x115f], [0x2329, 0x232a], [0x2e80, 0x303e], [0x3041, 0x33ff],
  [0x3400, 0x4dbf], [0x4e00, 0x9fff], [0xa000, 0xa4cf], [0xa960, 0xa97f],
  [0xac00, 0xd7a3], [0xf900, 0xfaff], [0xfe10, 0xfe19], [0xfe30, 0xfe6f],
  [0xff00, 0xff60], [0xffe0, 0xffe6], [0x16fe0, 0x16fe4], [0x17000, 0x187f7],
  [0x18800, 0x18cd5], [0x1b000, 0x1b152], [0x1b164, 0x1b167],
  [0x1b170, 0x1b2fb], [0x1f004, 0x1f004], [0x1f0cf, 0x1f0cf],
  [0x1f18e, 0x1f18e], [0x1f191, 0x1f19a], [0x1f200, 0x1f320],
  [0x1f32d, 0x1f335], [0x1f337, 0x1f37c], [0x1f37e, 0x1f393],
  [0x1f3a0, 0x1f3ca], [0x1f3cf, 0x1f3d3], [0x1f3e0, 0x1f3f0],
  [0x1f3f4, 0x1f3f4], [0x1f3f8, 0x1f43e], [0x1f440, 0x1f440],
  [0x1f442, 0x1f4fc], [0x1f4ff, 0x1f53d], [0x1f54b, 0x1f54e],
  [0x1f550, 0x1f567], [0x1f57a, 0x1f57a], [0x1f595, 0x1f596],
  [0x1f5a4, 0x1f5a4], [0x1f5fb, 0x1f64f], [0x1f680, 0x1f6c5],
  [0x1f6cc, 0x1f6cc], [0x1f6d0, 0x1f6d2], [0x1f6eb, 0x1f6ec],
  [0x1f6f4, 0x1f6fc], [0x1f7e0, 0x1f7eb], [0x1f90c, 0x1f93a],
  [0x1f93c, 0x1f945], [0x1f947, 0x1f9ff], [0x1fa70, 0x1faff],
  [0x20000, 0x2fffd], [0x30000, 0x3fffd],
];

function inRanges(cp, ranges) {
  let lo = 0;
  let hi = ranges.length - 1;
  while (lo <= hi) {
    const mid = (lo + hi) >> 1;
    if (cp < ranges[mid][0]) hi = mid - 1;
    else if (cp > ranges[mid][1]) lo = mid + 1;
    else return true;
  }
  return false;
}

export function charWidth(cp) {
  if (cp < 0x20 || (cp >= 0x7f && cp < 0xa0)) return 0;
  if (inRanges(cp, COMBINING)) return 0;
  if (inRanges(cp, WIDE)) return 2;
  return 1;
}

// --- colors -------------------------------------------------------------------

const HEX = (n) => n.toString(16).padStart(2, '0');

export function resolveColor(color, defaultValue, { bold = false } = {}) {
  if (color === null || color === undefined) return defaultValue;
  if (typeof color === 'object') return `rgb(${color.r},${color.g},${color.b})`;
  let idx = color;
  if (bold && idx < 8) idx += 8; // bold + base color = the bright variant
  if (idx < 16) return `var(--t${idx})`;
  if (idx < 232) {
    const n = idx - 16;
    const steps = [0, 95, 135, 175, 215, 255];
    return `rgb(${steps[(n / 36) | 0]},${steps[((n / 6) | 0) % 6]},${steps[n % 6]})`;
  }
  const g = 8 + (idx - 232) * 10;
  return `rgb(${g},${g},${g})`;
}

function escapeHtml(text) {
  return text.replace(/[&<>"']/g, (ch) => (
    ch === '&' ? '&amp;' : ch === '<' ? '&lt;' : ch === '>' ? '&gt;' : ch === '"' ? '&quot;' : '&#39;'
  ));
}

function cellStyle(cell, theme) {
  // Fully default cells need no span — the screen container already carries
  // the default foreground/background.
  if (cell.a === 0 && cell.f === null && cell.b === null) return '';
  const parts = [];
  const bold = (cell.a & A_BOLD) !== 0;
  if (bold) parts.push('font-weight:700');
  if (cell.a & A_DIM) parts.push('opacity:.65');
  if (cell.a & A_ITALIC) parts.push('font-style:italic');
  if (cell.a & A_STRIKE) parts.push('text-decoration:underline line-through');
  else if (cell.a & A_UNDERLINE) parts.push('text-decoration:underline');

  const fg = cell.a & A_INVERSE
    ? resolveColor(cell.b, theme.defBg)
    : resolveColor(cell.f, theme.defFg, { bold });
  parts.push(`color:${fg}`);
  return parts.join(';');
}

function cellBackground(cell, theme) {
  if (!cell) return null;
  return cell.a & A_INVERSE
    ? resolveColor(cell.f, theme.defFg, { bold: !!(cell.a & A_BOLD) })
    : cell.b === null ? null : resolveColor(cell.b, theme.defBg);
}

function backgroundToHtml(line, theme) {
  let html = '';
  let start = 0;
  let previous = null;
  const flush = (end) => {
    if (previous !== null) {
      html += `<span class="bg" style="left:calc(var(--col-w) * ${start});width:calc(var(--col-w) * ${end - start});background:${previous}"></span>`;
    }
  };
  for (let x = 0; x <= line.length; x += 1) {
    const bg = cellBackground(line[x], theme);
    if (bg !== previous) {
      flush(x);
      previous = bg;
      start = x;
    }
  }
  return html ? `<span class="backgrounds" aria-hidden="true">${html}</span>` : '';
}

// One row → HTML: every visible cell becomes a fixed-width block (class `c`,
// doubled to `w2` when the next cell is the spacer of a wide pair), so glyph
// advance can never drift off the grid — Thai, CJK and emoji all land in
// their columns. Adjacent cells sharing a style collapse into one wrapper
// span; trailing default cells are dropped (the row background covers them).
// Backgrounds form a separate first layer, as in VTE draw_rows(): changing a
// glyph's foreground or dim attribute must not split or dim its background.
export function sanitizeHttpUrl(raw) {
  if (typeof raw !== 'string') return null;
  const trimmed = raw.trim();
  if (!/^https?:\/\/\S+$/i.test(trimmed)) return null;
  try {
    const parsed = new URL(trimmed);
    if (parsed.protocol !== 'http:' && parsed.protocol !== 'https:') return null;
    return trimmed;
  } catch {
    return null;
  }
}

export function trimUrlTrailing(raw) {
  let url = raw;
  while (url.length > 0) {
    const last = url[url.length - 1];
    if (last === '.' || last === ',' || last === ';' || last === ':' || last === '!' || last === '?' || last === '\'') {
      url = url.slice(0, -1);
      continue;
    }
    if (last === ')' || last === ']' || last === '}') {
      const open = last === ')' ? '(' : last === ']' ? '[' : '{';
      let opens = 0;
      let closes = 0;
      for (const ch of url) {
        if (ch === open) opens += 1;
        else if (ch === last) closes += 1;
      }
      if (closes > opens) {
        url = url.slice(0, -1);
        continue;
      }
    }
    break;
  }
  return url;
}

const URL_RE = /https?:\/\/[^\s<>"'`\]]+/gi;

function detectLineLinks(line, end) {
  const urls = new Array(end).fill(null);
  let text = '';
  const colOfOffset = [];

  for (let i = 0; i < end; i += 1) {
    const cell = line[i];
    if (!cell || cell.c === '') continue;
    if (cell.u) urls[i] = cell.u;
    const ch = (cell.a & A_HIDDEN) !== 0 ? ' ' : cell.c;
    text += ch;
    for (let k = 0; k < ch.length; k += 1) colOfOffset.push(i);
  }

  if (text.includes('http://') || text.includes('https://') || text.includes('HTTP://') || text.includes('HTTPS://')) {
    URL_RE.lastIndex = 0;
    let match;
    while ((match = URL_RE.exec(text)) !== null) {
      const cleaned = trimUrlTrailing(match[0]);
      const valid = sanitizeHttpUrl(cleaned);
      if (!valid) continue;
      const startOff = match.index;
      const endOff = startOff + cleaned.length;
      for (let off = startOff; off < endOff && off < colOfOffset.length; off += 1) {
        const col = colOfOffset[off];
        if (!urls[col]) urls[col] = valid;
      }
    }
  }
  return urls;
}

export function lineToHtml(line, theme) {
  // Trailing default blanks (and empty slots) are dropped — the row background
  // covers them. A spacer stops the walk: its wide character comes with it.
  let end = line.length;
  while (end > 0) {
    const cell = line[end - 1];
    if (!cell || (cell.c === ' ' && cell.a === 0 && cell.b === null && cell.f === null && !cell.u)) {
      end -= 1;
      continue;
    }
    break;
  }

  const urls = detectLineLinks(line, end);
  let html = backgroundToHtml(line, theme);
  let styleKey = null;
  let run = '';

  const flush = () => {
    if (run === '') return;
    html += styleKey ? `<span style="${styleKey}">${run}</span>` : run;
    run = '';
  };

  for (let i = 0; i < end; i += 1) {
    const cell = line[i];
    if (!cell || cell.c === '') continue; // spacer of a wide pair — the w2 cell paid for it
    const hidden = (cell.a & A_HIDDEN) !== 0;
    const text = hidden ? ' ' : cell.c;
    const key = hidden ? 'opacity:0' : cellStyle(cell, theme);
    if (key !== styleKey) {
      flush();
      styleKey = key;
    }
    const wide = line[i + 1]?.spacer === true;
    const url = urls[i];
    const cls = `c${wide ? ' w2' : ''}${url ? ' link' : ''}`;
    const urlAttr = url ? ` data-url="${escapeHtml(url)}"` : '';
    run += `<span class="${cls}" data-col="${i}"${urlAttr}>${graphicToHtml(text) ?? escapeHtml(text)}</span>`;
  }
  flush();
  return html;
}

// --- screen model -------------------------------------------------------------

function blankCell(bg) {
  return { c: ' ', f: null, b: bg ?? null, a: 0 };
}

function blankLine(cols, bg) {
  const line = new Array(cols);
  for (let i = 0; i < cols; i += 1) line[i] = blankCell(bg);
  return line;
}

function blankScreen(cols, rows, bg) {
  const lines = new Array(rows);
  for (let i = 0; i < rows; i += 1) lines[i] = blankLine(cols, bg);
  return { lines };
}

function clampInt(value, min, max) {
  if (!Number.isFinite(value)) return min;
  return Math.min(max, Math.max(min, Math.floor(value)));
}

export class Terminal {
  constructor(cols = 80, rows = 24, options = {}) {
    this.cols = Math.max(2, Math.floor(cols));
    this.rows = Math.max(2, Math.floor(rows));
    this.onTitle = options.onTitle ?? null;
    this.onResponse = options.onResponse ?? null;
    this.onChange = options.onChange ?? null;
    this.maxScrollback = options.maxScrollback ?? DEFAULT_SCROLLBACK;

    this.main = blankScreen(this.cols, this.rows, null);
    this.alt = blankScreen(this.cols, this.rows, null);
    this.screen = this.main;
    this.scrollback = [];

    this.x = 0;
    this.y = 0;
    this.saved = this._savedState();
    this.savedAlt = this._savedState();

    this.fg = null;
    this.bg = null;
    this.attrs = 0;
    this.hyperlink = null;
    this.top = 0;
    this.bottom = this.rows - 1;
    this.originMode = false;
    this.wrapPending = false;
    this.lastPrinted = ' ';
    this.charsets = ['B', 'B', 'B', 'B'];
    this.charset = 0;
    this.charsetSlot = null;
    this.tabs = new Set();
    for (let i = 8; i < this.cols; i += 8) this.tabs.add(i);

    this.modes = {
      cursorVisible: true,
      applicationCursor: false,
      autoWrap: true,
      bracketedPaste: false,
      insert: false,
      mouseTracking: 0,
      mouseSgr: false,
      syncOutput: false,
    };

    this.title = '';
    this.state = GROUND;
    this.paramText = '';
    this.intermediates = '';
    this.privateMarker = '';
    this.oscText = '';
    this.decoder = new TextDecoder('utf-8');
    this.dirty = false;
    this._syncTimer = null;
  }

  _savedState() {
    return { x: 0, y: 0, fg: null, bg: null, attrs: 0, origin: false, wrap: false };
  }

  // --- feeding ---------------------------------------------------------------

  feed(data) {
    let text;
    if (typeof data === 'string') {
      text = data;
    } else if (data instanceof Uint8Array) {
      text = this.decoder.decode(data, { stream: true });
    } else if (data instanceof ArrayBuffer) {
      text = this.decoder.decode(new Uint8Array(data), { stream: true });
    } else {
      return;
    }
    this._consume(text);
    this._changed();
  }

  _changed() {
    this.dirty = true;
    if (this.modes.syncOutput) {
      if (!this._syncTimer && typeof setTimeout === 'function') {
        this._syncTimer = setTimeout(() => {
          this._syncTimer = null;
          this.modes.syncOutput = false;
          if (this.onChange) this.onChange();
        }, 120);
      }
      return;
    }
    if (this.onChange) this.onChange();
  }

  _consume(text) {
    for (let i = 0; i < text.length; ) {
      const cp = text.codePointAt(i);
      const ch = String.fromCodePoint(cp);
      i += ch.length;

      switch (this.state) {
        case GROUND:
          this._ground(cp, ch);
          break;
        case ESC:
          this._esc(cp, ch);
          break;
        case CSI:
          this._csi(cp, ch);
          break;
        case OSC:
          this._osc(cp, ch);
          break;
        case OSC_ESC:
          // The ESC ended the string (BEL or ST); the following byte — the
          // backslash of ST — is consumed with it.
          this.state = GROUND;
          break;
        case DCS:
          this.state = ch === '\x1b' ? DCS_ESC : DCS;
          break;
        case DCS_ESC:
          this.state = ch === '\\' ? GROUND : DCS;
          break;
        case ESC_NEXT:
          if (this.charsetSlot !== null) {
            this.charsets[this.charsetSlot] = ch;
            this.charsetSlot = null;
          }
          this.state = GROUND;
          break;
        default:
          this.state = GROUND;
      }
    }
  }

  // --- ground state ----------------------------------------------------------

  _ground(cp, ch) {
    if (cp === 0x1b) {
      this.state = ESC;
      return;
    }
    if (cp >= 0x20 && cp !== 0x7f) {
      if (this.charsets[this.charset] === '0' && DEC_GRAPHICS[ch]) {
        ch = DEC_GRAPHICS[ch];
        cp = ch.codePointAt(0);
      }
      this._print(cp, ch);
      return;
    }
    switch (cp) {
      case 0x07: // BEL
        break;
      case 0x08:
        this._backspace();
        break;
      case 0x09:
        this._tab();
        break;
      case 0x0a:
        // The renderer is also used directly over a PTY. Treat LF as a
        // terminal line break even if the slave's ONLCR output translation
        // is disabled, so shell prompts after Ctrl+C start at column zero.
        this.x = 0;
        this.wrapPending = false;
        this._lineFeed();
        break;
      case 0x0b:
      case 0x0c:
        this._lineFeed();
        break;
      case 0x0d:
        this.x = 0;
        this.wrapPending = false;
        break;
      case 0x0e: // SO: invoke G1
        this.charset = 1;
        break;
      case 0x0f: // SI: invoke G0
        this.charset = 0;
        break;
      default:
        break; // remaining C0 — ignored
    }
  }

  _print(cp, ch) {
    const width = charWidth(cp);

    if (width === 0) {
      // Combining mark: hang it off the cell the cursor sits after.
      if (this.wrapPending) {
        this._appendToCell(this.y, this.cols - 1, ch);
        return;
      }
      if (this.x === 0) return;
      this._appendToCell(this.y, this.x - 1, ch);
      return;
    }

    if (this.wrapPending) {
      if (this.screen.lines[this.y]) this.screen.lines[this.y].wrapped = true;
      this.x = 0;
      this._lineFeed();
      this.wrapPending = false;
    }

    if (width === 2 && this.x >= this.cols - 1) {
      if (this.modes.autoWrap) {
        if (this.screen.lines[this.y]) this.screen.lines[this.y].wrapped = true;
        this.x = 0;
        this._lineFeed();
      } else {
        this.x = Math.max(0, this.cols - 2);
      }
    }

    const line = this.screen.lines[this.y];

    if (this.modes.insert) {
      for (let i = this.cols - 1; i > this.x + width - 1; i -= 1) {
        line[i] = line[i - width];
      }
      for (let i = 0; i < width; i += 1) {
        if (this.x + i < this.cols) line[this.x + i] = blankCell(this.bg);
      }
    }

    this._clearWideAt(line, this.x);
    if (width === 2 && this.x + 1 < this.cols) this._clearWideAt(line, this.x + 1);

    const cell = { c: ch, f: this.fg, b: this.bg, a: this.attrs };
    if (this.hyperlink) cell.u = this.hyperlink;
    line[this.x] = cell;
    if (width === 2 && this.x + 1 < this.cols) {
      const spacer = { c: '', f: this.fg, b: this.bg, a: this.attrs, spacer: true };
      if (this.hyperlink) spacer.u = this.hyperlink;
      line[this.x + 1] = spacer;
    }
    this.lastPrinted = ch;
    this.x += width;

    if (this.x >= this.cols) {
      this.x = this.cols - 1;
      if (this.modes.autoWrap) this.wrapPending = true;
    }
  }

  _clearWideAt(line, x) {
    const cell = line[x];
    if (!cell) return;
    if (cell.spacer && x > 0) {
      const main = line[x - 1];
      if (main && main.c !== '') line[x - 1] = blankCell(this.bg);
    } else if (cell.c !== '' && charWidth(cell.c.codePointAt(0)) === 2 && x + 1 < this.cols) {
      const next = line[x + 1];
      if (next && next.spacer) line[x + 1] = blankCell(this.bg);
    }
  }

  _appendToCell(y, x, text) {
    const line = this.screen.lines[y];
    if (!line || x < 0 || x >= this.cols) return;
    const cell = line[x];
    if (!cell || cell.c === '') return;
    cell.c += text;
  }

  _backspace() {
    this.wrapPending = false;
    if (this.x > 0) this.x -= 1;
  }

  _tab() {
    this.wrapPending = false;
    let next = this.cols - 1;
    for (let i = this.x + 1; i < this.cols; i += 1) {
      if (this.tabs.has(i)) {
        next = i;
        break;
      }
    }
    this.x = next;
  }

  _lineFeed() {
    this.wrapPending = false;
    if (this.y === this.bottom) {
      this._scrollUp(1);
    } else if (this.y < this.rows - 1) {
      this.y += 1;
    }
  }

  _reverseIndex() {
    this.wrapPending = false;
    if (this.y === this.top) this._scrollDown(1);
    else if (this.y > 0) this.y -= 1;
  }

  _scrollUp(count) {
    const screen = this.screen;
    const toScrollback = screen === this.main && this.top === 0;
    for (let n = 0; n < count; n += 1) {
      const removed = screen.lines.splice(this.top, 1)[0];
      if (toScrollback) {
        this.scrollback.push(removed);
        while (this.scrollback.length > this.maxScrollback) this.scrollback.shift();
      }
      screen.lines.splice(this.bottom, 0, blankLine(this.cols, this.bg));
    }
  }

  _scrollDown(count) {
    const screen = this.screen;
    for (let n = 0; n < count; n += 1) {
      screen.lines.splice(this.bottom, 1);
      screen.lines.splice(this.top, 0, blankLine(this.cols, this.bg));
    }
  }

  // --- escape sequences ------------------------------------------------------

  _esc(cp, ch) {
    switch (ch) {
      case '[':
        this.state = CSI;
        this.paramText = '';
        this.intermediates = '';
        this.privateMarker = '';
        return;
      case ']':
        this.state = OSC;
        this.oscText = '';
        return;
      case 'P':
      case '^':
      case '_':
        this.state = DCS;
        return;
      case '7':
        this._saveCursor();
        this.state = GROUND;
        return;
      case '8':
        this._restoreCursor();
        this.state = GROUND;
        return;
      case 'D':
        this._lineFeed();
        this.state = GROUND;
        return;
      case 'E':
        this.x = 0;
        this._lineFeed();
        this.state = GROUND;
        return;
      case 'M':
        this._reverseIndex();
        this.state = GROUND;
        return;
      case 'H':
        this.tabs.add(this.x);
        this.state = GROUND;
        return;
      case 'c':
        this._fullReset();
        this.state = GROUND;
        return;
      case '#':
        this.charsetSlot = null;
        this.state = ESC_NEXT;
        return;
      case '(':
      case ')':
      case '*':
      case '+':
        this.charsetSlot = ['(', ')', '*', '+'].indexOf(ch);
        this.state = ESC_NEXT;
        return;
      case '%':
        this.charsetSlot = null;
        this.state = ESC_NEXT;
        return;
      case '\\':
        this.state = GROUND;
        return;
      default:
        this.state = GROUND; // =, >, n, o, ... — consumed and ignored
    }
  }

  _osc(cp, ch) {
    if (cp === 0x07) {
      this._runOsc();
      this.state = GROUND;
      return;
    }
    if (cp === 0x1b) {
      this._runOsc();
      this.state = OSC_ESC;
      return;
    }
    if (this.oscText.length < MAX_OSC) this.oscText += ch;
  }

  _runOsc() {
    const sep = this.oscText.indexOf(';');
    if (sep < 0) return;
    const code = this.oscText.slice(0, sep);
    const value = this.oscText.slice(sep + 1);
    if (code === '0' || code === '2') {
      this.title = value;
      if (this.onTitle) this.onTitle(value);
    } else if (code === '8') {
      const urlSep = value.indexOf(';');
      if (urlSep >= 0) {
        const rawUrl = value.slice(urlSep + 1);
        this.hyperlink = rawUrl ? sanitizeHttpUrl(rawUrl) : null;
      }
    }
  }

  _csi(cp, ch) {
    if (cp >= 0x30 && cp <= 0x3f) {
      // parameter bytes: digits, ;, :, and one leading private marker
      if (this.paramText === '' && (cp === 0x3c || cp === 0x3d || cp === 0x3e || cp === 0x3f)) {
        this.privateMarker = ch;
      } else {
        this.paramText += ch;
      }
      return;
    }
    if (cp >= 0x20 && cp <= 0x2f) {
      this.intermediates += ch;
      return;
    }
    if (cp >= 0x40 && cp <= 0x7e) {
      this._dispatchCsi(ch);
      this.state = GROUND;
      return;
    }
    // anything else inside a sequence — ignored
  }

  _csiParams() {
    if (this.paramText === '') return [];
    return this.paramText.split(';');
  }

  _num(raw, fallback) {
    if (raw === undefined || raw === '') return fallback;
    const value = Number(raw);
    if (!Number.isFinite(value) || value < 0) return fallback;
    return Math.floor(value);
  }

  _arg(params, index, fallback = 1) {
    const value = this._num(params[index], fallback);
    return value === 0 && fallback !== 0 ? fallback : value;
  }

  _dispatchCsi(final) {
    if (this.intermediates === '!' && final === 'p') {
      this._softReset();
      return;
    }
    if (this.intermediates !== '') return;

    const params = this._csiParams();
    const priv = this.privateMarker;

    if (priv === '?' && (final === 'h' || final === 'l')) {
      this._setPrivateModes(params, final === 'h');
      return;
    }
    if (priv !== '' && final !== 'c' && final !== 'n' && final !== 'r' && final !== 's') return;

    switch (final) {
      case '@':
        this._insertChars(this._arg(params, 0));
        break;
      case 'A':
        this._moveCursor(0, -this._arg(params, 0));
        break;
      case 'B':
      case 'e':
        this._moveCursor(0, this._arg(params, 0));
        break;
      case 'C':
      case 'a':
        this._moveCursor(this._arg(params, 0), 0);
        break;
      case 'D':
        this._moveCursor(-this._arg(params, 0), 0);
        break;
      case 'E':
        this._moveCursor(0, this._arg(params, 0));
        this.x = 0;
        break;
      case 'F':
        this._moveCursor(0, -this._arg(params, 0));
        this.x = 0;
        break;
      case 'G':
      case '`':
        this.x = clampInt(this._num(params[0], 1) - 1, 0, this.cols - 1);
        this.wrapPending = false;
        break;
      case 'H':
      case 'f':
        this._cup(this._num(params[0], 1) - 1, this._num(params[1], 1) - 1);
        break;
      case 'I':
        for (let i = 0; i < this._arg(params, 0); i += 1) this._tab();
        break;
      case 'J':
        this._eraseDisplay(this._num(params[0], 0));
        break;
      case 'K':
        this._eraseLine(this._num(params[0], 0));
        break;
      case 'L':
        this._insertLines(this._arg(params, 0));
        break;
      case 'M':
        this._deleteLines(this._arg(params, 0));
        break;
      case 'P':
        this._deleteChars(this._arg(params, 0));
        break;
      case 'S':
        this._scrollUp(this._arg(params, 0));
        break;
      case 'T':
        this._scrollDown(this._arg(params, 0));
        break;
      case 'X':
        this._eraseChars(this._arg(params, 0));
        break;
      case 'Z':
        this._backTab(this._arg(params, 0));
        break;
      case 'b':
        this._repeat(this._arg(params, 0));
        break;
      case 'c':
        if (priv === '>') this._respond('\x1b[>0;95;0c');
        else if (priv === '' || priv === '?') this._respond('\x1b[?6c');
        break;
      case 'd':
        this.y = clampInt(this._num(params[0], 1) - 1, 0, this.rows - 1);
        this.wrapPending = false;
        break;
      case 'g':
        if (this._num(params[0], 0) === 3) this.tabs.clear();
        else this.tabs.delete(this.x);
        break;
      case 'h':
        this._setAnsiModes(params, true);
        break;
      case 'l':
        this._setAnsiModes(params, false);
        break;
      case 'm':
        this._sgr(params);
        break;
      case 'n':
        if (this._num(params[0], 0) === 5) this._respond('\x1b[0n');
        else if (this._num(params[0], 0) === 6) {
          const row = this.originMode ? this.y - this.top + 1 : this.y + 1;
          this._respond(`\x1b[${row};${this.x + 1}R`);
        }
        break;
      case 'r':
        this._setRegion(params);
        break;
      case 's':
        this._saveCursor();
        break;
      case 'u':
        this._restoreCursor();
        break;
      case 't':
        break; // window ops — ignored
      default:
        break;
    }
  }

  _respond(text) {
    if (this.onResponse) this.onResponse(text);
  }

  _moveCursor(dx, dy) {
    this.wrapPending = false;
    const inRegion = this.y >= this.top && this.y <= this.bottom;
    if (dx !== 0) {
      const min = 0;
      const max = this.cols - 1;
      this.x = clampInt(this.x + dx, min, max);
    }
    if (dy !== 0) {
      const min = inRegion ? this.top : 0;
      const max = inRegion ? this.bottom : this.rows - 1;
      this.y = clampInt(this.y + dy, min, max);
    }
  }

  _cup(row, col) {
    this.wrapPending = false;
    if (this.originMode) {
      this.y = clampInt(this.top + row, this.top, this.bottom);
    } else {
      this.y = clampInt(row, 0, this.rows - 1);
    }
    this.x = clampInt(col, 0, this.cols - 1);
  }

  _setRegion(params) {
    const top = this._num(params[0], 1) - 1;
    const bottom = params.length > 1 ? this._num(params[1], this.rows) - 1 : this.rows - 1;
    if (top < 0 || bottom >= this.rows || top >= bottom) {
      this.top = 0;
      this.bottom = this.rows - 1;
    } else {
      this.top = top;
      this.bottom = bottom;
    }
    this._cup(0, 0);
  }

  _saveCursor() {
    const target = this.screen === this.alt ? this.savedAlt : this.saved;
    target.x = this.x;
    target.y = this.y;
    target.fg = this.fg;
    target.bg = this.bg;
    target.attrs = this.attrs;
    target.origin = this.originMode;
    target.wrap = this.wrapPending;
  }

  _restoreCursor() {
    const source = this.screen === this.alt ? this.savedAlt : this.saved;
    this.x = clampInt(source.x, 0, this.cols - 1);
    this.y = clampInt(source.y, 0, this.rows - 1);
    this.fg = source.fg;
    this.bg = source.bg;
    this.attrs = source.attrs;
    this.originMode = source.origin;
    this.wrapPending = source.wrap;
  }

  _fillCell() {
    return blankCell(this.bg);
  }

  _eraseDisplay(mode) {
    const fill = this._fillCell();
    if (mode === 0) {
      this._eraseInLine(0, fill);
      for (let y = this.y + 1; y < this.rows; y += 1) this.screen.lines[y] = blankLine(this.cols, this.bg);
    } else if (mode === 1) {
      this._eraseInLine(1, fill);
      for (let y = 0; y < this.y; y += 1) this.screen.lines[y] = blankLine(this.cols, this.bg);
    } else if (mode === 2) {
      for (let y = 0; y < this.rows; y += 1) this.screen.lines[y] = blankLine(this.cols, this.bg);
    } else if (mode === 3) {
      for (let y = 0; y < this.rows; y += 1) this.screen.lines[y] = blankLine(this.cols, this.bg);
      if (this.screen === this.main) this.scrollback = [];
    }
    this.wrapPending = false;
  }

  _eraseLine(mode) {
    this._eraseInLine(mode, this._fillCell());
    this.wrapPending = false;
  }

  _eraseInLine(mode, fill) {
    const line = this.screen.lines[this.y];
    const from = mode === 0 ? this.x : 0;
    const to = mode === 1 ? this.x : mode === 2 ? this.cols - 1 : this.cols - 1;
    for (let i = from; i <= to && i < this.cols; i += 1) {
      // Wipe both halves of a wide pair the range touches.
      if (line[i] && line[i].spacer && i > 0 && from <= i - 1) line[i - 1] = { ...fill };
      if (line[i] && line[i].c !== '' && line[i + 1] && line[i + 1].spacer && to >= i + 1) {
        line[i + 1] = { ...fill };
      }
      line[i] = { ...fill };
    }
  }

  _eraseChars(count) {
    const line = this.screen.lines[this.y];
    const fill = this._fillCell();
    const end = Math.min(this.cols - 1, this.x + count - 1);
    for (let i = this.x; i <= end; i += 1) line[i] = { ...fill };
    this.wrapPending = false;
  }

  _insertChars(count) {
    const line = this.screen.lines[this.y];
    const n = Math.min(count, this.cols - this.x);
    for (let i = this.cols - 1; i >= this.x + n; i -= 1) line[i] = line[i - n];
    for (let i = this.x; i < this.x + n; i += 1) line[i] = this._fillCell();
    this.wrapPending = false;
  }

  _deleteChars(count) {
    const line = this.screen.lines[this.y];
    const n = Math.min(count, this.cols - this.x);
    for (let i = this.x; i < this.cols - n; i += 1) line[i] = line[i + n];
    for (let i = this.cols - n; i < this.cols; i += 1) line[i] = this._fillCell();
    this.wrapPending = false;
  }

  _insertLines(count) {
    if (this.y < this.top || this.y > this.bottom) return;
    const screen = this.screen;
    for (let n = 0; n < count; n += 1) {
      screen.lines.splice(this.bottom, 1);
      screen.lines.splice(this.y, 0, blankLine(this.cols, this.bg));
    }
    this.x = 0;
    this.wrapPending = false;
  }

  _deleteLines(count) {
    if (this.y < this.top || this.y > this.bottom) return;
    const screen = this.screen;
    for (let n = 0; n < count; n += 1) {
      screen.lines.splice(this.y, 1);
      screen.lines.splice(this.bottom, 0, blankLine(this.cols, this.bg));
    }
    this.x = 0;
    this.wrapPending = false;
  }

  _repeat(count) {
    const cp = this.lastPrinted.codePointAt(0);
    for (let i = 0; i < count; i += 1) this._print(cp, this.lastPrinted);
  }

  _backTab(count) {
    for (let n = 0; n < count; n += 1) {
      this.wrapPending = false;
      let prev = 0;
      for (let i = this.x - 1; i > 0; i -= 1) {
        if (this.tabs.has(i)) {
          prev = i;
          break;
        }
      }
      this.x = prev;
    }
  }

  _setAnsiModes(params, enable) {
    for (const raw of params) {
      switch (this._num(raw, -1)) {
        case 4: // insert/replace
          this.modes.insert = enable;
          break;
        default:
          break;
      }
    }
  }

  _setPrivateModes(params, enable) {
    for (const raw of params) {
      switch (this._num(raw, -1)) {
        case 1: // DECCKM
          this.modes.applicationCursor = enable;
          break;
        case 6: // DECOM
          this.originMode = enable;
          this._cup(0, 0);
          break;
        case 7: // DECAWM
          this.modes.autoWrap = enable;
          break;
        case 25:
          this.modes.cursorVisible = enable;
          break;
        case 47:
        case 1047:
          this._switchAlt(enable, { clearOnLeave: raw === '1047' });
          break;
        case 1048:
          if (enable) this._saveCursor();
          else this._restoreCursor();
          break;
        case 1049:
          if (enable) {
            this._saveCursor();
            this._switchAlt(true, { clear: true });
          } else {
            this._switchAlt(false, { clear: true });
            this._restoreCursor();
          }
          break;
        case 2004:
          this.modes.bracketedPaste = enable;
          break;
        case 2026: // Synchronized Output Mode (DECSET 2026)
          this.modes.syncOutput = enable;
          if (!enable && this._syncTimer) {
            clearTimeout(this._syncTimer);
            this._syncTimer = null;
          }
          break;
        case 1000:
        case 1002:
        case 1003:
          if (enable) this.modes.mouseTracking = Number(raw);
          else if (this.modes.mouseTracking === Number(raw)) this.modes.mouseTracking = 0;
          break;
        case 1006:
          this.modes.mouseSgr = enable;
          break;
        default:
          break;
      }
    }
  }

  _switchAlt(enable, { clear = false, clearOnLeave = false } = {}) {
    const target = enable ? this.alt : this.main;
    if (!enable && clearOnLeave) {
      for (let y = 0; y < this.rows; y += 1) this.alt.lines[y] = blankLine(this.cols, null);
    }
    this.screen = target;
    if (enable && clear) {
      for (let y = 0; y < this.rows; y += 1) this.alt.lines[y] = blankLine(this.cols, null);
      this.x = 0;
      this.y = 0;
    }
    this.wrapPending = false;
  }

  _sgr(params) {
    // ncurses (including nano) uses CSI m for sgr0. An omitted parameter is
    // zero: reset inverse, colours and other attributes before the next cell.
    if (params.length === 0) {
      this._applySgrCode(0, []);
      return;
    }
    let i = 0;
    while (i < params.length) {
      const parts = params[i].split(':');
      const code = this._num(parts[0], 0);

      if (code === 38 || code === 48) {
        let color = null;
        let consumed = 0;
        if (parts.length > 1) {
          color = this._extendedColor(parts.slice(1));
        } else if (params[i + 1] === '5') {
          color = this._num(params[i + 2], 0);
          consumed = 2;
        } else if (params[i + 1] === '2') {
          color = {
            r: this._num(params[i + 2], 0),
            g: this._num(params[i + 3], 0),
            b: this._num(params[i + 4], 0),
          };
          consumed = 4;
        }
        if (color !== null) {
          if (code === 38) this.fg = color;
          else this.bg = color;
        }
        i += 1 + consumed;
        continue;
      }

      this._applySgrCode(code, parts);
      i += 1;
    }
  }

  _extendedColor(subs) {
    if (subs[0] === '5') return this._num(subs[1], 0);
    if (subs[0] === '2') {
      const rgb = subs.slice(-3);
      return {
        r: this._num(rgb[0], 0),
        g: this._num(rgb[1], 0),
        b: this._num(rgb[2], 0),
      };
    }
    return null;
  }

  _applySgrCode(code, parts) {
    switch (code) {
      case 0:
        this.fg = null;
        this.bg = null;
        this.attrs = 0;
        break;
      case 1:
        this.attrs |= A_BOLD;
        break;
      case 2:
        this.attrs |= A_DIM;
        break;
      case 3:
        this.attrs |= A_ITALIC;
        break;
      case 4:
        if (parts.length <= 1 || this._num(parts[1], 1) !== 0) this.attrs |= A_UNDERLINE;
        break;
      case 7:
        this.attrs |= A_INVERSE;
        break;
      case 8:
        this.attrs |= A_HIDDEN;
        break;
      case 9:
        this.attrs |= A_STRIKE;
        break;
      case 21:
      case 22:
        this.attrs &= ~(A_BOLD | A_DIM);
        break;
      case 23:
        this.attrs &= ~A_ITALIC;
        break;
      case 24:
        this.attrs &= ~A_UNDERLINE;
        break;
      case 27:
        this.attrs &= ~A_INVERSE;
        break;
      case 28:
        this.attrs &= ~A_HIDDEN;
        break;
      case 29:
        this.attrs &= ~A_STRIKE;
        break;
      case 39:
        this.fg = null;
        break;
      case 49:
        this.bg = null;
        break;
      default:
        if (code >= 30 && code <= 37) this.fg = code - 30;
        else if (code >= 40 && code <= 47) this.bg = code - 40;
        else if (code >= 90 && code <= 97) this.fg = code - 90 + 8;
        else if (code >= 100 && code <= 107) this.bg = code - 100 + 8;
        break;
    }
  }

  _softReset() {
    this.fg = null;
    this.bg = null;
    this.attrs = 0;
    this.hyperlink = null;
    this.originMode = false;
    this.modes.cursorVisible = true;
    this.modes.autoWrap = true;
    this.modes.insert = false;
    this.top = 0;
    this.bottom = this.rows - 1;
    this.x = 0;
    this.y = 0;
    this.wrapPending = false;
  }

  _fullReset() {
    this.fg = null;
    this.bg = null;
    this.attrs = 0;
    this.hyperlink = null;
    this.top = 0;
    this.bottom = this.rows - 1;
    this.originMode = false;
    this.wrapPending = false;
    this.x = 0;
    this.y = 0;
    this.modes.cursorVisible = true;
    this.modes.applicationCursor = false;
    this.modes.autoWrap = true;
    this.modes.bracketedPaste = false;
    this.modes.insert = false;
    this.modes.mouseTracking = 0;
    this.modes.mouseSgr = false;
    this.charsets = ['B', 'B', 'B', 'B'];
    this.charset = 0;
    this.charsetSlot = null;
    this.tabs = new Set();
    for (let i = 8; i < this.cols; i += 8) this.tabs.add(i);
    this.screen = this.main;
    for (let y = 0; y < this.rows; y += 1) {
      this.main.lines[y] = blankLine(this.cols, null);
      this.alt.lines[y] = blankLine(this.cols, null);
    }
    this.saved = this._savedState();
    this.savedAlt = this._savedState();
    this.state = GROUND;
  }

  // --- resize ----------------------------------------------------------------

  resize(cols, rows) {
    const newCols = Math.max(2, Math.floor(cols));
    const newRows = Math.max(2, Math.floor(rows));
    if (newCols === this.cols && newRows === this.rows) return;

    const shrinkRows = newRows < this.rows;
    const growRows = newRows > this.rows;
    const hadFullRegion = this.top === 0 && this.bottom === this.rows - 1;

    for (const screen of [this.main, this.alt]) {
      const isMain = screen === this.main;

      for (const line of screen.lines) {
        if (newCols < line.length) line.length = newCols;
        else while (line.length < newCols) line.push(blankCell(null));
      }

      if (shrinkRows) {
        const saved = isMain ? this.saved : this.savedAlt;
        const cursorY = screen === this.screen ? this.y : saved.y;
        // Remove spare rows below the cursor first. Only scroll the top when
        // necessary to keep the cursor visible, and adjust the active cursor once.
        const dropTop = Math.max(0, cursorY - newRows + 1);
        const removed = screen.lines.splice(0, dropTop);
        screen.lines.length = newRows;
        if (isMain) {
          this.scrollback.push(...removed);
          if (this.scrollback.length > this.maxScrollback) {
            this.scrollback.splice(0, this.scrollback.length - this.maxScrollback);
          }
        }
        saved.y = Math.max(0, saved.y - dropTop);
        if (screen === this.screen) this.y = Math.max(0, this.y - dropTop);
      } else if (growRows) {
        while (screen.lines.length < newRows) screen.lines.push(blankLine(newCols, null));
      }
    }

    this.cols = newCols;
    this.rows = newRows;
    this.y = clampInt(this.y, 0, newRows - 1);
    this.x = clampInt(this.x, 0, newCols - 1);
    this.saved.x = clampInt(this.saved.x, 0, newCols - 1);
    this.saved.y = clampInt(this.saved.y, 0, newRows - 1);
    this.savedAlt.x = clampInt(this.savedAlt.x, 0, newCols - 1);
    this.savedAlt.y = clampInt(this.savedAlt.y, 0, newRows - 1);

    if (hadFullRegion) {
      this.top = 0;
      this.bottom = newRows - 1;
    } else {
      this.top = clampInt(this.top, 0, newRows - 2);
      this.bottom = clampInt(this.bottom, this.top + 1, newRows - 1);
    }

    const nextTabs = new Set();
    for (let i = 8; i < newCols; i += 8) nextTabs.add(i);
    this.tabs = nextTabs;

    this.wrapPending = false;
    this._changed();
  }

  // --- helpers for tests / renderer -----------------------------------------

  text(row) {
    const line = row === undefined ? null : (this.screen.lines[row] ?? null);
    const source = row === undefined ? this.screen.lines : [line];
    return source
      .map((cells) => cells.map((cell) => cell.c).join(''))
      .join('');
  }
}
