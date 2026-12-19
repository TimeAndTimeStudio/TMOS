'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawn, spawnSync } = require('node:child_process');

const ROOT = path.resolve(__dirname, '..');
const TEMP = fs.mkdtempSync(path.join(os.tmpdir(), 'tmos-cli-renderer-'));
const CLI = path.join(TEMP, 'tmos-cli');
const PTY = path.join(TEMP, 'pty-fixture');
const compiled = spawnSync('cc', ['-std=c17', '-Wall', '-Wextra', '-Werror', '-O2', '-o', CLI,
  path.join(ROOT, 'build/tmos-cli.c'), path.join(ROOT, 'build/cli_core.c')], { encoding: 'utf8' });
if (compiled.error) throw compiled.error;
assert.equal(compiled.status, 0, compiled.stderr);
const compiledPty = spawnSync('cc', ['-std=c17', '-Wall', '-Wextra', '-Werror', '-O2', '-o', PTY,
  path.join(__dirname, 'pty-fixture.c'), '-lutil'], { encoding: 'utf8' });
if (compiledPty.error) throw compiledPty.error;
assert.equal(compiledPty.status, 0, compiledPty.stderr);
test.after(() => fs.rmSync(TEMP, { recursive: true, force: true }));

function shellQuote(value) { return `'${String(value).replaceAll("'", "'\\''")}'`; }
function stripAnsi(value) { return value.replace(/\x1b\[[0-?]*[ -/]*[@-~]/g, '').replace(/\x1b\][^\x07]*(?:\x07|\x1b\\)/g, ''); }

