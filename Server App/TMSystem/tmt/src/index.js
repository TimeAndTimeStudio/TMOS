#!/usr/bin/env node
// Owner: Time And Time Studio
// Date: 2026-10-15 15:40 +0700

import process from 'node:process';
import { readFile } from 'node:fs/promises';
import { loadConfig } from './core/config.js';
import { createLogger } from './core/logger.js';
import { ensureDir } from './core/filesystem.js';
import { assertLinuxPlatform } from './core/platform.js';
import { createApiRouter } from './server/routes.js';
import { createTmtServer } from './server/server.js';
import { createTerminalManager } from './terminal/manager.js';
import { probePty } from './terminal/pty.js';

const SHUTDOWN_TIMEOUT_MS = 10000;
const KNOWN_FLAGS = new Set(['-h', '--help', '-v', '--version']);

async function packageVersion() {
  try {
    const raw = await readFile(new URL('../APP_VERSION', import.meta.url), 'utf8');
    return raw.trim() || '0.0.0';
  } catch {
    return '0.0.0';
  }
}

async function printHelp() {
  const version = await packageVersion();
  process.stdout.write(
    [
      `tmt ${version} — TMT, Time Mini Terminal`,
      '',
      'Usage:',
      '  tmt                Start the terminal server (open the printed URL in a browser or the TMT app)',
      '  tmt --help, -h     Show this help',
      '  tmt --version, -v  Print the installed version',
      '',
      'Environment:',
      '  TMT_HOST           Bind host (default 127.0.0.1)',
      '  TMT_PORT           Bind port (default 8655)',
      '  TMT_LOG_LEVEL      debug | info | warn | error | silent (default warn)',
      '  TMT_DATA_DIR       Data directory (default ~/.tmt)',
      '  TMT_SHELL          Shell for new terminals (default $SHELL, then /bin/bash)',
      '  TMT_BACKEND        auto | pty (default auto; pty builds a C helper on first run)',
      '  TMT_TERM           TERM inside terminals (default xterm-256color)',
      '',
      'Requirements: Linux, Node.js >= 18.17, a C compiler (cc) for full PTY terminals',
      '',
    ].join('\n')
  );
}

async function main() {
  const args = process.argv.slice(2);
  if (args.includes('-h') || args.includes('--help')) {
    await printHelp();
    return;
  }
  if (args.includes('-v') || args.includes('--version')) {
    process.stdout.write(`${await packageVersion()}\n`);
    return;
  }
  const unknown = args.filter((arg) => !KNOWN_FLAGS.has(arg));
  if (unknown.length > 0) {
    process.stderr.write(`tmt: unknown option \`${unknown[0]}\`\nTry \`tmt --help\` for usage.\n`);
    process.exitCode = 1;
    return;
  }

  assertLinuxPlatform();
  const config = loadConfig();
  await ensureDir(config.paths.logsDir);

  const logger = createLogger({
    level: config.log.level,
    file: config.log.file,
    context: { app: 'tmt' },
  });

  const probe = probePty({ source: config.paths.ptyHelperSource, bin: config.paths.ptyHelperBin });

  logger.info('starting', {
    version: config.version,
    node: process.version,
    dataDir: config.paths.dataDir,
    pty: probe.available ? 'available' : probe.reason,
  });
  if (!probe.available) {
    logger.warn('a PTY is not available — terminal sessions cannot start', { reason: probe.reason });
  }

  const manager = createTerminalManager({ config, logger, probe });
  const startedAt = Date.now();
  const router = createApiRouter({ config, logger, manager, startedAt, probe });
  const server = createTmtServer({ config, logger, router });

  let shuttingDown = false;
  const shutdown = async (reason, exitCode = 0) => {
    if (shuttingDown) return;
    shuttingDown = true;
    logger.info('shutting down', { reason });

    const timer = setTimeout(() => {
      logger.warn('shutdown timed out, forcing exit');
      process.exit(exitCode || 1);
    }, SHUTDOWN_TIMEOUT_MS);
    timer.unref();

    await manager.shutdown();
    if (typeof server.closeIdleConnections === 'function') server.closeIdleConnections();
    server.close(() => {
      logger.info('stopped');
      process.exit(exitCode);
    });
  };

  server.on('error', (err) => {
    logger.error('server error', { err });
    if (err.code === 'EADDRINUSE') {
      logger.error('port already in use', { host: config.server.host, port: config.server.port });
    }
    process.exitCode = 1;
    shutdown('server-error', 1);
  });

  // A launcher-owned server outlives individual windows. Stop only after all
  // terminal sessions have gone, allowing time for another window to open.
  if (process.env.TMT_MANAGED_SERVER === '1') {
    let emptySince = Date.now();
    server.on('request', () => { emptySince = Date.now(); });
    const idleCheck = setInterval(() => {
      if (manager.list().length) emptySince = Date.now();
      else if (Date.now() - emptySince >= 30000) shutdown('no-terminal-windows');
    }, 2000);
    idleCheck.unref();
  }

  server.listen(config.server.port, config.server.host, () => {
    const address = server.address();
    const port = typeof address === 'object' && address ? address.port : config.server.port;
    const url = `http://${config.server.host}:${port}`;
    logger.info('terminal ready', { url });
    process.stdout.write(`\n  TMT — Time Mini Terminal\n  ${url}\n\n`);
  });

  process.on('SIGINT', () => shutdown('SIGINT'));
  process.on('SIGTERM', () => shutdown('SIGTERM'));
  process.on('uncaughtException', (err) => {
    logger.error('uncaught exception', { err });
    shutdown('uncaughtException', 1);
  });
  process.on('unhandledRejection', (reason) => {
    logger.error('unhandled rejection', { err: reason instanceof Error ? reason : new Error(String(reason)) });
  });
}

main().catch((err) => {
  const message = err instanceof Error ? err.message : String(err);
  process.stderr.write(`TMT failed to start: ${message}\n`);
  if (err instanceof Error && err.stack) process.stderr.write(`${err.stack}\n`);
  process.exit(1);
});
