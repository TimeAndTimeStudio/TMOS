import path from 'node:path';
import { tmosFfmpegEnv } from '../stream/ffmpeg.js';

// Preview and overlay must share the same per-user namespace for both screen
// and Android. Never inherit arbitrary socket overrides from a launcher.
export function mediaRuntimeEnv({ env = process.env, runtimeDir = env.XDG_RUNTIME_DIR,
  uid = process.getuid?.() } = {}) {
  const result = { ...tmosFfmpegEnv(env), TMS_MEDIA_STATUS_FD: '3' };
  delete result.TMS_KMS_PREVIEW_SOCKET;
  delete result.TMS_KMS_OVERLAY_SOCKET;
  if (typeof runtimeDir !== 'string' || !path.isAbsolute(runtimeDir) ||
      runtimeDir.includes('\0') || !Number.isSafeInteger(uid) || uid < 0) return result;
  const preview = path.join(runtimeDir, `tms-kms-preview-${uid}.sock`);
  const overlay = path.join(runtimeDir, `tms-kms-overlay-${uid}.sock`);
  if (Buffer.byteLength(preview) >= 108 || Buffer.byteLength(overlay) >= 108) return result;
  result.TMS_KMS_PREVIEW_SOCKET = preview;
  result.TMS_KMS_OVERLAY_SOCKET = overlay;
  return result;
}
