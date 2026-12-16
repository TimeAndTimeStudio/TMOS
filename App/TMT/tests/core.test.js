// Owner: Time And Time Studio
// Date: 2026-10-15 15:40 +0700

import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { AppError, ValidationError, NotFoundError, MethodNotAllowedError, ConfigError, toAppError } from '../src/core/errors.js';
import { LEVELS, redact, createLogger } from '../src/core/logger.js';
import { appendBoundedLogLine, MAX_LOG_LINES } from '../src/core/bounded_log.js';
import { pathExists, ensureDir, ensureDirForFile, writeFileAtomic, resolveWithin } from '../src/core/filesystem.js';

function tmpDir(t) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'tmt-core-'));
  t.after(() => fs.rmSync(dir, { recursive: true, force: true }));
  return dir;
}

test('AppError carries code, status and JSON shape', () => {
  const err = new AppError('boom', { code: 'BOOM', status: 418, details: { field: 'x' } });
  assert.equal(err.name, 'AppError');
  assert.equal(err.expose, true);
  assert.deepEqual(err.toJSON(), { code: 'BOOM', message: 'boom', details: { field: 'x' } });

  const internal = new AppError('secret detail');
  assert.equal(internal.status, 500);
  assert.equal(internal.expose, false, '5xx is not exposed by default');
  assert.equal(toAppError(internal), internal);
});

test('subclasses default to their canonical codes and statuses', () => {
  assert.equal(new ValidationError('v').code, 'VALIDATION_ERROR');
  assert.equal(new ValidationError('v').status, 400);
  assert.equal(new NotFoundError('n').status, 404);
  assert.equal(new ConfigError('c').status, 500);
  assert.equal(new ConfigError('c').expose, true, 'config errors are meant for the user');

  const method = new MethodNotAllowedError('nope', { allow: ['GET'] });
  assert.equal(method.status, 405);
  assert.equal(method.allow[0], 'GET');
});

test('toAppError wraps unknown failures without leaking them', () => {
  const fromError = toAppError(new TypeError('kaboom'));
  assert.equal(fromError.status, 500);
  assert.equal(fromError.expose, false);
  assert.equal(fromError.toJSON().message, 'Internal server error');
  assert.equal(fromError.cause.message, 'kaboom');

  const fromString = toAppError('weird');
  assert.equal(fromString.status, 500);
  assert.deepEqual(fromString.details, { value: 'weird' });
});

test('redact masks sensitive keys at any depth', () => {
  const value = {
    user: 'a',
    password: 'p',
    api_key: 'k',
    nested: { authorization: 'Bearer x', keep: 1, deeper: { cookie: 'c', token: 't' } },
    list: [{ secret: 's' }],
  };
  const out = redact(value);
  assert.equal(out.user, 'a');
  assert.equal(out.password, '[redacted]');
  assert.equal(out.api_key, '[redacted]');
  assert.equal(out.nested.authorization, '[redacted]');
  assert.equal(out.nested.keep, 1);
  assert.equal(out.nested.deeper.cookie, '[redacted]');
  assert.equal(out.nested.deeper.token, '[redacted]');
  assert.equal(out.list[0].secret, '[redacted]');
});

test('redact normalises errors and caps depth', () => {
  const err = new Error('bad');
  err.code = 'E_BAD';
  const flat = redact(err);
  assert.equal(flat.name, 'Error');
  assert.equal(flat.code, 'E_BAD');
  assert.equal(typeof flat.stack, 'string');

  let root = { secret: 'root' };
  let node = root;
  for (let i = 0; i < 12; i += 1) {
    node.next = { secret: `level-${i}` };
    node = node.next;
  }
  const capped = JSON.stringify(redact(root));
  assert.ok(capped.includes('[depth-limit]'), 'objects past MAX_DEPTH collapse');
  assert.ok(capped.includes('[redacted]'), 'shallow secrets are still masked');
});

