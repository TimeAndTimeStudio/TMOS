// Owner: Time And Time Studio
// Date: 2026-10-15 15:40 +0700

import test from 'node:test';
import assert from 'node:assert/strict';
import { Terminal, lineToHtml, charWidth, A_BOLD, A_INVERSE, A_UNDERLINE } from '../web/js/term.js';

const THEME = { defFg: 'var(--term-fg)', defBg: 'var(--term-bg)' };
const row = (term, y) => term.text(y).replace(/\s+$/, '');

test('plain text lands on the first row', () => {
  const term = new Terminal(10, 4);
  term.feed('hi');
  assert.equal(row(term, 0), 'hi');
  assert.equal(term.x, 2);
  assert.equal(term.y, 0);
});

test('CR returns to column zero and LF moves down', () => {
  const term = new Terminal(10, 4);
  term.feed('ab\r\ncd');
  assert.equal(row(term, 0), 'ab');
  assert.equal(row(term, 1), 'cd');
  assert.equal(term.x, 2);
  assert.equal(term.y, 1);
});

test('backspace moves the cursor back', () => {
  const term = new Terminal(10, 4);
  term.feed('abc\b\b');
  assert.equal(term.x, 1);
  term.feed('Z');
  assert.equal(row(term, 0), 'aZc');
});

test('autowrap moves the overflow onto the next row', () => {
  const term = new Terminal(5, 4);
  term.feed('abcde');
  assert.equal(row(term, 0), 'abcde');
  assert.equal(term.x, 4);
  assert.equal(term.wrapPending, true);
  term.feed('f');
  assert.equal(row(term, 1), 'f');
  assert.equal(term.x, 1);
});

test('SGR sets bold and colours, reset clears them', () => {
  const term = new Terminal(10, 4);
  term.feed('\x1b[1;31mX\x1b[0mY');
  const boldRed = term.screen.lines[0][0];
  assert.ok(boldRed.a & A_BOLD);
  assert.equal(boldRed.f, 1);
  const plain = term.screen.lines[0][1];
  assert.equal(plain.a, 0);
  assert.equal(plain.f, null);
});

test('empty SGR resets attributes and colours like SGR zero', () => {
  const term = new Terminal(20, 4);
  term.feed('\x1b[1;7;31;44mA\x1b[mB');
  assert.equal(term.screen.lines[0][1].a, 0);
  assert.equal(term.screen.lines[0][1].f, null);
  assert.equal(term.screen.lines[0][1].b, null);
});

test('nano sgr0 leaves white inverse backgrounds only on shortcut keys', () => {
  const term = new Terminal(40, 4);
  term.feed('\x1b[7m^G\x1b(B\x1b[m Help    \x1b[7m^O\x1b(B\x1b[m Write Out');
  const line = term.screen.lines[0];
  assert.deepEqual(line.flatMap((cell, x) => cell.a & A_INVERSE ? [x] : []), [0, 1, 11, 12]);
  const html = lineToHtml(line, THEME);
  assert.equal((html.match(/class="bg"/g) ?? []).length, 2);
  assert.equal((html.match(/width:calc\(var\(--col-w\) \* 2\);background:var\(--term-fg\)/g) ?? []).length, 2);
});

test('SGR 256-colour and truecolour forms both parse', () => {
  const term = new Terminal(10, 4);
  term.feed('\x1b[38;5;196mA\x1b[38;2;10;20;30mB\x1b[48:2::7:8:9mC');
  assert.equal(term.screen.lines[0][0].f, 196);
  assert.deepEqual(term.screen.lines[0][1].f, { r: 10, g: 20, b: 30 });
  assert.deepEqual(term.screen.lines[0][2].b, { r: 7, g: 8, b: 9 });
});

test('cursor positioning and erase sequences', () => {
  const term = new Terminal(10, 4);
  term.feed('1234567890\r\n1234567890');
  term.feed('\x1b[2;3H');
  assert.equal(term.y, 1);
  assert.equal(term.x, 2);
  term.feed('\x1b[K'); // erase to end of row
  assert.equal(row(term, 1), '12');
  term.feed('\x1b[H\x1b[2J'); // home + erase display
  assert.equal(row(term, 0), '');
  assert.equal(row(term, 1), '');
  assert.equal(term.x, 0);
  assert.equal(term.y, 0);
});

