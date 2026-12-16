// Owner: Time And Time Studio
// Date: 2026-10-11 19:30 +0700

import fsp from 'node:fs/promises';
import { constants as fsConstants, createReadStream, createWriteStream } from 'node:fs';
import path from 'node:path';
import { Transform } from 'node:stream';
import { pipeline } from 'node:stream/promises';
import { execFile, spawn } from 'node:child_process';
import { promisify } from 'node:util';
import { randomUUID } from 'node:crypto';
import { ForbiddenError, NotFoundError, ValidationError } from '../core/errors.js';
import { MAX_TEXT_BYTES } from './text.js';

const execFileAsync = promisify(execFile);
const MY_UID = process.getuid?.() ?? -1;

// เจ้าของไฟล์ไม่ใช่ user ปัจจุบัน → ห้ามลบ/ย้าย/เปลี่ยนชื่อ
// (ดูได้ แต่ทำอะไรไม่ได้) — ถ้าเป็น symlink ให้ follow ไปดู target ด้วย
async function assertOwned(fullPath, stat) {
  if (stat.uid === MY_UID) return;
  if (stat.isSymbolicLink()) {
    try {
      const real = await fsp.stat(fullPath);
      if (real.uid === MY_UID) return;
    } catch { /* broken symlink */ }
  }
  throw new ForbiddenError(`Not owned by current user: ${fullPath}`, {
    code: 'NOT_OWNER',
    details: { path: fullPath, uid: stat.uid, requiredUid: MY_UID },
  });
}

function requirePath(value, field) {
  if (typeof value !== 'string' || value.trim() === '') {
    throw new ValidationError(`${field} must be a non-empty string`, {
      details: { field },
    });
  }
  return path.resolve(value.trim());
}

const TAR_SUFFIXES = ['.tar', '.tar.gz', '.tgz', '.tar.bz2', '.tbz2', '.tar.xz', '.txz', '.tar.zst', '.tzst'];
const ARCHIVE_FORMAT_DEFINITIONS = [
  { id: 'zip', extension: '.zip', label: 'ZIP (.zip)', command: 'zip' },
  { id: 'tar.gz', extension: '.tar.gz', label: 'tar + gzip (.tar.gz)', command: 'tar', args: ['-z'], compressor: 'gzip', option: '--gzip' },
];

function archiveTool(archivePath) {
  const lower = archivePath.toLowerCase();
  if (lower.endsWith('.zip')) return 'zip';
  if (TAR_SUFFIXES.some((suffix) => lower.endsWith(suffix))) return 'tar';
  throw new ValidationError('Only ZIP and tar archives can be extracted');
}

async function findExecutable(name) {
  for (const directory of (process.env.PATH || '').split(path.delimiter).filter(Boolean)) {
    const candidate = path.join(directory, name);
    try {
      const stat = await fsp.stat(candidate);
      if (stat.isFile() && (stat.mode & 0o111)) return candidate;
    } catch { /* continue searching PATH */ }
  }
  return null;
}

export async function getArchiveFormats() {
  const formats = [];
  if (await findExecutable('zip')) formats.push(ARCHIVE_FORMAT_DEFINITIONS[0]);
  const tar = await findExecutable('tar');
  if (!tar) return formats.map(({ id, extension, label }) => ({ id, extension, label }));

  let tarHelp = '';
  try {
    const result = await execFileAsync(tar, ['--help'], { maxBuffer: 2 * 1024 * 1024 });
    tarHelp = `${result.stdout}\n${result.stderr}`;
  } catch { return formats.map(({ id, extension, label }) => ({ id, extension, label })); }

  const gzipTar = ARCHIVE_FORMAT_DEFINITIONS.find((format) => format.id === 'tar.gz');
  if (tarHelp.includes(gzipTar.option) && await findExecutable(gzipTar.compressor)) formats.push(gzipTar);
  return formats.map(({ id, extension, label }) => ({ id, extension, label }));
}

async function scanArchiveSource(fullPath) {
  const stat = await fsp.lstat(fullPath);
  if (stat.isSymbolicLink() || (!stat.isDirectory() && !stat.isFile())) {
    throw new ValidationError('Archives containing symbolic links or special files are not supported');
  }
  let entries = 1;
  let bytes = stat.isFile() ? stat.size : 0;
  if (stat.isDirectory()) {
    for (const name of await fsp.readdir(fullPath)) {
      if (/[\x00-\x1f\x7f]/.test(name)) throw new ValidationError('Files with control characters in their names cannot be archived');
      const nested = await scanArchiveSource(path.join(fullPath, name));
      entries += nested.entries;
      bytes += nested.bytes;
    }
  }
  return { entries, bytes };
}

function archiveCommandError(command, error, stderr = '') {
  if (error?.code === 'ENOENT') return `Required command is missing: ${command}`;
  return stderr.trim() || error?.message || `${command} failed`;
}