test('logger honours levels, context and child loggers', () => {
  const out = [];
  const err = [];
  const sink = (chunk) => out.push(chunk);
  const logger = createLogger({
    level: 'info',
    context: { module: 'test' },
    stdout: { write: sink },
    stderr: { write: (chunk) => err.push(chunk) },
  });

  logger.debug('hidden');
  assert.equal(out.length, 0);

  logger.info('visible', { port: 8655 });
  assert.equal(out.length, 1);
  assert.match(out[0], /INFO\s+\[module=test\] visible \{"port":8655\}/);

  logger.warn('careful');
  assert.equal(err.length, 1);

  const child = logger.child({ sessionId: 'abc' });
  child.info('hi');
  assert.match(out.at(-1), /\[module=test sessionId=abc\] hi/);

  child.setLevel('error');
  assert.equal(child.level, 'error');
  child.info('dropped');
  assert.match(out.at(-1), /\[module=test sessionId=abc\] hi/);

  logger.setLevel('garbage');
  assert.equal(logger.level, 'info', 'invalid level keeps the current one');
  logger.setLevel('  WARN ');
  assert.equal(logger.level, 'warn', 'level names are case and space tolerant');
});

test('logger writes to a file when configured', (t) => {
  const dir = tmpDir(t);
  const file = path.join(dir, 'logs', 'tmt.log');
  const logger = createLogger({ level: 'debug', file, stdout: { write() {} }, stderr: { write() {} } });

  logger.debug('to file');
  const text = fs.readFileSync(file, 'utf8');
  assert.match(text, /DEBUG to file/);
});

test('logger retains only the latest 200 file lines', (t) => {
  const dir = tmpDir(t);
  const file = path.join(dir, 'logs', 'tmt.log');
  const logger = createLogger({ level: 'info', file, stdout: { write() {} } });

  for (let i = 0; i < 250; i += 1) logger.info(`line-${i}`);

  const lines = fs.readFileSync(file, 'utf8').trimEnd().split('\n');
  assert.equal(MAX_LOG_LINES, 200);
  assert.equal(lines.length, MAX_LOG_LINES);
  assert.match(lines[0], /line-50$/);
  assert.match(lines.at(-1), /line-249$/);
});

test('server log sink keeps no more than 200 lines across starts', (t) => {
  const dir = tmpDir(t);
  const file = path.join(dir, 'logs', 'server.log');
  fs.mkdirSync(path.dirname(file), { recursive: true });
  fs.writeFileSync(file, Array.from({ length: 250 }, (_, i) => `old-${i}`).join('\n') + '\n');
  appendBoundedLogLine(file, 'new-line');
  const lines = fs.readFileSync(file, 'utf8').trimEnd().split('\n');
  assert.equal(lines.length, MAX_LOG_LINES);
  assert.equal(lines[0], 'old-51');
  assert.equal(lines.at(-1), 'new-line');
});

test('LEVELS covers exactly the supported names', () => {
  assert.deepEqual(Object.keys(LEVELS), ['debug', 'info', 'warn', 'error', 'silent']);
  assert.ok(LEVELS.silent > LEVELS.error);
});

test('pathExists and directory helpers', async (t) => {
  const dir = tmpDir(t);

  assert.equal(await pathExists(dir), true);
  assert.equal(await pathExists(path.join(dir, 'nope.txt')), false);

  const nested = path.join(dir, 'a', 'b', 'c');
  await ensureDir(nested);
  assert.equal(await pathExists(nested), true);

  const file = path.join(nested, 'deep', 'file.txt');
  await ensureDirForFile(file);
  assert.equal(await pathExists(path.dirname(file)), true);
});

test('writeFileAtomic lands the content and leaves no temp files', async (t) => {
  const dir = tmpDir(t);
  const file = path.join(dir, 'cfg', 'config.json');

  await writeFileAtomic(file, '{"port":1}');
  assert.equal(fs.readFileSync(file, 'utf8'), '{"port":1}');

  await writeFileAtomic(file, '{"port":2}');
  assert.equal(fs.readFileSync(file, 'utf8'), '{"port":2}');

  const leftovers = fs.readdirSync(path.dirname(file)).filter((name) => name.endsWith('.tmp'));
  assert.deepEqual(leftovers, []);
});

test('resolveWithin keeps paths under their base', async (t) => {
  const dir = tmpDir(t);

  assert.equal(resolveWithin(dir, 'a/b.txt'), path.join(dir, 'a', 'b.txt'));
  assert.equal(resolveWithin(dir, './x'), path.join(dir, 'x'));

  assert.throws(() => resolveWithin(dir, '../escape.txt'), (err) => err.code === 'PATH_ESCAPE');
  assert.throws(() => resolveWithin(dir, '/etc/passwd'), (err) => err.code === 'PATH_ESCAPE');
  assert.throws(() => resolveWithin(dir, 'a/../../b'), (err) => err.code === 'PATH_ESCAPE');
});