test('scrolling pushes the top line into scrollback', () => {
  const term = new Terminal(10, 3);
  term.feed('1\r\n2\r\n3\r\n4');
  assert.equal(term.scrollback.length, 1);
  assert.equal(row(term, 0), '2');
  assert.equal(row(term, 2), '4');
});

test('scroll region confines scrolling', () => {
  const term = new Terminal(10, 5);
  term.feed('\x1b[2;4r'); // rows 2..4
  term.feed('\x1b[4;1H'); // bottom of the region
  term.feed('X\r\n'); // scrolls inside the region only
  assert.equal(term.top, 1);
  assert.equal(term.bottom, 3);
  assert.equal(term.scrollback.length, 0);
  assert.equal(row(term, 2), 'X'); // X rode up one line inside the region
  assert.equal(row(term, 4), ''); // row below the region untouched
});

test('alternate screen switches buffers and restores content', () => {
  const term = new Terminal(10, 4);
  term.feed('main');
  term.feed('\x1b[?1049h');
  assert.notEqual(term.screen, term.main);
  term.feed('alt');
  assert.equal(row(term, 0), 'alt');
  term.feed('\x1b[?1049l');
  assert.equal(term.screen, term.main);
  assert.equal(row(term, 0), 'main');
});

test('alternate-screen CLI rendering clears a prior command scroll region and origin mode', () => {
  const term = new Terminal(80, 24);
  term.feed('leftover from another command\x1b[5;15r\x1b[?6h');

  // Same preamble emitted by tmos-cli before it draws a multi-row progress box.
  term.feed('\x1b[?1049h\x1b[?6l\x1b[r\x1b[?25l\x1b[H\x1b[J');
  const rows = [
    '┌──────────────────────────────────────────────────────────────────────┐',
    '│ TMOS USB WRITE                                                   00:01 │',
    '├──────────────────────────────────────────────────────────────────────┤',
    '│ Progress [################----]                                  6/8 75% │',
    '├──────────────────────────────────────────────────────────────────────┤',
    '│ STEP / PROGRESS                                                STATE │',
    ...Array.from({ length: 16 }, (_, index) => `│ [ ] USB operation step ${index + 1}`),
    '└──────────────────────────────────────────────────────────────────────┘',
  ];
  rows.forEach((text, index) => term.feed(`\x1b[${index + 1};1H${text}`));

  const visible = term.alt.lines.map((line) => line.map((cell) => cell.c).join(''));
  assert.equal(term.screen, term.alt);
  assert.equal(term.originMode, false);
  assert.equal(term.top, 0);
  assert.equal(term.bottom, 23);
  assert.equal(visible.filter((text) => text.includes('USB operation step')).length, 16);
  assert.ok(!visible.some((text) => text.includes('leftover from another command')));
});

test('bracketed paste and cursor modes are tracked', () => {
  const term = new Terminal(10, 4);
  assert.equal(term.modes.bracketedPaste, false);
  term.feed('\x1b[?2004h\x1b[?25l');
  assert.equal(term.modes.bracketedPaste, true);
  assert.equal(term.modes.cursorVisible, false);
  term.feed('\x1b[?2004l\x1b[?25h');
  assert.equal(term.modes.bracketedPaste, false);
  assert.equal(term.modes.cursorVisible, true);
});

test('device attributes and cursor position report answers', () => {
  const term = new Terminal(10, 4);
  const responses = [];
  term.onResponse = (text) => responses.push(text);

  term.feed('\x1b[c');
  assert.ok(responses.includes('\x1b[?6c'));

  term.feed('\x1b[3;5H\x1b[6n');
  assert.ok(responses.includes('\x1b[3;5R'));
});

test('OSC sets the title', () => {
  const term = new Terminal(10, 4);
  const titles = [];
  term.onTitle = (title) => titles.push(title);
  term.feed('\x1b]0;hello title\x07');
  assert.equal(term.title, 'hello title');
  assert.deepEqual(titles, ['hello title']);
  term.feed('\x1b]2;other\x1b\\'); // ST terminator form
  assert.equal(term.title, 'other');
});

test('Thai combining marks ride on their base cell', () => {
  const term = new Terminal(10, 4);
  term.feed('ก่'); // ก + ไม้เอก
  assert.equal(term.screen.lines[0][0].c, 'ก่');
  assert.equal(term.x, 1);
  assert.equal(charWidth(0x0e01), 1);
  assert.equal(charWidth(0x0e48), 0);
  assert.equal(charWidth(0x3042), 2); // あ
});

