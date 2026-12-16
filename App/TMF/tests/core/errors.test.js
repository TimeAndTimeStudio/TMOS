// Owner: Time And Time Studio
// Date: 2026-11-18

import test from 'node:test';
import assert from 'node:assert/strict';
import os from 'node:os';
import { AppError, toAppError } from '../../src/core/errors.js';

function fsError(code, filePath) {
  const error = new Error(`${code}: test failure`);
  error.code = code;
  error.path = filePath;
  return error;
}

test('filesystem errors map to meaningful HTTP statuses', () => {
  const cases = [
    ['EACCES', 403, 'Permission denied'],
    ['EPERM', 403, 'Permission denied'],
    ['EROFS', 403, 'Read-only file system'],
    ['ENOENT', 404, 'Not found'],
    ['ELOOP', 400, 'Too many levels of symbolic links'],
    ['EISDIR', 400, 'Is a directory'],
    ['ENOTDIR', 400, 'Not a directory'],
    ['ENOSPC', 507, 'No space left on device'],
    ['EDQUOT', 507, 'No space left on device'],
  ];
  for (const [code, status, message] of cases) {
    const mapped = toAppError(fsError(code, '/tmp/example'));
    assert.equal(mapped.status, status, code);
    assert.equal(mapped.expose, true, code);
    assert.equal(mapped.code, code);
    assert.match(mapped.message, new RegExp(message));
    assert.doesNotMatch(mapped.message, /Internal server error/);
  }
});

test('mapped filesystem messages abbreviate the home directory', () => {
  const mapped = toAppError(fsError('EACCES', `${os.homedir()}/secret.txt`));
  assert.equal(mapped.message, 'Permission denied: ~/secret.txt');
});

test('unknown errors stay internal server errors', () => {
  const mapped = toAppError(new Error('boom'));
  assert.equal(mapped.status, 500);
  assert.equal(mapped.expose, false);
  assert.equal(mapped.message, 'Internal server error');
});

test('AppError instances pass through unchanged', () => {
  const original = new AppError('nope', { status: 403 });
  assert.equal(toAppError(original), original);
});