async function runArchiveCommand(command, args, cwd, format, entryCount, reportProgress) {
  await new Promise((resolve, reject) => {
    const child = spawn(command, args, { cwd, stdio: ['ignore', 'pipe', 'pipe'], env: { ...process.env, LC_ALL: 'C' } });
    let stdoutBuffer = '';
    let outputTail = '';
    let spawnError = null;
    let processed = 0;
    const consume = (line) => {
      const isProgressLine = format === 'zip'
        ? /^\s*adding:/i.test(line)
        : line.trim().length > 0;
      if (!isProgressLine) return;
      processed += 1;
      reportProgress(Math.min(90, 10 + Math.round((processed / Math.max(1, entryCount)) * 80)));
    };
    child.stdout.setEncoding('utf8');
    child.stderr.setEncoding('utf8');
    child.stdout.on('data', (chunk) => {
      outputTail = (outputTail + chunk).slice(-16_384);
      stdoutBuffer += chunk;
      const lines = stdoutBuffer.split(/\r?\n/);
      stdoutBuffer = lines.pop() ?? '';
      lines.forEach(consume);
    });
    child.stderr.on('data', (chunk) => { outputTail = (outputTail + chunk).slice(-16_384); });
    child.once('error', (error) => { spawnError = error; });
    child.once('close', (code) => {
      if (stdoutBuffer) consume(stdoutBuffer);
      if (code === 0) return resolve();
      reject(new ValidationError(archiveCommandError(command, spawnError, outputTail)));
    });
  });
}

export async function createArchive(sourcePaths, destinationPath, requestedName, formatId, reportProgress = () => {}) {
  const destination = requirePath(destinationPath, 'destination');
  if (!Array.isArray(sourcePaths) || sourcePaths.length < 1 || sourcePaths.length > 1000) {
    throw new ValidationError('Select between 1 and 1,000 files or folders to archive');
  }
  const destinationStat = await fsp.stat(destination).catch(() => null);
  if (!destinationStat?.isDirectory()) throw new NotFoundError(`Destination folder not found: ${destination}`);
  await assertOwned(destination, destinationStat);

  const availableFormats = await getArchiveFormats();
  const format = ARCHIVE_FORMAT_DEFINITIONS.find((item) => item.id === formatId && availableFormats.some((available) => available.id === item.id));
  if (!format) throw new ValidationError('The selected archive format is not supported on this system');

  if (typeof requestedName !== 'string') throw new ValidationError('Archive name must be a string');
  const rawName = requestedName.trim();
  const knownSuffix = [...TAR_SUFFIXES, '.zip'].sort((a, b) => b.length - a.length)
    .find((suffix) => rawName.toLowerCase().endsWith(suffix));
  const baseName = knownSuffix ? rawName.slice(0, -knownSuffix.length) : rawName;
  if (!baseName || baseName === '.' || baseName === '..' || baseName.length > 200 || /[\\/\x00-\x1f\x7f]/.test(baseName)) {
    throw new ValidationError('Enter a valid archive name without a folder path');
  }

  const outputName = `${baseName}${format.extension}`;
  const outputPath = path.join(destination, outputName);
  if (await fsp.lstat(outputPath).then(() => true, () => false)) {
    throw new ValidationError(`A file named "${outputName}" already exists`);
  }

  const inputs = [];
  const seen = new Set();
  let entryCount = 0;
  for (const sourcePath of sourcePaths) {
    const source = requirePath(sourcePath, 'source');
    if (path.dirname(source) !== destination) throw new ValidationError('Only files and folders in the current folder can be archived together');
    if (/[\x00-\x1f\x7f]/.test(path.basename(source))) throw new ValidationError('Files with control characters in their names cannot be archived');
    const sourceStat = await fsp.lstat(source).catch(() => null);
    if (!sourceStat?.isFile() && !sourceStat?.isDirectory()) {
      throw new ValidationError('Archives can contain only regular files and folders');
    }
    await assertOwned(source, sourceStat);
    if (seen.has(path.basename(source))) throw new ValidationError('The selection contains duplicate paths');
    seen.add(path.basename(source));
    const scanned = await scanArchiveSource(source);
    entryCount += scanned.entries;
    inputs.push(path.basename(source));
  }

  const staging = await fsp.mkdtemp(path.join(destination, '.tmf-archive-'));
  const temporaryPath = path.join(staging, `${randomUUID()}${format.extension}`);
  try {
    reportProgress(10);
    if (format.id === 'zip') {
      const zip = await findExecutable('zip');
      if (!zip) throw new ValidationError('The zip command is not installed');
      await runArchiveCommand(zip, ['-r', temporaryPath, '--', ...inputs], destination, 'zip', entryCount, reportProgress);
    } else {
      const tar = await findExecutable('tar');
      if (!tar) throw new ValidationError('The tar command is not installed');
      await runArchiveCommand(tar, [...format.args, '-cf', temporaryPath, '--', ...inputs], destination, 'tar', entryCount, reportProgress);
    }
    const archiveStat = await fsp.lstat(temporaryPath).catch(() => null);
    if (!archiveStat?.isFile() || archiveStat.size === 0) throw new ValidationError('The archive command produced an empty file');
    try {
      await fsp.link(temporaryPath, outputPath);
    } catch (error) {
      if (error.code === 'EEXIST') throw new ValidationError(`A file named "${outputName}" already exists`);
      throw error;
    }
    await fsp.unlink(temporaryPath);
    reportProgress(100);
    return { archive: outputPath, sources: sourcePaths.length, format: format.id };
  } finally {
    await fsp.rm(staging, { recursive: true, force: true });
  }
}

