// TMSystem — Server Boot & Process Lifecycle
// Date: 2026-11-16

import http from 'node:http';
import fs from 'node:fs/promises';
import path from 'node:path';
import { execFile } from 'node:child_process';
import { loadConfig } from './config.js';
import { createApp } from './app.js';
import { ensureTmt } from './tmt.js';

function checkNodeVersion() {
  const versionParts = process.versions.node.split('.').map(Number);
  if (versionParts[0] < 20) {
    console.error(`TMSystem requires Node.js 20 LTS or newer (current: ${process.version})`);
    process.exit(1);
  }
}

async function checkTmux(tmuxBin) {
  return new Promise((resolve) => {
    execFile(tmuxBin, ['-V'], (err) => {
      resolve(!err);
    });
  });
}

async function prepareDirectories(config) {
  await fs.mkdir(config.dataDir, { recursive: true });
  await fs.mkdir(config.filesRoot, { recursive: true });

  // Clean stale staging folder on boot
  const stagingDir = path.join(config.filesRoot, '.tmsystem-tmp');
  try {
    await fs.rm(stagingDir, { recursive: true, force: true });
  } catch (err) {
    console.warn('[TMSystem:Warn] Failed to clean stale staging directory:', err.message);
  }

  // Ensure data/tmux.conf exists
  const tmuxConfPath = path.join(config.dataDir, 'tmux.conf');
  try {
    await fs.access(tmuxConfPath);
  } catch {
    const defaultTmuxConf = [
      'set -g mouse on',
      'set -g history-limit 10000',
      'set -g status off',
      'set -sg escape-time 10',
      'set -g default-terminal "xterm-256color"',
      '',
    ].join('\n');
    await fs.writeFile(tmuxConfPath, defaultTmuxConf, { mode: 0o600 });
  }
}

export async function startServer(customConfig = null, options = {}) {
  checkNodeVersion();
  const config = customConfig || loadConfig();

  if (config.allowRemote) {
    console.warn(`
========================================================================
[TMSystem:SECURITY WARNING]
ALLOW_REMOTE=1 is enabled on ${config.host}:${config.port}.
TMSystem has NO AUTHENTICATION. Anyone who reaches this port has full
access to browse/delete files, configure boot commands, and access an
interactive shell on this server. Restrict access at the network level!
========================================================================
`);
  }

  await prepareDirectories(config);
  const tmuxAvailable = await checkTmux(config.tmuxBin);
  if (!tmuxAvailable) {
    console.warn('[TMSystem:Warn] tmux is not available on this system. Startup commands will be disabled.');
  }

  const { handler, context } = createApp(config, { tmuxAvailable });

  const server = http.createServer(handler);
  server.headersTimeout = 60000;
  server.requestTimeout = 30 * 60 * 1000;

  return new Promise((resolve, reject) => {
    server.on('error', reject);
    server.listen(config.port, config.host, () => {
      console.log(`TMSystem listening on http://${config.host}:${config.port}`);

      if (process.platform === 'linux' && !options.skipBackgroundBoot) {
        ensureTmt(config, { forceFresh: true }).catch((err) => {
          console.warn('[TMSystem:Warn] TMT backend did not start automatically:', err.message);
        });
      }
      if (context.startupManager && !options.skipBackgroundBoot) {
        context.startupManager.runStartupEntries(context.audit).catch((err) => {
          console.error('[TMSystem:Error] Error running boot startup entries:', err.message);
        });
      }

      resolve({ server, config, context });
    });
  });
}

// When run directly as entry point
const isDirectEntry = process.argv[1] && path.resolve(process.argv[1]) === path.resolve(new URL(import.meta.url).pathname);
if (isDirectEntry) {
  startServer().then(({ server }) => {
    const shutdown = () => {
      console.log('\n[TMSystem] Shutting down HTTP server (tmux and terminal sessions preserved)...');
      server.close(() => {
        process.exit(0);
      });
    };
    process.on('SIGINT', shutdown);
    process.on('SIGTERM', shutdown);
  }).catch((err) => {
    console.error('[TMSystem:Fatal]', err.message);
    process.exit(1);
  });
}
