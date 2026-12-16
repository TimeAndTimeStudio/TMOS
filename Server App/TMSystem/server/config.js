// TMSystem — Configuration
// Date: 2026-11-16

import path from 'node:path';
import os from 'node:os';
import fs from 'node:fs';

function isLoopback(host) {
  if (!host) return false;
  const h = host.toLowerCase().trim();
  return h === '127.0.0.1' || h === 'localhost' || h === '::1' || h === '[::1]';
}

export function loadConfig(env = process.env) {
  const port = parseInt(env.PORT || '8005', 10);
  if (isNaN(port) || port < 0 || port > 65535) {
    throw new Error(`Invalid PORT: ${env.PORT}`);
  }

  const host = (env.HOST || '127.0.0.1').trim();
  const allowRemote = env.ALLOW_REMOTE === '1';

  if (!isLoopback(host) && !allowRemote) {
    throw new Error(
      `Refusing to bind non-loopback host '${host}' without ALLOW_REMOTE=1.\n` +
      `TMSystem has no authentication; exposing it requires explicit opt-in.`
    );
  }

  const tmtUrlRaw = (env.TMT_URL || 'http://127.0.0.1:8656').trim();
  let tmtUrl;
  try {
    tmtUrl = new URL(tmtUrlRaw);
  } catch (err) {
    throw new Error(`Invalid TMT_URL: '${tmtUrlRaw}' (${err.message})`);
  }

  if (tmtUrl.protocol !== 'http:' && tmtUrl.protocol !== 'https:') {
    throw new Error(`Invalid TMT_URL scheme: '${tmtUrl.protocol}'. Only http: and https: are allowed.`);
  }

  if (!isLoopback(tmtUrl.hostname) && !allowRemote) {
    throw new Error(
      `Refusing non-loopback TMT_URL '${tmtUrlRaw}' without ALLOW_REMOTE=1.`
    );
  }

  const allowedHostsRaw = (env.ALLOWED_HOSTS || '').split(/[\s,]+/).map(h => h.trim()).filter(Boolean);

  const dataDir = path.resolve(env.DATA_DIR || './data');
  const filesRoot = path.resolve(env.FILES_ROOT || '/');

  const maxFileMb = parseInt(env.MAX_FILE_MB || '500', 10);
  const maxTotalMb = parseInt(env.MAX_TOTAL_MB || '2000', 10);
  const maxFiles = parseInt(env.MAX_FILES || '5000', 10);
  const maxStartup = parseInt(env.MAX_STARTUP || '50', 10);
  const uploadTtlMin = parseInt(env.UPLOAD_TTL_MIN || '60', 10);

  let systemHostName = os.hostname();
  try {
    const raw = fs.readFileSync('/etc/hostname', 'utf8').trim();
    if (raw && raw !== 'sandbox') systemHostName = raw;
  } catch {}
  if (systemHostName === 'sandbox') systemHostName = env.HOSTNAME || 'tmos';
  if (systemHostName === 'sandbox') systemHostName = 'tmos';

  return {
    port,
    host,
    allowRemote,
    allowedHosts: allowedHostsRaw,
    trustProxy: env.TRUST_PROXY === '1',
    dataDir,
    filesRoot,
    shellBin: env.SHELL_BIN || env.SHELL || '/bin/bash',
    tmuxBin: env.TMUX_BIN || 'tmux',
    tmtUrl: tmtUrl.toString().replace(/\/$/, ''),
    maxStartup,
    uploadTtlMin,
    limits: {
      maxFileBytes: maxFileMb * 1024 * 1024,
      maxTotalBytes: maxTotalMb * 1024 * 1024,
      maxFiles,
    },
    systemHostName,
  };
}