function archiveFolderName(archivePath) {
  const base = path.basename(archivePath);
  const suffix = [...TAR_SUFFIXES, '.zip'].sort((a, b) => b.length - a.length)
    .find((item) => base.toLowerCase().endsWith(item));
  const name = suffix ? base.slice(0, -suffix.length) : base;
  return name || base;
}

function tarCompressionArgs(archivePath) {
  const lower = archivePath.toLowerCase();
  if (lower.endsWith('.tar.gz') || lower.endsWith('.tgz')) return ['-z'];
  if (lower.endsWith('.tar.bz2') || lower.endsWith('.tbz2')) return ['-j'];
  if (lower.endsWith('.tar.xz') || lower.endsWith('.txz')) return ['-J'];
  if (lower.endsWith('.tar.zst') || lower.endsWith('.tzst')) return ['--zstd'];
  return [];
}

function validateArchiveMembers(names) {
  if (!names.trim()) throw new ValidationError('The archive is empty');
  const seen = new Set();
  for (const rawName of names.split(/\r?\n/)) {
    if (!rawName) continue;
    if (/[\x00-\x1f\x7f]/.test(rawName)) throw new ValidationError('The archive contains an invalid path');
    const name = rawName.replace(/\\/g, '/');
    if (name.startsWith('/') || /^[a-z]:\//i.test(name) || name.split('/').includes('..')) {
      throw new ValidationError('The archive contains a path outside the destination folder');
    }
    const canonical = name.replace(/\/+$/, '');
    if (seen.has(canonical)) throw new ValidationError('The archive contains duplicate paths');
    seen.add(canonical);
  }
}

function zipCommandError(action, error) {
  if (error.code === 'ENOENT') return 'The unzip command is not installed';
  const details = error.stderr?.trim() || error.message;
  if (/end-of-central-directory|cannot find zipfile directory/i.test(details)) {
    return 'ZIP is invalid or damaged';
  }
  return `${action}: ${details}`;
}

async function extractZipArchive(archive, staging, reportProgress = () => {}) {
  const { stdout: listing } = await execFileAsync('unzip', ['-Z1', archive], {
    maxBuffer: 64 * 1024 * 1024,
    env: { ...process.env, LC_ALL: 'C' },
  }).catch((error) => {
    throw new ValidationError(zipCommandError('Could not read ZIP archive', error));
  });
  validateArchiveMembers(listing);

  const { stdout: details } = await execFileAsync('unzip', ['-Z', '-v', archive], {
    maxBuffer: 128 * 1024 * 1024,
    env: { ...process.env, LC_ALL: 'C' },
  }).catch((error) => {
    throw new ValidationError(zipCommandError('Could not inspect ZIP archive', error));
  });
  for (const match of details.matchAll(/Unix file attributes \(([0-7]+) octal\)/g)) {
    const mode = Number.parseInt(match[1], 8);
    const type = mode & 0o170000;
    if (type && type !== 0o100000 && type !== 0o040000) {
      throw new ValidationError('Archives containing symbolic links or special files are not supported');
    }
  }

  reportProgress(10);
  const entryCount = listing.split(/\r?\n/).filter(Boolean).length;
  await new Promise((resolve, reject) => {
    const child = spawn('unzip', ['-n', archive, '-d', staging], {
      stdio: ['ignore', 'pipe', 'pipe'],
      env: { ...process.env, LC_ALL: 'C' },
    });
    let stdoutBuffer = '';
    let stderr = '';
    let spawnError = null;
    let extractedCount = 0;
    child.stdout.setEncoding('utf8');
    child.stderr.setEncoding('utf8');
    child.stdout.on('data', (chunk) => {
      stdoutBuffer += chunk;
      const lines = stdoutBuffer.split(/\r?\n/);
      stdoutBuffer = lines.pop() ?? '';
      for (const line of lines) {
        if (!/^\s*(?:inflating|extracting|creating|skipping):/i.test(line)) continue;
        extractedCount += 1;
        reportProgress(Math.min(90, 10 + Math.round((extractedCount / entryCount) * 80)));
      }
    });
    child.stderr.on('data', (chunk) => { stderr = (stderr + chunk).slice(-16_384); });
    child.once('error', (error) => { spawnError = error; });
    child.once('close', (code) => {
      if (code === 0) {
        if (/^\s*(?:inflating|extracting|creating|skipping):/i.test(stdoutBuffer)) extractedCount += 1;
        reportProgress(90);
        return resolve();
      }
      const message = stderr.trim() || (spawnError
        ? `Could not start unzip: ${spawnError.message}`
        : `unzip exited with status ${code}`);
      reject(new ValidationError(spawnError?.code === 'ENOENT'
        ? 'The unzip command is not installed'
        : message));
    });
  });
  return fsp.readdir(staging);
}