async function render(rows, columns, { ascii = false, noAttr = false, resizeTo = null, exerciseInput = false } = {}) {
  const data = path.join(TEMP, `data-${rows}x${columns}-${ascii}-${noAttr}`);
  fs.mkdirSync(data, { recursive: true });
  const script = path.join(TEMP, `fixture-${rows}x${columns}-${ascii}-${noAttr}.sh`);
  fs.writeFileSync(script, [
    '#!/usr/bin/env bash', 'set -Eeuo pipefail', `cli=${shellQuote(CLI)}`,
    'events=$TMOS_CLI_EVENT_FILE',
    '"$cli" event --events "$events" --kind plan_stage --id check --label "Check host"',
    '"$cli" event --events "$events" --kind plan_stage --id write --label "Write installer image"',
    '"$cli" event --events "$events" --kind plan_lock',
    '"$cli" event --events "$events" --kind stage --id check --label "Check host" --state RUN',
    '"$cli" event --events "$events" --kind stage --id check --label "" --state DONE',
    '"$cli" event --events "$events" --kind stage --id write --label "Write installer image" --state RUN',
    '"$cli" event --events "$events" --kind phase --stage-id write --phase-id bytes --label "Write bytes" --weight 1',
    '"$cli" event --events "$events" --kind progress --stage-id write --phase-id bytes --completed 8 --total 100 --unit bytes --source fixture',
    "printf 'RENDERER_SENTINEL_71c3\\n'", `sleep ${resizeTo ? '0.7' : '0.25'}`,
    '"$cli" event --events "$events" --kind stage --id write --label "" --state DONE',
  ].join('\n') + '\n', { mode: 0o755 });
  const env = { ...process.env, TMOS_SOURCE_ROOT: ROOT, TMOS_DATA_ROOT: data,
    TMOS_CLI_MODE: 'box', TMOS_CLI_OWNER: 'TMOS', TMOS_CLI_OPERATION: 'renderer-test',
    TERM: 'xterm-256color', LC_ALL: ascii ? 'C' : 'C.UTF-8' };
  if (noAttr) env.NO_ATTR = '1';
  const command = `stty rows ${rows} cols ${columns}; exec env ${Object.entries(env)
    .filter(([key]) => ['TMOS_SOURCE_ROOT', 'TMOS_DATA_ROOT', 'TMOS_CLI_MODE', 'TMOS_CLI_OWNER', 'TMOS_CLI_OPERATION', 'TERM', 'LC_ALL', 'NO_ATTR'].includes(key))
    .map(([key, value]) => `${key}=${shellQuote(value)}`).join(' ')} ${shellQuote(CLI)} run --title 'NATIVE BOX TEST' --root ${shellQuote(ROOT)} --sudo=none -- ${shellQuote(script)}`;
  const ptyArgs = [String(rows), String(columns), command];
  if (resizeTo) ptyArgs.push(`${resizeTo[0]}x${resizeTo[1]}`);
  const child = spawn(PTY, ptyArgs, { stdio: ['pipe', 'pipe', 'pipe'], env });
  let output = '', stderr = '', closedPrompt = false, closedBeforeEnter = false, enterSent = false;
  child.stdout.setEncoding('utf8'); child.stderr.setEncoding('utf8');
  child.stdout.on('data', chunk => {
    output += chunk;
    if (!closedPrompt && output.includes('Press Enter to close this screen')) {
      closedPrompt = true;
      if (exerciseInput) {
        child.stdin.write('\x1b[A\x1b[<64;4;4Mxyz');
        setTimeout(() => { enterSent = true; child.stdin.write('\r'); }, 200);
      } else { enterSent = true; child.stdin.write('\r'); }
    }
  });
  child.stderr.on('data', chunk => { stderr += chunk; });
  const status = await new Promise((resolve, reject) => {
    child.once('error', reject);
    child.once('close', code => { if (exerciseInput && !enterSent) closedBeforeEnter = true; resolve(code); });
    const timer = setTimeout(() => { child.kill('SIGKILL'); reject(new Error('renderer fixture timed out')); }, 10000);
    child.once('close', () => clearTimeout(timer));
  });
  const rendered = stripAnsi(output);
  assert.equal(status, 0, `${rendered}\n${stderr}`);
  assert.ok(closedPrompt, rendered);
  assert.equal(closedBeforeEnter, false, 'keyboard and mouse input must not close the completed screen before Enter');
  assert.match(rendered, /NATIVE BOX TEST/);
  assert.match(rendered, /STEP \/ PROGRESS/);
  assert.match(rendered, /Write installer image/);
  assert.match(rendered, /100%/);
  assert.doesNotMatch(rendered, /RENDERER_SENTINEL_71c3|Ctrl\+C/);
  assert.doesNotMatch(output, /\x1b\[(?:3[0-9]|4[0-9]);/);
  assert.doesNotMatch(output, /\x1b\[(?:38|48);/);
  const cursorHidden = output.lastIndexOf('\x1b[?25l');
  const cursorShown = output.lastIndexOf('\x1b[?25h');
  const bottomLeft = output.lastIndexOf(`\x1b[${rows};1H`);
  assert.ok(cursorHidden >= 0 && bottomLeft > cursorHidden && cursorShown > bottomLeft,
    'renderer must hide only while drawing, then restore cursor visibility at bottom-left');
  assert.equal((output.match(/Full log:/g) || []).length, 1);
  assert.doesNotMatch(output, /Run metadata:|Output: /);
  if (noAttr) assert.doesNotMatch(output, /\x1b\[1m/);
  const borders = rendered.split('\n').filter(line => line.trimStart().startsWith(ascii ? '+' : '┌'));
  assert.ok(borders.length, rendered);
  assert.equal([...borders[0].trim()].length, Math.min(72, columns - 2));
  assert.ok([...borders[0].trim()].length <= columns);
  const bars = rendered.split('\n').map(line => line.search(/\[[#-]{12}\]/)).filter(index => index >= 0);
  assert.ok(bars.length >= 1, rendered);
  const logRoot = path.join(data, 'log', 'TMOS', 'renderer-test');
  const log = fs.readFileSync(path.join(logRoot, fs.readdirSync(logRoot)[0], 'output.log'), 'utf8');
  assert.match(log, /RENDERER_SENTINEL_71c3/);
  return { rendered, output };
}

test('native renderer fits requested terminal widths, ASCII fallback, and NO_ATTR', async () => {
  await render(24, 80);
  await render(21, 93);
  await render(14, 64);
  await render(24, 80, { ascii: true });
  await render(24, 80, { noAttr: true });
  await render(24, 80, { exerciseInput: true });
});

test('renderer keeps a partially registered plan hidden until plan_lock', async () => {
  const data = path.join(TEMP, 'pending-plan-data');
  fs.mkdirSync(data, { recursive: true });
  const firstRegistered = path.join(TEMP, 'pending-plan-first');
  const planLocked = path.join(TEMP, 'pending-plan-locked');
  const script = path.join(TEMP, 'pending-plan.sh');
  fs.writeFileSync(script, [
    '#!/usr/bin/env bash', 'set -Eeuo pipefail', `cli=${shellQuote(CLI)}`,
    'events=$TMOS_CLI_EVENT_FILE',
    '"$cli" event --events "$events" --kind plan_stage --id first --label "First planned app"',
    `touch ${shellQuote(firstRegistered)}`,
    'sleep 0.8',
    '"$cli" event --events "$events" --kind plan_stage --id second --label "Second planned app"',
    'sleep 0.2',
    '"$cli" event --events "$events" --kind plan_lock',
    `touch ${shellQuote(planLocked)}`,
    'sleep 0.3',
    '"$cli" event --events "$events" --kind stage --id first --label "First planned app" --state RUN',
    '"$cli" event --events "$events" --kind stage --id first --label "" --state DONE',
    '"$cli" event --events "$events" --kind stage --id second --label "Second planned app" --state RUN',
    '"$cli" event --events "$events" --kind stage --id second --label "" --state DONE',
  ].join('\n') + '\n', { mode: 0o755 });
  const env = { ...process.env, TMOS_SOURCE_ROOT: ROOT, TMOS_DATA_ROOT: data,
    TMOS_CLI_MODE: 'box', TMOS_CLI_OWNER: 'TMOS', TMOS_CLI_OPERATION: 'plan-test',
    TERM: 'xterm-256color', LC_ALL: 'C.UTF-8' };
  const command = `stty rows 24 cols 80; exec env ${Object.entries(env)
    .filter(([key]) => ['TMOS_SOURCE_ROOT', 'TMOS_DATA_ROOT', 'TMOS_CLI_MODE', 'TMOS_CLI_OWNER', 'TMOS_CLI_OPERATION', 'TERM', 'LC_ALL'].includes(key))
    .map(([key, value]) => `${key}=${shellQuote(value)}`).join(' ')} ${shellQuote(CLI)} run --title 'LOCKED PLAN TEST' --root ${shellQuote(ROOT)} --sudo=none -- ${shellQuote(script)}`;
  const child = spawn(PTY, ['24', '80', command], { stdio: ['pipe', 'pipe', 'pipe'], env });
  let output = '', beforeLock = '', enterSent = false;
  child.stdout.setEncoding('utf8');
  child.stdout.on('data', chunk => {
    output += chunk;
    if (!enterSent && output.includes('Press Enter to close this screen')) {
      enterSent = true;
      child.stdin.write('\r');
    }
  });
  const waitFor = async (predicate, message, timeoutMs) => {
    const started = Date.now();
    while (!predicate()) {
      if (Date.now() - started > timeoutMs) throw new Error(message);
      await new Promise(resolve => setTimeout(resolve, 10));
    }
  };
  await waitFor(() => fs.existsSync(firstRegistered), 'first plan row was not registered', 5000);
  await new Promise(resolve => setTimeout(resolve, 350));
  beforeLock = output;
  assert.doesNotMatch(stripAnsi(beforeLock), /First planned app|Second planned app/,
    'the renderer must not expose the plan while registration is incomplete');
  assert.doesNotMatch(beforeLock, /\x1b\[\?1049h/,
    'the renderer must keep the terminal on its normal screen until the plan is locked');
  await waitFor(() => fs.existsSync(planLocked), 'the workflow did not lock the plan', 5000);
  await waitFor(() => stripAnsi(output).includes('Second planned app'),
    'the complete plan was not rendered after plan_lock', 5000);
  const initialPlan = stripAnsi(output.slice(beforeLock.length));
  assert.match(initialPlan, /First planned app/);
  assert.match(initialPlan, /Second planned app/);
  const status = await new Promise((resolve, reject) => {
    child.once('error', reject);
    child.once('close', code => resolve(code));
    const timer = setTimeout(() => { child.kill('SIGKILL'); reject(new Error('plan renderer timed out')); }, 10000);
    child.once('close', () => clearTimeout(timer));
  });
  const rendered = stripAnsi(output);
  assert.equal(status, 0, rendered);
  assert.ok(enterSent, rendered);
  assert.match(rendered, /First planned app/);
  assert.match(rendered, /Second planned app/);
});

async function cancelNestedWorkflowViaTty({ delayMs, repeat }) {
  const scenario = repeat ? 'repeated-cancel' : 'delayed-cancel';
  const data = path.join(TEMP, scenario);
  fs.mkdirSync(data, { recursive: true });
  const ready = path.join(data, 'ready');
  const calls = path.join(data, 'attempts');
  const interrupts = path.join(data, 'interrupts');
  const continued = path.join(data, 'continued-after-cancel');
  const worker = path.join(TEMP, `${scenario}-worker.sh`);
  fs.writeFileSync(worker, [
    '#!/usr/bin/env bash', 'set -Eeuo pipefail',
    `printf 'attempt\\n' >> ${shellQuote(calls)}`,
    ...(repeat ? [
      'count=0',
      `trap 'count=$((count + 1)); printf "%s\\n" "$count" > ${shellQuote(interrupts)}; if ((count >= 2)); then exit 130; fi' INT`,
    ] : []),
    `printf '%s\\n' "$BASHPID" > ${shellQuote(ready)}`,
    repeat ? 'while :; do sleep 0.1 || true; done' : 'sleep 60',
  ].join('\n') + '\n', { mode: 0o755 });
  const workflow = path.join(TEMP, `${scenario}-workflow.sh`);
  fs.writeFileSync(workflow, [
    '#!/usr/bin/env bash', 'set -Eeuo pipefail',
    `ROOT=${shellQuote(ROOT)}`, 'source "$ROOT/App/TMB/scripts/tma_ui.sh"',
    'tma_ui_bootstrap "WORKER BUILD" "$ROOT" "$ROOT/unused.log" "$0" "$@"',
    'tma_ui_begin "Worker build"',
    'tma_plan_singleton "action-${BASHPID}-sync" "Worker sync"',
    `tma_retry 3 60 'gclient sync' bash ${shellQuote(worker)}`,
    `touch ${shellQuote(continued)}`,
  ].join('\n') + '\n', { mode: 0o755 });
  const script = path.join(TEMP, `${scenario}-parent.sh`);
  fs.writeFileSync(script, [
    '#!/usr/bin/env bash', 'set -Eeuo pipefail',
    `ROOT=${shellQuote(ROOT)}`, 'source "$ROOT/App/TMB/scripts/tma_ui.sh"',
    'tma_ui_bootstrap "PARENT BUILD" "$ROOT" "$ROOT/unused.log" "$0" "$@"',
    'tma_ui_begin "Parent build"',
    'tma_plan_register active "Long running step"', 'tma_plan_lock',
    'tma_plan_start active "Long running step"', 'status=0',
    `tma_tool bash ${shellQuote(workflow)} || status=$?`,
    'if [[ $status == 0 ]]; then tma_plan_done active; fi',
    'exit "$status"',
  ].join('\n') + '\n', { mode: 0o755 });
  const env = { ...process.env, TMOS_SOURCE_ROOT: ROOT, TMOS_DATA_ROOT: data,
    TMOS_CLI_MODE: 'box', TMOS_CLI_OWNER: 'TMOS', TMOS_CLI_OPERATION: 'tty-cancel-test',
    TERM: 'xterm-256color', LC_ALL: 'C.UTF-8' };
  const command = `stty rows 24 cols 80; exec env ${Object.entries(env)
    .filter(([key]) => ['TMOS_SOURCE_ROOT', 'TMOS_DATA_ROOT', 'TMOS_CLI_MODE', 'TMOS_CLI_OWNER', 'TMOS_CLI_OPERATION', 'TERM', 'LC_ALL'].includes(key))
    .map(([key, value]) => `${key}=${shellQuote(value)}`).join(' ')} ${shellQuote(CLI)} run --title 'TTY CANCEL TEST' --root ${shellQuote(ROOT)} --sudo=none -- ${shellQuote(script)}`;
  const child = spawn(PTY, ['24', '80', command], { stdio: ['pipe', 'pipe', 'pipe'], env });
  let output = '', sentCancel = false, sentEnter = false, secondSent = false;
  let cancelTimer, cancelAt = 0, readyAt = 0;
  const control = setInterval(() => {
    if (!cancelTimer && fs.existsSync(ready)) {
      readyAt = Date.now();
      cancelTimer = setTimeout(() => {
        sentCancel = true;
        cancelAt = Date.now();
        child.stdin.write('\x03');
      }, delayMs);
    }
    if (repeat && sentCancel && !secondSent && fs.existsSync(interrupts) &&
        fs.readFileSync(interrupts, 'utf8').trim() === '1') {
      secondSent = true;
      child.stdin.write('\x03');
    }
  }, 20);
  child.stdout.setEncoding('utf8');
  child.stdout.on('data', chunk => {
    output += chunk;
    if (!sentEnter && output.includes('Press Enter to close this screen')) {
      sentEnter = true;
      child.stdin.write('\r');
    }
  });
  const status = await new Promise((resolve, reject) => {
    child.once('error', reject);
    child.once('close', code => resolve(code));
    const timer = setTimeout(() => {
      child.kill('SIGKILL');
      reject(new Error(`TTY cancel fixture timed out: ${stripAnsi(output).slice(-1200)}`));
    }, delayMs + 8000);
    child.once('close', () => {
      clearTimeout(timer);
      clearTimeout(cancelTimer);
      clearInterval(control);
    });
  });
  assert.equal(status, 130, stripAnsi(output));
  assert.ok(sentCancel, stripAnsi(output));
  assert.ok(sentEnter, stripAnsi(output));
  assert.match(stripAnsi(output), /exit 130/);
  assert.ok(cancelAt - readyAt >= delayMs, 'interrupt must be sent after the requested runtime');
  assert.ok(Date.now() - cancelAt < 5000, 'cancellation must not wait through the retry delay');
  assert.equal(fs.readFileSync(calls, 'utf8').trim().split('\n').length, 1, 'cancelled commands must not retry');
  assert.equal(fs.existsSync(continued), false, 'workflow must not continue after cancellation');
  if (repeat) assert.ok(secondSent, 'a second Ctrl+C must reach a child that caught the first');
}

test('Ctrl+C after 10 seconds stops nested build retry workflows immediately', async () => {
  await cancelNestedWorkflowViaTty({ delayMs: 10000, repeat: false });
});

test('repeated Ctrl+C is forwarded while cancellation is still in progress', async () => {
  await cancelNestedWorkflowViaTty({ delayMs: 200, repeat: true });
});

test('native renderer clears the previous frame after a terminal shrink', async () => {
  const { output, rendered } = await render(24, 80, { resizeTo: [24, 72] });
  const clears = (output.match(/\x1b\[H\x1b\[2J/g) || []).length;
  const widths = rendered.split('\n').filter((line) => line.trim().startsWith('┌'))
    .map((line) => [...line.trim()].length);
  assert.ok(clears >= 1 && widths.includes(70),
    `resize should clear and redraw the narrower 70-column frame; clears=${clears}, widths=${widths.join(',')}`);
});
