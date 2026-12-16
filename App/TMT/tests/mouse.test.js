import test from 'node:test';
import assert from 'node:assert/strict';
import { encodeMouseButton, encodeMouseMotion } from '../web/js/mouse.js';

test('SGR mouse reports encode button press and release', () => {
  assert.equal(encodeMouseButton(0, true, 4, 7, { sgr: true }), '\x1b[<0;4;7M');
  assert.equal(encodeMouseButton(0, false, 4, 7, { sgr: true }), '\x1b[<0;4;7m');
});

test('legacy mouse reports encode release and modifiers', () => {
  assert.equal(
    encodeMouseButton(2, false, 4, 7, { ctrlKey: true }),
    `\x1b[M${String.fromCharCode(32 + 3 + 16, 32 + 4, 32 + 7)}`,
  );
});

test('mouse motion reports encode held button or hover state', () => {
  assert.equal(encodeMouseMotion(0, 4, 7, { sgr: true }), '\x1b[<32;4;7M');
  assert.equal(encodeMouseMotion(null, 4, 7, { sgr: true }), '\x1b[<35;4;7M');
});

test('legacy mouse reports reject coordinates outside the protocol range', () => {
  assert.equal(encodeMouseButton(0, true, 224, 7), '');
  assert.equal(encodeMouseMotion(null, 4, 224), '');
});