async function extractTarArchive(archive, staging, reportProgress) {
  const compressionArgs = tarCompressionArgs(archive);
  const { stdout: listing } = await execFileAsync('tar', [...compressionArgs, '-tf', archive], { maxBuffer: 32 * 1024 * 1024 });
  validateArchiveMembers(listing);
  const total = listing.split(/\r?\n/).filter(Boolean).length;
  await new Promise((resolve, reject) => {
    const child = spawn('tar', [...compressionArgs, '-xf', archive, '-C', staging, '--no-same-owner', '--no-same-permissions', '-v'], {
      stdio: ['ignore', 'pipe', 'pipe'],
    });
    let stdoutBuffer = '';
    let stderr = '';
    let processed = 0;
    child.stdout.setEncoding('utf8');
    child.stderr.setEncoding('utf8');
    child.stdout.on('data', (chunk) => {
      stdoutBuffer += chunk;
      const lines = stdoutBuffer.split(/\r?\n/);
      stdoutBuffer = lines.pop() ?? '';
      processed += lines.filter(Boolean).length;
      reportProgress(Math.min(90, Math.round((processed / Math.max(1, total)) * 90)));
    });
    child.stderr.on('data', (chunk) => { stderr = (stderr + chunk).slice(-16_384); });
    child.once('error', reject);
    child.once('close', (code) => {
      if (code === 0) resolve();
      else reject(new Error(stderr.trim() || `tar exited with status ${code}`));
    });
  });
}

async function validateStagedTree(directory) {
  const entries = await fsp.readdir(directory, { withFileTypes: true });
  for (const entry of entries) {
    const full = path.join(directory, entry.name);
    const stat = await fsp.lstat(full);
    if (stat.isSymbolicLink() || (!stat.isDirectory() && !stat.isFile())) {
      throw new ValidationError('Archives containing symbolic links or special files are not supported');
    }
    if (stat.isDirectory()) await validateStagedTree(full);
  }
}

export async function extractArchive(archivePath, destinationPath, reportProgress = () => {}) {
  const archive = requirePath(archivePath, 'archive');
  const destination = requirePath(destinationPath, 'destination');
  const tool = archiveTool(archive);
  const archiveStat = await fsp.lstat(archive).catch(() => null);
  if (!archiveStat?.isFile() || archiveStat.isSymbolicLink()) throw new NotFoundError(`Archive not found: ${archive}`);
  await assertOwned(archive, archiveStat);
  const destinationStat = await fsp.stat(destination).catch(() => null);
  if (!destinationStat?.isDirectory()) throw new NotFoundError(`Destination folder not found: ${destination}`);
  await assertOwned(destination, destinationStat);
  const outputName = archiveFolderName(archive);
  const outputFolder = path.join(destination, outputName);
  if (await fsp.lstat(outputFolder).then(() => true, () => false)) {
    throw new ValidationError(`A folder named "${outputName}" already exists`);
  }

  const staging = await fsp.mkdtemp(path.join(destination, '.tmf-extract-'));
  let outputCreated = false;
  let committed = false;
  try {
    if (tool === 'zip') {
      await extractZipArchive(archive, staging, reportProgress);
    } else {
      await extractTarArchive(archive, staging, reportProgress);
    }
    await validateStagedTree(staging);
    const extracted = await fsp.readdir(staging);
    if (!extracted.length) throw new ValidationError('The archive did not contain extractable files');
    await fsp.mkdir(outputFolder);
    outputCreated = true;
    for (const name of extracted) await fsp.rename(path.join(staging, name), path.join(outputFolder, name));
    committed = true;
    reportProgress(100);
    return { archive, destination: outputFolder, extracted };
  } finally {
    await fsp.rm(staging, { recursive: true, force: true });
    if (outputCreated && !committed) await fsp.rm(outputFolder, { recursive: true, force: true });
  }
}