test('wide characters occupy two cells', () => {
  const term = new Terminal(10, 4);
  term.feed('あ');
  assert.equal(term.x, 2);
  assert.equal(term.screen.lines[0][0].c, 'あ');
  assert.equal(term.screen.lines[0][1].spacer, true);
  // overwriting the second half clears the pair
  term.feed('\x1b[1;2HX');
  assert.equal(term.screen.lines[0][0].c, ' ');
  assert.equal(term.screen.lines[0][1].c, 'X');
});

test('insert and delete characters shift the row', () => {
  const term = new Terminal(10, 4);
  term.feed('abcdef\x1b[1;3H');
  term.feed('\x1b[2@'); // insert two blanks at column 3
  assert.equal(row(term, 0), 'ab  cdef');
  term.feed('\x1b[2P'); // delete them again
  assert.equal(row(term, 0), 'abcdef');
});

test('erase uses the current background colour', () => {
  const term = new Terminal(10, 4);
  term.feed('\x1b[44m\x1b[2J');
  assert.equal(term.screen.lines[0][0].b, 4);
});

test('resize shrinks and grows the grid', () => {
  const term = new Terminal(10, 5);
  term.feed('one\r\ntwo\r\nthree\r\nfour\r\nfive');
  assert.equal(term.scrollback.length, 0);

  term.resize(6, 3);
  assert.equal(term.cols, 6);
  assert.equal(term.rows, 3);
  assert.ok(term.scrollback.length > 0, 'dropped rows land in scrollback');
  assert.ok(term.screen.lines.every((line) => line.length === 6));

  term.resize(12, 8);
  assert.equal(term.cols, 12);
  assert.equal(term.rows, 8);
  assert.ok(term.screen.lines.every((line) => line.length === 12));
});

test('full reset clears the screen and modes', () => {
  const term = new Terminal(10, 4);
  term.feed('\x1b[1;31mstuff\x1b[?7l');
  assert.equal(term.modes.autoWrap, false);
  term.feed('\x1bc');
  assert.equal(term.modes.autoWrap, true);
  assert.equal(term.attrs, 0);
  assert.equal(row(term, 0), '');
});

test('lineToHtml renders one block per cell and groups styles', () => {
  const term = new Terminal(10, 4);
  term.feed('\x1b[1;31mab\x1b[0mcd');
  const html = lineToHtml(term.screen.lines[0], THEME);
  const strip = html.replace(/<[^>]+>/g, '');

  assert.equal(strip, 'abcd');
  assert.match(html, /font-weight:700/);
  assert.match(html, /color:var\(--t9\)/); // bold + red → bright red
  assert.equal((html.match(/class="c"/g) ?? []).length, 4, 'each visible cell is its own fixed-width block');
  assert.match(html, /<span style="[^"]*"><span class="c" data-col="0">a<\/span>/, 'styled run wraps its cells');
  assert.ok(html.endsWith('<span class="c" data-col="3">d</span>'), 'trailing default cells keep their blocks, not a bare tail');
});

test('lineToHtml trims default blanks but keeps styled ones', () => {
  const term = new Terminal(10, 4);
  term.feed('ab');
  const plain = lineToHtml(term.screen.lines[0], THEME);
  assert.equal(plain.replace(/<[^>]+>/g, ''), 'ab', 'default trailing blanks are dropped');

  const blue = new Terminal(10, 4);
  blue.feed('\x1b[44m  ');
  const styled = lineToHtml(blue.screen.lines[0], THEME);
  assert.match(styled, /background:var\(--t4\)/, 'a coloured run survives to the right edge');
  assert.equal(styled.replace(/<[^>]+>/g, '').length, 2);
});

test('lineToHtml marks wide characters with the doubled cell class', () => {
  const term = new Terminal(10, 4);
  term.feed('あx');
  const html = lineToHtml(term.screen.lines[0], THEME);
  assert.match(html, /<span class="c w2" data-col="0">あ<\/span>/);
  assert.match(html, /<span class="c" data-col="2">x<\/span>/);
  assert.equal(html.replace(/<[^>]+>/g, ''), 'あx');
});

