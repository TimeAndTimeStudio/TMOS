// Owner: Time And Time Studio
// Date: 2026-10-16 11:00 +0700

import { ConfigError } from './errors.js';

export const SUPPORTED_PLATFORM = 'linux';

export function isSupportedPlatform(platform) {
  return platform === SUPPORTED_PLATFORM;
}

export function assertLinuxPlatform(platform = process.platform) {
  if (!isSupportedPlatform(platform)) {
    throw new ConfigError(`TMS runs on ${SUPPORTED_PLATFORM} only (detected: ${platform})`, {
      code: 'UNSUPPORTED_PLATFORM',
      details: { platform, supported: SUPPORTED_PLATFORM },
    });
  }
}

// TMS capture and its TMA preview window are supported in Wayland sessions.
// Screen frames arrive through the DRM/KMS broker; PipeWire is reserved for audio.
export function hasWaylandSession(env = process.env) {
  const display = typeof env.WAYLAND_DISPLAY === 'string' ? env.WAYLAND_DISPLAY.trim() : '';
  if (display === '') return false;
  return env.XDG_SESSION_TYPE !== 'x11';
}

export function assertWaylandSession(env = process.env) {
  if (!hasWaylandSession(env)) {
    throw new ConfigError('TMS runs on a Wayland session only (WAYLAND_DISPLAY is not set)', {
      code: 'WAYLAND_REQUIRED',
      details: {
        waylandDisplay: typeof env.WAYLAND_DISPLAY === 'string' ? env.WAYLAND_DISPLAY : null,
        sessionType: env.XDG_SESSION_TYPE ?? null,
      },
    });
  }
}