// ลบไฟล์/โฟลเดอร์ (recursive) — เจ้าของต้องเป็น user ปัจจุบัน
export async function removeTarget(targetPath) {
  const resolved = requirePath(targetPath, 'path');
  let stat;
  try {
    stat = await fsp.lstat(resolved);
  } catch {
    throw new NotFoundError(`Not found: ${resolved}`);
  }
  await assertOwned(resolved, stat);
  await fsp.rm(resolved, { recursive: true, force: true });
  return { path: resolved, deleted: true };
}

function removePathIsWithin(parent, candidate) {
  return candidate === parent || candidate.startsWith(`${parent}${path.sep}`);
}

// Delete as individual entries so the UI can report actual completed work.
// lstat/unlink/rmdir keep symlinks as single entries and never traverse targets.
export async function removeTargetsWithProgress(targetPaths, reportProgress = () => {}) {
  if (!Array.isArray(targetPaths) || targetPaths.length < 1 || targetPaths.length > 1000) {
    throw new ValidationError('Select between 1 and 1,000 files or folders to delete');
  }
  const roots = [...new Set(targetPaths.map((value) => requirePath(value, 'path')))]
    .sort((a, b) => a.length - b.length)
    .filter((candidate, index, values) => !values.slice(0, index).some((parent) => removePathIsWithin(parent, candidate)));
  const entries = [];
  const errors = [];
  const scanned = new Set();
  const addError = (filePath, error) => errors.push({ path: filePath, error: error?.message || String(error) });

  reportProgress({ phase: 'scan', completed: 0, total: 0, current: '', percent: null });
  const scan = async (filePath) => {
    if (scanned.has(filePath)) return;
    scanned.add(filePath);
    let stat;
    try { stat = await fsp.lstat(filePath); }
    catch (error) { addError(filePath, error); return; }
    entries.push({ path: filePath, directory: stat.isDirectory(), uid: stat.uid });
    try { await assertOwned(filePath, stat); }
    catch (error) { addError(filePath, error); return; }
    if (!stat.isDirectory()) return;
    let names;
    try { names = await fsp.readdir(filePath); }
    catch (error) { addError(filePath, error); return; }
    for (const name of names) await scan(path.join(filePath, name));
  };
  for (const root of roots) await scan(root);

  let completed = 0;
  const total = entries.length;
  reportProgress({ phase: 'delete', completed, total, current: '', percent: total ? 0 : null });
  for (const entry of entries.slice().reverse()) {
    reportProgress({ phase: 'delete', completed, total, current: entry.path, percent: total ? Math.min(99, Math.floor(completed * 100 / total)) : null });
    try {
      const stat = await fsp.lstat(entry.path);
      await assertOwned(entry.path, stat);
      if (stat.isDirectory() && !stat.isSymbolicLink()) await fsp.rmdir(entry.path);
      else await fsp.unlink(entry.path);
      completed += 1;
    } catch (error) {
      addError(entry.path, error);
    }
    reportProgress({ phase: 'delete', completed, total, current: entry.path, percent: total ? Math.min(99, Math.floor(completed * 100 / total)) : null });
  }
  const result = { deleted: completed, total, errors };
  if (errors.length) {
    const error = new ValidationError(`Deleted ${completed} of ${total} entries; ${errors.length} item(s) failed`);
    error.details = result;
    throw error;
  }
  return result;
}

export async function createDirectory(parentPath, name) {
  const parent = requirePath(parentPath, 'parent');
  if (typeof name !== 'string' || !name.trim() || name.trim() === '.' || name.trim() === '..' || /[\\/\0]/.test(name)) {
    throw new ValidationError('Folder name must be a single path component');
  }
  const resolved = path.join(parent, name.trim());
  const parentStat = await fsp.stat(parent).catch(() => null);
  if (!parentStat?.isDirectory()) throw new NotFoundError(`Parent directory not found: ${parent}`);
  await assertOwned(parent, parentStat);
  await fsp.mkdir(resolved);
  return { path: resolved, created: true };
}

export async function createEmptyFile(parentPath, name) {
  const parent = requirePath(parentPath, 'parent');
  if (typeof name !== 'string' || !name.trim() || name.trim() === '.' || name.trim() === '..' || /[\\/\0]/.test(name)) {
    throw new ValidationError('File name must be a single path component');
  }
  const parentStat = await fsp.stat(parent).catch(() => null);
  if (!parentStat?.isDirectory()) throw new NotFoundError(`Parent directory not found: ${parent}`);
  await assertOwned(parent, parentStat);
  const resolved = path.join(parent, name.trim());
  await fsp.writeFile(resolved, '', { flag: 'wx' });
  return { path: resolved, created: true };
}

export async function writeTextTarget(targetPath, content) {
  const resolved = requirePath(targetPath, 'path');
  if (typeof content !== 'string') throw new ValidationError('Text content must be a string');
  if (Buffer.byteLength(content, 'utf8') > MAX_TEXT_BYTES) {
    throw new ValidationError('Text files larger than 32 MB cannot be saved');
  }
  let stat;
  try { stat = await fsp.lstat(resolved); } catch { throw new NotFoundError(`Not found: ${resolved}`); }
  if (!stat.isFile() || stat.isSymbolicLink()) throw new ValidationError('Only regular files can be edited');
  await assertOwned(resolved, stat);
  await fsp.writeFile(resolved, content, 'utf8');
  return { path: resolved, size: Buffer.byteLength(content, 'utf8'), saved: true };
}

