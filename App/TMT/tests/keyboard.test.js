import test from 'node:test';
import assert from 'node:assert/strict';
import { homeEndSequence } from '../web/js/keyboard.js';

test('PTY Home and End use the sequences advertised by xterm-256color', () => {
  assert.equal(homeEndSequence('Home'), '\x1bOH');
  assert.equal(homeEndSequence('End'), '\x1bOF');
  assert.equal(homeEndSequence('ArrowLeft'), null);
});
