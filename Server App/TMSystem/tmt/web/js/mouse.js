// Encode xterm-compatible mouse button and motion reports for TUI programs.
// Coordinates are one-based terminal cells.

function modifiers({ shiftKey = false, altKey = false, ctrlKey = false } = {}) {
  return (shiftKey ? 4 : 0) + (altKey ? 8 : 0) + (ctrlKey ? 16 : 0);
}

function legacyReport(code, x, y) {
  if (x > 223 || y > 223) return '';
  return `\x1b[M${String.fromCharCode(32 + code, 32 + x, 32 + y)}`;
}

export function encodeMouseButton(button, pressed, x, y, options = {}) {
  if (![0, 1, 2].includes(button) || x < 1 || y < 1) return '';

  if (options.sgr) {
    return `\x1b[<${button + modifiers(options)};${x};${y}${pressed ? 'M' : 'm'}`;
  }
  const code = (pressed ? button : 3) + modifiers(options);
  return legacyReport(code, x, y);
}

export function encodeMouseMotion(button, x, y, options = {}) {
  if ((button !== null && ![0, 1, 2].includes(button)) || x < 1 || y < 1) return '';
  const code = 32 + (button ?? 3) + modifiers(options);

  if (options.sgr) {
    return `\x1b[<${code};${x};${y}M`;
  }
  return legacyReport(code, x, y);
}