// เปลี่ยนชื่อ/ย้าย — source ต้องเป็นเจ้าของ, target ห้ามมีอยู่แล้ว
// (move = rename ไป path อื่น คนละโฟลเดอร์ก็ได้)
export async function renameTarget(fromPath, toPath) {
  const from = requirePath(fromPath, 'from');
  const to = requirePath(toPath, 'to');

  if (from === to) {
    throw new ValidationError('Source and destination are the same', {
      details: { path: from },
    });
  }

  let stat;
  try {
    stat = await fsp.lstat(from);
  } catch {
    throw new NotFoundError(`Not found: ${from}`);
  }
  assertOwned(from, stat);

  const exists = await fsp.lstat(to).then(() => true, () => false);
  if (exists) {
    throw new ValidationError(`Destination already exists: ${to}`, {
      code: 'DEST_EXISTS',
      details: { path: to },
    });
  }

  // โฟลเดอร์ปลายทางต้องมีอยู่จริง (rename ข้ามไดรฟ์ก็ยังใช้ได้ node จัดการ copy+delete ให้)
  const parent = path.dirname(to);
  const parentStat = await fsp.stat(parent).catch(() => null);
  if (!parentStat?.isDirectory()) {
    throw new ValidationError(`Destination directory does not exist: ${parent}`, {
      details: { path: parent },
    });
  }

  await fsp.rename(from, to);
  return { from, to, renamed: true, moved: path.dirname(from) !== parent };
}

// copy ไฟล์/โฟลเดอร์ ไปโฟลเดอร์ปลายทาง — source ต้องเป็นเจ้าของ
export async function copyTarget(fromPath, toDir) {
  const from = requirePath(fromPath, 'from');
  const dir = requirePath(toDir, 'to');
  const result = await transferTargets([from], dir, 'copy', 'separate');
  const item = result.items?.[0];
  if (!item) throw new NotFoundError(`Not found: ${from}`);
  return { from, to: item.to, copied: true };
}

async function mapLimit(items, limit, callback) {
  const results = new Array(items.length);
  let next = 0;
  await Promise.all(Array.from({ length: Math.min(limit, items.length) }, async () => {
    while (true) {
      const index = next++;
      if (index >= items.length) return;
      results[index] = await callback(items[index], index);
    }
  }));
  return results;
}

// Record each entry's stat once. The old transfer path recursively walked the
// entire tree once for its byte total and again while copying it.
async function scanTransferTree(root, rootStat) {
  const entries = [{
    path: root,
    relative: '',
    stat: rootStat,
  }];
  let directories = rootStat.isDirectory() ? [{ path: root, relative: '' }] : [];
  while (directories.length) {
    const childrenByDirectory = await mapLimit(directories, 16, async (directory) => {
      const names = await fsp.readdir(directory.path);
      return names.map((name) => ({
        path: path.join(directory.path, name),
        relative: path.join(directory.relative, name),
      }));
    });
    const children = childrenByDirectory.flat();
    const records = await mapLimit(children, 16, async (child) => {
      const stat = await fsp.lstat(child.path);
      if (!stat.isFile() && !stat.isDirectory() && !stat.isSymbolicLink()) {
        throw new ValidationError('Special files cannot be copied');
      }
      return { ...child, stat };
    });
    entries.push(...records);
    directories = records.filter((entry) => entry.stat.isDirectory());
  }
  return {
    entries,
    totalBytes: entries.reduce((sum, entry) => sum + (entry.stat.isFile() ? entry.stat.size : 0), 0),
  };
}

function reportTransferProgress(state, reportProgress, force = false) {
  const now = Date.now();
  if (!force && now - state.lastReportAt < 100) return;
  state.lastReportAt = now;
  const progress = state.totalBytes
    ? Math.min(99, Math.floor(state.doneBytes * 100 / state.totalBytes))
    : Math.min(99, Math.floor(state.doneEntries * 100 / Math.max(1, state.totalEntries)));
  reportProgress(progress);
}

async function streamCopyFile(source, destination, stat, state, reportProgress) {
  const meter = new Transform({
    transform(chunk, _encoding, callback) {
      state.doneBytes += chunk.length;
      reportTransferProgress(state, reportProgress);
      callback(null, chunk);
    },
  });
  await pipeline(
    createReadStream(source, { highWaterMark: 1024 * 1024 }),
    meter,
    createWriteStream(destination, { flags: 'wx', mode: stat.mode & 0o777, highWaterMark: 1024 * 1024 }),
  );
}

