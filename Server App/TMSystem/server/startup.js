// TMSystem — Startup Commands Store & Execution
// Date: 2026-11-16

import crypto from 'node:crypto';
import fs from 'node:fs/promises';
import path from 'node:path';
import { AppError } from './errors.js';
import { resolveSafe } from './files.js';

export class StartupManager {
  constructor(config, tmux) {
    this.config = config;
    this.tmux = tmux;
    this.storePath = path.join(config.dataDir, 'startup.json');
    this.mutex = Promise.resolve();
  }

  async withLock(fn) {
    const next = this.mutex.then(fn, fn);
    this.mutex = next.catch(() => {});
    return next;
  }

  async readStore() {
    try {
      const raw = await fs.readFile(this.storePath, 'utf8');
      const data = JSON.parse(raw);
      if (data && Array.isArray(data.entries)) {
        return data;
      }
    } catch (err) {
      if (err.code !== 'ENOENT') {
        console.warn('[TMSystem:Warn] Error reading startup.json, creating new store:', err.message);
      }
    }
    return { version: 1, entries: [] };
  }

  async writeStore(data) {
    const tmpPath = `${this.storePath}.${crypto.randomBytes(6).toString('hex')}.tmp`;
    const payload = JSON.stringify(data, null, 2) + '\n';
    await fs.writeFile(tmpPath, payload, { mode: 0o600 });
    await fs.rename(tmpPath, this.storePath);
  }

  async validateCwd(cwd) {
    if (!cwd) return this.config.filesRoot;

    if (path.isAbsolute(cwd)) {
      try {
        const st = await fs.stat(cwd);
        if (!st.isDirectory()) {
          throw new AppError(400, 'NOT_A_DIRECTORY', `Cwd '${cwd}' is not a directory`);
        }
        return cwd;
      } catch (err) {
        if (err instanceof AppError) throw err;
        throw new AppError(400, 'INVALID_PATH', `Cwd '${cwd}' does not exist`);
      }
    }

    const { absPath } = await resolveSafe(this.config.filesRoot, cwd);
    try {
      const st = await fs.stat(absPath);
      if (!st.isDirectory()) {
        throw new AppError(400, 'NOT_A_DIRECTORY', `Cwd '${cwd}' is not a directory`);
      }
      return absPath;
    } catch (err) {
      if (err instanceof AppError) throw err;
      throw new AppError(400, 'INVALID_PATH', `Cwd '${cwd}' does not exist`);
    }
  }

  validateEntryInput(input) {
    const { name, command, cwd } = input;

    if (typeof name !== 'string' || name.length === 0 || name.length > 40) {
      throw new AppError(400, 'INVALID_NAME', 'Name must be between 1 and 40 characters');
    }
    if (/[\x00-\x1F]/.test(name)) {
      throw new AppError(400, 'INVALID_NAME', 'Name cannot contain control characters');
    }

    if (typeof command !== 'string' || command.length === 0 || command.length > 2000) {
      throw new AppError(400, 'INVALID_COMMAND', 'Command must be between 1 and 2000 characters');
    }
    if (/[\r\n\x00]/.test(command)) {
      throw new AppError(400, 'INVALID_COMMAND', 'Command must be a single line without newlines or NUL bytes');
    }

    if (cwd && typeof cwd !== 'string') {
      throw new AppError(400, 'INVALID_PATH', 'Cwd must be a string');
    }
  }

  async listEntries() {
    return this.withLock(async () => {
      const store = await this.readStore();
      const tmuxSessions = await this.tmux.listSessions();
      const activeIds = new Set(tmuxSessions.map(s => s.id));

      const entries = store.entries.map((e) => {
        const running = activeIds.has(e.id);
        const session = `tm-st-${e.id}`;
        return {
          ...e,
          running,
          session,
          attachCommand: `tmux -L tmsystem attach -t ${session}`,
        };
      });

      return { entries };
    });
  }

  async addEntry(input, audit = null, ip = '') {
    this.validateEntryInput(input);
    await this.validateCwd(input.cwd);

    return this.withLock(async () => {
      const store = await this.readStore();
      if (store.entries.length >= this.config.maxStartup) {
        throw new AppError(409, 'TOO_MANY_ENTRIES', `Maximum startup entries (${this.config.maxStartup}) reached`);
      }

      const id = crypto.randomBytes(4).toString('hex');
      const entry = {
        id,
        name: input.name.trim(),
        cwd: input.cwd ? input.cwd.trim() : '',
        command: input.command.trim(),
        enabled: true,
        createdAt: new Date().toISOString(),
      };

      store.entries.push(entry);
      await this.writeStore(store);

      if (audit) {
        audit.log({
          ip,
          action: 'startup_add',
          target: id,
          result: 'ok',
          extra: { name: entry.name },
        });
      }

      return {
        entry: {
          ...entry,
          running: false,
          session: `tm-st-${id}`,
          attachCommand: `tmux -L tmsystem attach -t tm-st-${id}`,
        },
      };
    });
  }