test('lineToHtml escapes markup and honours inverse', () => {
  const term = new Terminal(10, 4);
  term.feed('<b>&');
  const html = lineToHtml(term.screen.lines[0], THEME);
  assert.equal(html.replace(/<[^>]+>/g, ''), '&lt;b&gt;&amp;');

  const inverted = new Terminal(4, 2);
  inverted.feed('\x1b[7;31;44mX');
  const inverseHtml = lineToHtml(inverted.screen.lines[0], THEME);
  assert.match(inverseHtml, /color:var\(--t4\)/); // fg became the blue bg
  assert.match(inverseHtml, /background:var\(--t1\)/);
  assert.ok(inverted.screen.lines[0][0].a & A_INVERSE);
});

test('underline attribute reaches the rendered style', () => {
  const term = new Terminal(4, 2);
  term.feed('\x1b[4mQ');
  const html = lineToHtml(term.screen.lines[0], THEME);
  assert.match(html, /text-decoration:underline/);
  assert.ok(term.screen.lines[0][0].a & A_UNDERLINE);
});

test('block and border glyphs use cell geometry while retaining copyable text', () => {
  const term = new Terminal(12, 4);
  term.feed('█▀▄▏┌─┐');
  const html = lineToHtml(term.screen.lines[0], THEME);
  assert.equal(html.replace(/<[^>]+>/g, ''), '█▀▄▏┌─┐');
  assert.equal((html.match(/<svg /g) ?? []).length, 7);
  assert.match(html, /<rect x="0" y="0" width="8" height="8"/);
  assert.match(html, /<rect x="0" y="4" width="8" height="4"/);
  assert.match(html, /preserveAspectRatio="none"/);
});

test('foreground and dim changes share one continuous background rectangle', () => {
  const term = new Terminal(10, 4);
  term.feed('\x1b[44;31mA\x1b[32mB\x1b[2mC');
  const html = lineToHtml(term.screen.lines[0], THEME);
  assert.equal((html.match(/class="bg"/g) ?? []).length, 1);
  assert.match(html, /width:calc\(var\(--col-w\) \* 3\);background:var\(--t4\)/);
  assert.match(html, /opacity:\.65;color:var\(--t2\)/);
});

test('box borders do not infer background from neighboring cells', () => {
  const term = new Terminal(8, 2);
  term.feed('┌\x1b[44m   \x1b[0m┐');
  const html = lineToHtml(term.screen.lines[0], THEME);
  assert.equal((html.match(/class="bg"/g) ?? []).length, 1);
  assert.match(html, /left:calc\(var\(--col-w\) \* 1\);width:calc\(var\(--col-w\) \* 3\);background:var\(--t4\)/);
  assert.doesNotMatch(html, /top:\d+%;height:/);
  assert.match(html, /<svg /);
});

test('ncurses DEC graphics designation produces connected border characters', () => {
  const term = new Terminal(12, 4);
  term.feed('\x1b(0lqqk\x1b(B A');
  assert.equal(row(term, 0), '┌──┐ A');
  term.feed('\x1b)0\x0ex\x0fq');
  assert.equal(row(term, 0), '┌──┐ A│q');
});

test('shrinking height adjusts the active cursor once and preserves full scroll region', () => {
  const term = new Terminal(10, 6);
  term.feed('1\r\n2\r\n3\r\n4\r\n5\r\n6');
  term.resize(10, 4);
  assert.equal(term.y, 3);
  assert.equal(term.bottom, 3);
  assert.equal(row(term, 3), '6');
  term.feed('\r\n7');
  assert.equal(row(term, 3), '7');
  assert.equal(term.scrollback.length, 3);
  term.resize(10, 8);
  assert.equal(term.bottom, 7);
});

test('resizing an alternate screen keeps TUI output out of shell history', () => {
  const term = new Terminal(10, 6);
  term.feed('shell\x1b[?1049h\x1b[6;1HTUI');
  term.resize(10, 4);
  assert.equal(term.y, 3);
  assert.equal(row(term, 3), 'TUI');
  assert.equal(term.scrollback.length, 0);
  term.feed('\x1b[?1049l');
  assert.equal(row(term, 0), 'shell');
  assert.equal(term.y, 0);
  assert.equal(term.x, 5);
});

test('TUI mouse wheel protocol modes reset with the terminal', () => {
  const term = new Terminal(10, 4);
  term.feed('\x1b[?1002h\x1b[?1006h');
  assert.equal(term.modes.mouseTracking, 1002);
  assert.equal(term.modes.mouseSgr, true);
  term.feed('\x1b[?1002l');
  assert.equal(term.modes.mouseTracking, 0);
  term.feed('\x1bc');
  assert.equal(term.modes.mouseSgr, false);
});