async function copyManifest(tree, destination, state, reportProgress) {
  const directories = tree.entries.filter((entry) => entry.stat.isDirectory())
    .sort((a, b) => a.relative.length - b.relative.length);
  const files = tree.entries.filter((entry) => entry.stat.isFile());
  for (const entry of directories) {
    const output = entry.relative ? path.join(destination, entry.relative) : destination;
    await fsp.mkdir(output, { recursive: true, mode: entry.stat.mode & 0o777 });
  }
  let largeFileActive = false;
  const pending = [...files];
  const copyWorker = async () => {
    while (pending.length) {
      let index = pending.findIndex((entry) => entry.stat.size > 16 * 1024 * 1024);
      if (index >= 0 && largeFileActive) {
        index = pending.findIndex((entry) => entry.stat.size <= 16 * 1024 * 1024);
        if (index < 0) {
          await new Promise((resolve) => setTimeout(resolve, 5));
          continue;
        }
      }
      if (index < 0) index = 0;
      const [entry] = pending.splice(index, 1);
      const large = entry.stat.size > 16 * 1024 * 1024;
      if (large) largeFileActive = true;
      const output = path.join(destination, entry.relative);
      try {
        if (large) {
          try {
            await fsp.copyFile(entry.path, output, fsConstants.COPYFILE_FICLONE);
            state.doneBytes += entry.stat.size;
            reportTransferProgress(state, reportProgress);
          } catch (error) {
            if (!['EXDEV', 'EOPNOTSUPP', 'ENOTSUP', 'EINVAL', 'ENOSYS', 'ENOTTY'].includes(error.code)) throw error;
            await fsp.rm(output, { force: true });
            await streamCopyFile(entry.path, output, entry.stat, state, reportProgress);
          }
        } else {
          try {
            await fsp.copyFile(entry.path, output, fsConstants.COPYFILE_FICLONE);
          } catch (error) {
            if (!['EXDEV', 'EOPNOTSUPP', 'ENOTSUP', 'EINVAL', 'ENOSYS', 'ENOTTY'].includes(error.code)) throw error;
            await fsp.rm(output, { force: true });
            await fsp.copyFile(entry.path, output);
          }
          state.doneBytes += entry.stat.size;
          reportTransferProgress(state, reportProgress);
        }
        await fsp.chmod(output, entry.stat.mode & 0o777);
        await fsp.utimes(output, entry.stat.atime, entry.stat.mtime);
        state.doneEntries += 1;
      } finally {
        if (large) largeFileActive = false;
      }
    }
  };
  await Promise.all(Array.from({ length: 4 }, copyWorker));
  for (const entry of [...directories].reverse()) {
    const output = entry.relative ? path.join(destination, entry.relative) : destination;
    await fsp.chmod(output, entry.stat.mode & 0o777);
    await fsp.utimes(output, entry.stat.atime, entry.stat.mtime);
    state.doneEntries += 1;
    reportTransferProgress(state, reportProgress);
  }
}

function splitCopyName(name, number) {
  const ext = path.extname(name);
  const stem = name.slice(0, name.length - ext.length);
  return `${stem} (copy${number > 1 ? ` ${number}` : ''})${ext}`;
}

