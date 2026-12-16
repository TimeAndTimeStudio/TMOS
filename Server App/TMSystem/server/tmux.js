// TMSystem — tmux Wrapper
// Date: 2026-11-16

import { execFile } from 'node:child_process';
import path from 'node:path';
import { AppError } from './errors.js';

function getSanitizedEnv(customShell) {
  return {
    PATH: process.env.PATH || '/usr/local/bin:/usr/bin:/bin',
    HOME: process.env.HOME || '/tmp',
    USER: process.env.USER || 'nobody',
    LOGNAME: process.env.LOGNAME || process.env.USER || 'nobody',
    LANG: process.env.LANG || 'C.UTF-8',
    LC_ALL: process.env.LC_ALL || 'C.UTF-8',
    SHELL: customShell || process.env.SHELL || '/bin/bash',
    TERM: 'xterm-256color',
  };
}

export class TmuxWrapper {
  constructor(config) {
    this.config = config;
    this.tmuxBin = config.tmuxBin || 'tmux';
    this.confPath = path.join(config.dataDir, 'tmux.conf');
  }

  exec(args, options = {}) {
    return new Promise((resolve, reject) => {
      const fullArgs = ['-L', 'tmsystem', '-f', this.confPath, ...args];
      const env = getSanitizedEnv(this.config.shellBin);

      execFile(
        this.tmuxBin,
        fullArgs,
        {
          env: { ...env, ...(options.env || {}) },
          timeout: 10000,
          maxBuffer: 2 * 1024 * 1024,
        },
        (err, stdout, stderr) => {
          if (err) {
            err.stdout = stdout;
            err.stderr = stderr;
            reject(err);
          } else {
            resolve({ stdout, stderr });
          }
        }
      );
    });
  }

  async isAvailable() {
    try {
      await new Promise((resolve, reject) => {
        execFile(this.tmuxBin, ['-V'], (err) => {
          if (err) reject(err);
          else resolve();
        });
      });
      return true;
    } catch {
      return false;
    }
  }

  assertValidId(id) {
    if (typeof id !== 'string' || !/^[0-9a-f]{8}$/.test(id)) {
      throw new AppError(400, 'INVALID_REQUEST', `Invalid startup session ID: '${id}'`);
    }
  }

  sessionName(id) {
    this.assertValidId(id);
    return `tm-st-${id}`;
  }

  async hasSession(id) {
    const sName = this.sessionName(id);
    try {
      await this.exec(['has-session', '-t', sName]);
      return true;
    } catch {
      return false;
    }
  }

  async listSessions() {
    try {
      const { stdout } = await this.exec([
        'list-sessions',
        '-F',
        '#{session_name}\t#{@tm_name}\t#{@tm_startup}',
      ]);

      const results = [];
      const lines = stdout.trim().split('\n');

      for (const line of lines) {
        if (!line.trim()) continue;
        const [sessionName, tmName, tmStartup] = line.split('\t');
        if (/^tm-st-[0-9a-f]{8}$/.test(sessionName)) {
          results.push({
            session: sessionName,
            id: sessionName.slice(6),
            name: tmName || '',
            startupId: tmStartup || '',
          });
        }
      }

      return results;
    } catch {
      // Exit code 1 or "no server running" returns empty list
      return [];
    }
  }

  async newSession(id, name, absCwd, command) {
    const sName = this.sessionName(id);
    const shell = this.config.shellBin || '/bin/bash';

    // 1. Create session
    try {
      await this.exec(['new-session', '-d', '-s', sName, '-x', '120', '-y', '30', '-c', absCwd, shell]);
    } catch (err) {
      throw new AppError(500, 'TMUX_FAILED', `Failed to create tmux session: ${err.message}`);
    }

    // 2-5: Tag session and send keys
    try {
      await this.exec(['set-option', '-t', sName, '@tm_name', name]);
      await this.exec(['set-option', '-t', sName, '@tm_startup', id]);
      await this.exec(['send-keys', '-t', sName, '-l', '--', command]);
      await this.exec(['send-keys', '-t', sName, 'Enter']);
    } catch (err) {
      // On failure, kill created session
      await this.exec(['kill-session', '-t', sName]).catch(() => {});
      throw new AppError(500, 'TMUX_FAILED', `Failed to initialize tmux session: ${err.message}`);
    }
  }

  async capturePane(id) {
    const sName = this.sessionName(id);
    try {
      const { stdout } = await this.exec(['capture-pane', '-p', '-t', sName, '-S', '-200']);
      return stdout;
    } catch (err) {
      throw new AppError(500, 'TMUX_FAILED', `Failed to capture pane: ${err.message}`);
    }
  }

  async killSession(id) {
    const sName = this.sessionName(id);
    try {
      await this.exec(['kill-session', '-t', sName]);
      return true;
    } catch (err) {
      throw new AppError(500, 'TMUX_FAILED', `Failed to kill session: ${err.message}`);
    }
  }
}
