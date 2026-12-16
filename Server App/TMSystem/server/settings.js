// TMSystem — System Settings (Scheduled Shutdown & UTC+7 Asia/Bangkok Time Sync)

import { execFile } from 'node:child_process';
import fs from 'node:fs/promises';
import { AppError } from './errors.js';

function runCmd(bin, args, timeoutMs = 10000) {
  return new Promise((resolve, reject) => {
    execFile(bin, args, { timeout: timeoutMs }, (err, stdout, stderr) => {
      if (err) {
        const msg = (stderr || stdout || err.message || 'Command failed').trim();
        return reject(new Error(msg));
      }
      resolve({ stdout: String(stdout || ''), stderr: String(stderr || '') });
    });
  });
}

async function runPrivileged(bin, args) {
  if (typeof process.getuid === 'function' && process.getuid() === 0) {
    return runCmd(bin, args);
  }
  return runCmd('sudo', ['-n', bin, ...args]);
}

async function readScheduledShutdown() {
  try {
    const raw = await fs.readFile('/run/systemd/shutdown/scheduled', 'utf8');
    let usec = 0;
    let mode = 'poweroff';
    for (const line of raw.split('\n')) {
      const idx = line.indexOf('=');
      if (idx <= 0) continue;
      const k = line.slice(0, idx).trim();
      const v = line.slice(idx + 1).trim();
      if (k === 'USEC') usec = Number(v);
      else if (k === 'MODE') mode = v;
    }
    if (!Number.isFinite(usec) || usec <= 0) {
      return { scheduled: false, mode: null, atIso: null, remainingSeconds: 0 };
    }
    const atMs = Math.floor(usec / 1000);
    const remainingSeconds = Math.max(0, Math.round((atMs - Date.now()) / 1000));
    return {
      scheduled: true,
      mode,
      atIso: new Date(atMs).toISOString(),
      remainingSeconds,
    };
  } catch {
    return { scheduled: false, mode: null, atIso: null, remainingSeconds: 0 };
  }
}

export async function getSystemSettings() {
  let timezone = Intl.DateTimeFormat().resolvedOptions().timeZone || 'UTC';
  let ntpEnabled = null;
  let ntpSynced = null;

  try {
    const { stdout } = await runCmd('timedatectl', [
      'show',
      '--property=Timezone',
      '--property=NTP',
      '--property=NTPSynchronized',
    ]);
    for (const line of stdout.split('\n')) {
      const idx = line.indexOf('=');
      if (idx <= 0) continue;
      const k = line.slice(0, idx).trim();
      const v = line.slice(idx + 1).trim();
      if (k === 'Timezone' && v) timezone = v;
      else if (k === 'NTP') ntpEnabled = v === 'yes';
      else if (k === 'NTPSynchronized') ntpSynced = v === 'yes';
    }
  } catch {
    // Fallback when timedatectl is unavailable (e.g. container/test environment)
  }

  const shutdown = await readScheduledShutdown();
  return {
    nowIso: new Date().toISOString(),
    timezone,
    ntpEnabled,
    ntpSynced,
    shutdown,
  };
}

export async function scheduleShutdown(body) {
  if (!body || typeof body !== 'object') {
    throw new AppError(400, 'INVALID_REQUEST', 'Invalid shutdown request');
  }
  const mode = body.mode === 'reboot' ? 'reboot' : 'poweroff';
  const flag = mode === 'reboot' ? '-r' : '-h';

  let timeArg = null;
  if (body.time !== undefined && body.time !== null && String(body.time).trim() !== '') {
    const t = String(body.time).trim();
    if (!/^([01]\d|2[0-3]):[0-5]\d$/.test(t)) {
      throw new AppError(400, 'INVALID_TIME', 'Time must be in HH:MM (24-hour) format');
    }
    timeArg = t;
  } else if (body.minutes !== undefined && body.minutes !== null && String(body.minutes).trim() !== '') {
    const m = Number(body.minutes);
    if (!Number.isInteger(m) || m < 1 || m > 10080) {
      throw new AppError(400, 'INVALID_MINUTES', 'Minutes must be an integer between 1 and 10080');
    }
    timeArg = `+${m}`;
  } else {
    throw new AppError(400, 'INVALID_REQUEST', 'Provide either minutes or HH:MM time');
  }

  try {
    await runPrivileged('/usr/sbin/shutdown', [flag, timeArg]);
  } catch (err) {
    throw new AppError(500, 'SHUTDOWN_FAILED', `Failed to schedule shutdown: ${err.message}`);
  }
  return getSystemSettings();
}

export async function cancelShutdown() {
  try {
    await runPrivileged('/usr/sbin/shutdown', ['-c']);
  } catch (err) {
    throw new AppError(500, 'SHUTDOWN_CANCEL_FAILED', `Failed to cancel shutdown: ${err.message}`);
  }
  return getSystemSettings();
}

export async function syncBangkokTime() {
  try {
    await runPrivileged('/usr/bin/timedatectl', ['set-timezone', 'Asia/Bangkok']);
    await runPrivileged('/usr/bin/timedatectl', ['set-ntp', 'true']);
  } catch (err) {
    throw new AppError(500, 'TIME_SYNC_FAILED', `Failed to set UTC+7 Bangkok time: ${err.message}`);
  }
  // Best-effort immediate clock step via chronyc if available
  await runPrivileged('/usr/bin/chronyc', ['-a', 'makestep']).catch(() => {});
  return getSystemSettings();
}
