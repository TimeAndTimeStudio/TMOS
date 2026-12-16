// Keyboard behavior shared by TMT's key handler and tests.
// xterm-256color advertises khome/kend as SS3 Home/End sequences.
export function homeEndSequence(key) {
  if (key === 'Home') return '\x1bOH';
  if (key === 'End') return '\x1bOF';
  return null;
}