  async updateEntry(id, patch, audit = null, ip = '') {
    return this.withLock(async () => {
      const store = await this.readStore();
      const entry = store.entries.find(e => e.id === id);
      if (!entry) {
        throw new AppError(404, 'ENTRY_NOT_FOUND', `Startup entry '${id}' not found`);
      }

      if (typeof patch.enabled === 'boolean') {
        entry.enabled = patch.enabled;
      }

      await this.writeStore(store);

      if (audit) {
        audit.log({
          ip,
          action: 'startup_update',
          target: id,
          result: 'ok',
          extra: { enabled: entry.enabled },
        });
      }

      const running = await this.tmux.hasSession(id);
      return {
        entry: {
          ...entry,
          running,
          session: `tm-st-${id}`,
          attachCommand: `tmux -L tmsystem attach -t tm-st-${id}`,
        },
      };
    });
  }

  async deleteEntry(id, audit = null, ip = '') {
    return this.withLock(async () => {
      const store = await this.readStore();
      const idx = store.entries.findIndex(e => e.id === id);
      if (idx === -1) {
        throw new AppError(404, 'ENTRY_NOT_FOUND', `Startup entry '${id}' not found`);
      }

      store.entries.splice(idx, 1);
      await this.writeStore(store);

      if (audit) {
        audit.log({
          ip,
          action: 'startup_remove',
          target: id,
          result: 'ok',
        });
      }

      return { deleted: true };
    });
  }

  async runEntry(id, audit = null, ip = '') {
    if (!await this.tmux.isAvailable()) {
      throw new AppError(503, 'TMUX_NOT_AVAILABLE', 'tmux is not available on this server');
    }

    return this.withLock(async () => {
      const store = await this.readStore();
      const entry = store.entries.find(e => e.id === id);
      if (!entry) {
        throw new AppError(404, 'ENTRY_NOT_FOUND', `Startup entry '${id}' not found`);
      }

      if (await this.tmux.hasSession(id)) {
        throw new AppError(409, 'ALREADY_RUNNING', `Session for '${entry.name}' is already running`);
      }

      const absCwd = await this.validateCwd(entry.cwd);
      await this.tmux.newSession(id, entry.name, absCwd, entry.command);

      if (audit) {
        audit.log({
          ip,
          action: 'startup_run',
          target: id,
          result: 'ok',
        });
      }

      return {
        entry: {
          ...entry,
          running: true,
          session: `tm-st-${id}`,
          attachCommand: `tmux -L tmsystem attach -t tm-st-${id}`,
        },
      };
    });
  }

  async stopEntry(id, audit = null, ip = '') {
    if (!await this.tmux.isAvailable()) {
      throw new AppError(503, 'TMUX_NOT_AVAILABLE', 'tmux is not available on this server');
    }

    return this.withLock(async () => {
      const store = await this.readStore();
      const entry = store.entries.find(e => e.id === id);
      if (!entry) {
        throw new AppError(404, 'ENTRY_NOT_FOUND', `Startup entry '${id}' not found`);
      }

      if (!await this.tmux.hasSession(id)) {
        throw new AppError(409, 'NOT_RUNNING', `Session for '${entry.name}' is not running`);
      }

      await this.tmux.killSession(id);

      if (audit) {
        audit.log({
          ip,
          action: 'startup_stop',
          target: id,
          result: 'ok',
        });
      }

      return { stopped: true };
    });
  }

  async getOutput(id) {
    if (!await this.tmux.isAvailable()) {
      throw new AppError(503, 'TMUX_NOT_AVAILABLE', 'tmux is not available on this server');
    }

    const store = await this.readStore();
    const entry = store.entries.find(e => e.id === id);
    if (!entry) {
      throw new AppError(404, 'ENTRY_NOT_FOUND', `Startup entry '${id}' not found`);
    }

    if (!await this.tmux.hasSession(id)) {
      throw new AppError(409, 'NOT_RUNNING', `Session for '${entry.name}' is not running`);
    }

    const text = await this.tmux.capturePane(id);
    return {
      running: true,
      text,
    };
  }

  async runStartupEntries(audit = null) {
    if (!await this.tmux.isAvailable()) {
      console.warn('[TMSystem:Warn] tmux is not available; skipping boot startup entries.');
      return;
    }

    const store = await this.readStore();
    for (const entry of store.entries) {
      if (!entry.enabled) continue;

      try {
        if (await this.tmux.hasSession(entry.id)) {
          continue; // Idempotent boot run
        }

        const absCwd = await this.validateCwd(entry.cwd);
        await this.tmux.newSession(entry.id, entry.name, absCwd, entry.command);

        if (audit) {
          audit.log({
            ip: '127.0.0.1',
            action: 'startup_boot_run',
            target: entry.id,
            result: 'ok',
            extra: { name: entry.name },
          });
        }
      } catch (err) {
        console.error(`[TMSystem:StartupError] Failed to run startup entry '${entry.name}' (${entry.id}):`, err.message);
        if (audit) {
          audit.log({
            ip: '127.0.0.1',
            action: 'startup_boot_run',
            target: entry.id,
            result: 'failed',
            extra: { name: entry.name, error: err.message },
          });
        }
      }
    }
  }
}
