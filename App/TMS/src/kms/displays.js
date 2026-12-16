import path from 'node:path';
import { execFile } from 'node:child_process';
import { promisify } from 'node:util';
import { PROJECT_ROOT } from '../core/config.js';
import { StreamError } from '../core/errors.js';

const execFileAsync = promisify(execFile);

export async function listKmsDisplays({
  client = path.join(PROJECT_ROOT, 'tools', 'tms-kms-client'),
  run = execFileAsync,
} = {}) {
  let stdout;
  try {
    ({ stdout } = await run(client, ['--list'], {
      timeout: 15000,
      maxBuffer: 128 * 1024,
      windowsHide: true,
    }));
  } catch (cause) {
    const reason = String(cause?.stderr || cause?.message || 'broker request failed').trim();
    throw new StreamError(`DRM/KMS display list is unavailable: ${reason}`, {
      code: 'KMS_DISPLAY_LIST_FAILED', status: 503, cause,
    });
  }

  let result;
  try { result = JSON.parse(stdout); } catch (cause) {
    throw new Error('TMS KMS client returned invalid display data', { cause });
  }
  if (result?.backend !== 'drm-kms' || !Array.isArray(result.displays)) {
    throw new Error('TMS KMS client returned an unsupported response');
  }
  const displays = result.displays.map((display) => {
    if (typeof display.id !== 'string' || !/^[0-9a-f]{16}$/.test(display.id) ||
        typeof display.connector !== 'string' || !display.connector || display.connector.length > 31 ||
        !Number.isInteger(display.width) || display.width <= 0 ||
        !Number.isInteger(display.height) || display.height <= 0 ||
        !Number.isInteger(display.refreshMilliHz) || display.refreshMilliHz <= 0) {
      throw new Error('TMS KMS client returned an invalid display record');
    }
    return {
      id: display.id,
      connector: display.connector,
      width: display.width,
      height: display.height,
      refreshMilliHz: display.refreshMilliHz,
    };
  });
  return { backend: 'drm-kms', displays };
}
