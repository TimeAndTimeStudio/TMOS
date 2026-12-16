export function renameSelectionEnd(entry) {
  if (!entry || entry.isDir) return entry?.name?.length ?? 0;
  const name = String(entry.name ?? '');
  const dot = name.lastIndexOf('.');
  // Keep the final dot and extension out of the initial selection. A leading
  // dot alone (for example .gitignore) is part of the name, not an extension.
  return dot > 0 ? dot : name.length;
}

export class RenameHistory {
  #actions = [];
  #cursor = 0;
  #rename;

  constructor(rename) {
    this.#rename = rename;
  }

  get canUndo() { return this.#cursor > 0; }
  get canRedo() { return this.#cursor < this.#actions.length; }

  record(from, to) {
    if (from === to) return;
    this.#actions.splice(this.#cursor);
    this.#actions.push({ from, to });
    this.#cursor = this.#actions.length;
  }

  async undo() {
    if (!this.canUndo) return false;
    const action = this.#actions[this.#cursor - 1];
    await this.#rename(action.to, action.from);
    this.#cursor--;
    return true;
  }

  async redo() {
    if (!this.canRedo) return false;
    const action = this.#actions[this.#cursor];
    await this.#rename(action.from, action.to);
    this.#cursor++;
    return true;
  }
}