// Copy or move a tree while reporting byte progress. Conflict policy is explicit.
export async function transferTargets(fromPaths, toDir, mode, conflict, reportProgress = () => {}) {
  const sources = (Array.isArray(fromPaths) ? fromPaths : [fromPaths]).map((source) => requirePath(source, 'from'));
  if (!sources.length || sources.length > 1000) throw new ValidationError('Select between 1 and 1,000 files or folders');
  const dir = requirePath(toDir, 'toDir');
  if (!['copy', 'move'].includes(mode)) throw new ValidationError('Transfer mode must be copy or move');
  const destinationStat = await fsp.stat(dir).catch(() => null);
  if (!destinationStat?.isDirectory()) throw new ValidationError(`Destination directory does not exist: ${dir}`);
  await assertOwned(dir, destinationStat);
  const exists = async (target) => Boolean(await fsp.lstat(target).then(() => true, () => false));
  const plans = [];
  const seenNames = new Set();
  for (const from of sources) {
    const sourceStat = await fsp.lstat(from).catch(() => null);
    if (!sourceStat) throw new NotFoundError(`Not found: ${from}`);
    await assertOwned(from, sourceStat);
    if (sourceStat.isDirectory() && (dir === from || dir.startsWith(`${from}${path.sep}`))) {
      throw new ValidationError('A folder cannot be copied or moved into itself');
    }
    const base = path.basename(from);
    if (path.resolve(path.join(dir, base)) === from) {
      if (mode === 'move') continue;
    }
    if (seenNames.has(base)) throw new ValidationError(`The selection contains duplicate names: ${base}`);
    seenNames.add(base);
    let dest = path.join(dir, base);
    if (path.resolve(dest) === from && mode === 'copy') {
      let n = 1;
      do { dest = path.join(dir, splitCopyName(base, n++)); } while (await exists(dest));
    }
    plans.push({ from, base, sourceStat, tree: await scanTransferTree(from, sourceStat), dest });
  }
  if (!plans.length) return { items: [] };
  const sameFilesystemMove = mode === 'move' && plans.every((plan) => plan.sourceStat.dev === destinationStat.dev);
  if (!sameFilesystemMove && plans.some((plan) => plan.tree.entries.some((entry) => entry.stat.isSymbolicLink()))) {
    throw new ValidationError('Copying symbolic links is not supported; move them within the same filesystem instead');
  }

  const conflicts = [];
  for (const plan of plans) {
    if (!await exists(plan.dest)) continue;
    if (conflict === 'separate') {
      let n = 1;
      do { plan.dest = path.join(dir, splitCopyName(plan.base, n++)); } while (await exists(plan.dest));
    } else if (conflict === 'overwrite') {
      const oldStat = await fsp.lstat(plan.dest);
      await assertOwned(plan.dest, oldStat);
    } else {
      conflicts.push({ name: plan.base, path: plan.dest });
    }
  }
  if (conflicts.length) return { conflicts };

  const totalBytes = plans.reduce((sum, plan) => sum + plan.tree.totalBytes, 0);
  const totalEntries = plans.reduce((sum, plan) => sum + plan.tree.entries.length, 0);
  const state = { doneBytes: 0, totalBytes, doneEntries: 0, totalEntries, lastReportAt: 0 };
  if (sameFilesystemMove) {
    const moved = [];
    const backups = [];
    try {
      for (const plan of plans) {
        if (await exists(plan.dest)) {
          const backup = path.join(dir, `.tmf-overwrite-${randomUUID()}`);
          await fsp.rename(plan.dest, backup);
          backups.push({ backup, dest: plan.dest });
        }
        await fsp.rename(plan.from, plan.dest);
        moved.push(plan);
        state.doneEntries += plan.tree.entries.length;
        state.doneBytes += plan.tree.totalBytes;
        reportTransferProgress(state, reportProgress, true);
      }
      await Promise.all(backups.map(({ backup }) => fsp.rm(backup, { recursive: true, force: true }).catch(() => {})));
      reportProgress(100);
      return { items: plans.map((plan) => ({ from: plan.from, to: plan.dest, moved: true })) };
    } catch (error) {
      for (const plan of moved.reverse()) await fsp.rename(plan.dest, plan.from).catch(() => {});
      for (const { backup, dest } of backups.reverse()) await fsp.rename(backup, dest).catch(() => {});
      throw error;
    }
  }

  const staging = await fsp.mkdtemp(path.join(dir, '.tmf-transfer-'));
  const committed = [];
  const backups = [];
  try {
    for (let i = 0; i < plans.length; i += 1) {
      const plan = plans[i];
      const stagedPath = path.join(staging, `item-${i}`);
      const tree = plan.tree;
      await copyManifest(tree, stagedPath, state, reportProgress);
      plan.stagedPath = stagedPath;
    }
    for (const plan of plans) {
      if (await exists(plan.dest)) {
        const backup = path.join(dir, `.tmf-overwrite-${randomUUID()}`);
        await fsp.rename(plan.dest, backup);
        backups.push({ backup, dest: plan.dest });
      }
      await fsp.rename(plan.stagedPath, plan.dest);
      committed.push(plan);
    }
    await Promise.all(backups.map(({ backup }) => fsp.rm(backup, { recursive: true, force: true }).catch(() => {})));
    if (mode === 'move') {
      const warnings = [];
      const failedRemovals = new Set();
      for (const plan of plans) {
        try { await fsp.rm(plan.from, { recursive: true, force: true }); }
        catch {
          failedRemovals.add(plan.from);
          warnings.push(`Copied ${plan.base}, but could not remove its original.`);
        }
      }
      reportProgress(100);
      return {
        items: plans.map((plan) => ({ from: plan.from, to: plan.dest, moved: !failedRemovals.has(plan.from) })),
        warnings,
      };
    }
    reportProgress(100);
    return { items: plans.map((plan) => ({ from: plan.from, to: plan.dest, copied: true })) };
  } catch (error) {
    for (const plan of committed.reverse()) await fsp.rm(plan.dest, { recursive: true, force: true }).catch(() => {});
    for (const { backup, dest } of backups.reverse()) await fsp.rename(backup, dest).catch(() => {});
    throw error;
  } finally {
    await fsp.rm(staging, { recursive: true, force: true });
  }
}

export async function transferTarget(fromPath, toDir, mode, conflict, reportProgress = () => {}) {
  return transferTargets([fromPath], toDir, mode, conflict, reportProgress);
}
