import fs from 'node:fs/promises';
import path from 'node:path';
import {execFileSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {updateScrcpy} from '../src/scenes/updater.js';

const scriptDirectory = path.dirname(fileURLToPath(import.meta.url));
const repositoryRoot = path.resolve(scriptDirectory, '../../..');
const workRoot = process.env.TMOS_APP_WORK_ROOT ||
  path.join(path.dirname(repositoryRoot), 'TMOS-data/work/apps');
const root = path.join(workRoot, 'TMS/scrcpy');
const legacyRoot = path.join(repositoryRoot, 'App/TMS/tools/scrcpy');
if (!(await fs.stat(root).catch(() => null)) && (await fs.stat(legacyRoot).catch(() => null))) {
  await fs.mkdir(path.dirname(root), { recursive: true });
  await fs.cp(legacyRoot, root, { recursive: true, preserveTimestamps: true });
}
const binary = path.join(root, 'scrcpy');
const output = execFileSync(binary, ['--version'], {encoding: 'utf8', timeout: 10000});
const match = output.match(/\bscrcpy\s+(\d+\.\d+(?:\.\d+)?)(?:\s|$)/);
if (!match) throw new Error(`Could not read the bundled scrcpy version: ${output.trim()}`);

let result;
try {
  result = await updateScrcpy({ root, currentVersion: match[1] });
} catch (error) {
  // A newer upstream release can change the video protocol series; the TMS
  // packet parser only supports the bundled series, so keep what we ship.
  if (/unsupported video protocol series/.test(String(error?.message ?? ''))) {
    process.stdout.write(
      `Keeping bundled scrcpy ${match[1]}: ${error.message}\n`);
    process.exit(0);
  }
  throw error;
}
if (!result.updated) {
  const versionFile = path.join(root, 'version.json');
  let saved = null;
  try { saved = JSON.parse(await fs.readFile(versionFile, 'utf8')); } catch {}
  if (saved?.version !== result.version) {
    await fs.writeFile(versionFile, `${JSON.stringify({
      version: result.version,
      source: `https://github.com/Genymobile/scrcpy/releases/tag/v${result.version}`,
    }, null, 2)}\n`);
  }
}
process.stdout.write(result.updated
  ? `Updated bundled scrcpy to ${result.version}.\n`
  : `Bundled scrcpy ${result.version} is current.\n`);
