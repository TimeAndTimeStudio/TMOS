'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync, spawn } = require('node:child_process');

const ROOT = path.resolve(__dirname, '..');
const TEMP = fs.mkdtempSync(path.join(os.tmpdir(), 'tmos-cli-js-tests-'));
const CLI = path.join(TEMP, 'tmos-cli');
const cc = spawnSync('cc', ['-std=c17','-Wall','-Wextra','-Werror','-O2','-o',CLI,
  path.join(ROOT,'build/tmos-cli.c'),path.join(ROOT,'build/cli_core.c')], { encoding:'utf8' });
if (cc.error) throw cc.error;
assert.equal(cc.status,0,cc.stderr);
test.after(() => fs.rmSync(TEMP,{recursive:true,force:true}));

function fixture(name, contents) {
  const file = path.join(TEMP,name);
  fs.writeFileSync(file,`#!/usr/bin/env bash\nset -Eeuo pipefail\n${contents}\n`);
  fs.chmodSync(file,0o755);
  return file;
}
function envFor(label) {
  const data = path.join(TEMP,`data-${label.replace(/[^a-z0-9]/gi,'-')}`);
  fs.mkdirSync(data,{recursive:true});
  return { data, env:{...process.env,TMOS_DATA_ROOT:data,TMOS_CLI_MODE:'plain',TMOS_SOURCE_ROOT:ROOT,
    TMOS_CLI_OWNER:'TMOS',TMOS_CLI_OPERATION:'runner-test'} };
}
function logRun(data) {
  const files=[];
  for (const owner of fs.readdirSync(path.join(data,'log'))) {
    const root=path.join(data,'log',owner);
    for (const operation of fs.readdirSync(root)) {
      for (const run of fs.readdirSync(path.join(root,operation))) files.push(path.join(root,operation,run));
    }
  }
  assert.equal(files.length,1,files.join('\n'));
  return files[0];
}
test('plain success and failure keep full command output in categorized logs only', () => {
  for (const scenario of [{name:'success',code:0,tail:''},{name:'failure',code:23,tail:'exit 23'}]) {
    const {data,env}=envFor(scenario.name);
    const body=[
      `cli='${CLI}'`, 'events=$TMOS_CLI_EVENT_FILE',
      '"$cli" event --events "$events" --kind plan_stage --id fixture --label "Fixture stage"',
      '"$cli" event --events "$events" --kind plan_lock',
      '"$cli" event --events "$events" --kind stage --id fixture --label "Fixture stage" --state RUN',
      "printf 'OUT_SENTINEL_84b6\\n'", "printf 'ERR_SENTINEL_5b61\\n' >&2",
      scenario.code ? 'exit 23' : '"$cli" event --events "$events" --kind stage --id fixture --label "" --state DONE',
    ].join('\n');
    const script=fixture(`${scenario.name}.sh`,body);
    const result=spawnSync(CLI,['run','--title','RUNNER TEST','--root',TEMP,'--sudo=none','--',script],
      {encoding:'utf8',env});
    if (result.error) throw result.error;
    assert.equal(result.status,scenario.code,result.stdout+result.stderr);
    assert.match(result.stdout,/Fixture stage/);
    assert.doesNotMatch(`${result.stdout}${result.stderr}`,/OUT_SENTINEL|ERR_SENTINEL/);
    const run=logRun(data);
    const output=fs.readFileSync(path.join(run,'output.log'),'utf8');
    assert.match(output,/OUT_SENTINEL_84b6/);
    assert.match(output,/ERR_SENTINEL_5b61/);
    const metadata=JSON.parse(fs.readFileSync(path.join(run,'metadata.json'),'utf8'));
    assert.equal(metadata.exit_code,scenario.code);
    assert.equal(metadata.owner,'TMOS');
    assert.equal(metadata.operation,'runner-test');
  }
});

test('locked plan rejects changed, repeated and unknown stages without adding rows', () => {
  const {data,env}=envFor('locked');
  const script=fixture('locked.sh',[
    `cli='${CLI}'`,'events=$TMOS_CLI_EVENT_FILE',
    '"$cli" event --events "$events" --kind plan_stage --id fixed --label "Fixed heading"',
    '"$cli" event --events "$events" --kind plan_lock',
    '"$cli" event --events "$events" --kind stage --id fixed --label "Renamed heading" --state RUN',
    '"$cli" event --events "$events" --kind stage --id fixed --label "Fixed heading" --state RUN',
    '"$cli" event --events "$events" --kind stage --id fixed --label "" --state DONE',
    '"$cli" event --events "$events" --kind stage --id fixed --label "Fixed heading" --state RUN',
    '"$cli" event --events "$events" --kind stage --id ghost --label "Unknown" --state RUN',
  ].join('\n'));
  const result=spawnSync(CLI,['run','--title','LOCKED PLAN','--root',TEMP,'--',script],{encoding:'utf8',env});
  assert.equal(result.status,2,result.stdout+result.stderr);
  const metadata=JSON.parse(fs.readFileSync(path.join(logRun(data),'metadata.json'),'utf8'));
  assert.ok(metadata.plan_error_count >= 3,JSON.stringify(metadata));
  assert.equal(metadata.stages.filter((stage)=>stage.id==='ghost').length,0);
});

test('progress aggregation keeps wrapper parser percentages unless detailed child progress exists', () => {
  for (const scenario of [
    { name: 'wrapper-only', wrapper: 40, child: null, expected: 40, parser: 'dnf5', line: 'Downloading', format: '%s%%' },
    { name: 'child-detail', wrapper: 80, child: 20, expected: 20, parser: 'dnf5', line: 'Downloading', format: '%s%%' },
    { name: 'tool-percent', wrapper: 37, child: null, expected: 37, parser: 'percent', line: 'Filesystem progress', format: '%s%%' },
    { name: 'tool-items', wrapper: 3, child: null, expected: 30, parser: 'items', line: 'TMOS_CLI_PROGRESS', format: '%s/10' },
  ]) {
    const { data, env } = envFor(`progress-${scenario.name}`);
    const script = fixture(`progress-${scenario.name}.sh`, [
      `cli='${CLI}'`, 'events=$TMOS_CLI_EVENT_FILE',
      '"$cli" event --events "$events" --kind plan_stage --id root --label "Resolve packages"',
      '"$cli" event --events "$events" --kind plan_lock',
      '"$cli" event --events "$events" --kind stage --id root --label "Resolve packages" --state RUN',
      '"$cli" event --events "$events" --kind stage --id child --label "DNF transaction" --parent root --state RUN',
      ...(scenario.child === null ? [] : [
        '"$cli" event --events "$events" --kind phase --stage-id child --phase-id package-count --label "Resolved RPMs" --weight 1',
        `"$cli" event --events "$events" --kind progress --stage-id child --phase-id package-count --completed ${scenario.child} --total 100 --unit packages --source counter`,
      ]),
      `"$cli" command --events "$events" --stage-id root --phase-id wrapped-dnf --label bash --parser ${scenario.parser} -- bash -c 'printf "${scenario.line} ${scenario.format}\\n" ${scenario.wrapper}'`,
    ].join('\n'));
    const result = spawnSync(CLI, ['run', '--title', 'PROGRESS AGGREGATION', '--root', TEMP,
      '--sudo=none', '--', script], { encoding: 'utf8', env });
    if (result.error) throw result.error;
    assert.equal(result.status, 0, result.stdout + result.stderr);
    assert.match(result.stdout, new RegExp(`Resolve packages[^\\n]*${scenario.expected}%`), result.stdout);
    const output = fs.readFileSync(path.join(logRun(data), 'output.log'), 'utf8');
    assert.match(output, new RegExp(scenario.line));
  }
});

test('SquashFS progress uses its file counter and ignores compression-ratio percentages', () => {
  const { data, env } = envFor('squashfs-progress');
  const squashfs = fixture('fake-mksquashfs.sh', [
    'printf "%s\\r" "[====|] 500/1000 50%"',
    'printf "%s\\n" "Filesystem size 62.76% of uncompressed filesystem size"',
    'printf "%s\\n" "Inode table size 16.24% of uncompressed inode table size"',
    'printf "%s\\r" "[========|] 900/1000 90%"',
  ].join('\n'));
  const script = fixture('squashfs-progress.sh', [
    `cli='${CLI}'`, 'events=$TMOS_CLI_EVENT_FILE',
    '"$cli" event --events "$events" --kind plan_stage --id live-root --label "Build compressed live root"',
    '"$cli" event --events "$events" --kind plan_lock',
    '"$cli" event --events "$events" --kind stage --id live-root --label "Build compressed live root" --state RUN',
    `"$cli" command --events "$events" --stage-id live-root --phase-id squashfs --label mksquashfs --parser squashfs --unit files -- '${squashfs}'`,
    '"$cli" event --events "$events" --kind stage --id live-root --label "Build compressed live root" --state DONE',
  ].join('\n'));
  const result = spawnSync(CLI, ['run', '--title', 'SQUASHFS PROGRESS', '--root', TEMP,
    '--sudo=none', '--', script], { encoding: 'utf8', env });
  if (result.error) throw result.error;
  assert.equal(result.status, 0, result.stdout + result.stderr);
  const events = fs.readFileSync(path.join(logRun(data), 'events.jsonl'), 'utf8')
    .trim().split('\n').map(JSON.parse);
  const progress = events.filter((event) => event.kind === 'progress' && event.phase_id === 'squashfs');
  assert.deepEqual(progress.map((event) => [event.completed, event.total, event.source]), [
    [0, 1, 'subtask'], [500, 1000, 'squashfs'], [900, 1000, 'squashfs'],
    [1000, 1000, 'completed'],
  ]);
  assert.ok(progress.every((event) => event.unit === 'files'));
  const output = fs.readFileSync(path.join(logRun(data), 'output.log'), 'utf8');
  assert.match(output, /62\.76%/);
  assert.match(output, /16\.24%/);
});

test('SquashFS -info records advance the configured file counter during compression', () => {
  const { data, env } = envFor('squashfs-info-progress');
  const squashfs = fixture('fake-mksquashfs-info.sh', [
    'printf "%s\\n" "directory /" "file /first" "symbolic link /second" "file /third"',
    'printf "%s\\n" "Filesystem size 71.25% of uncompressed filesystem size"',
  ].join('\n'));
  const script = fixture('squashfs-info-progress.sh', [
    `cli='${CLI}'`, 'events=$TMOS_CLI_EVENT_FILE',
    '"$cli" event --events "$events" --kind plan_stage --id usb --label "Assemble UEFI USB image"',
    '"$cli" event --events "$events" --kind plan_lock',
    '"$cli" event --events "$events" --kind stage --id usb --label "Assemble UEFI USB image" --state RUN',
    `TMOS_CLI_PROGRESS_TOTAL=4 "$cli" command --events "$events" --stage-id usb --phase-id squashfs --label mksquashfs --parser squashfs-info --unit files --reuse-phase -- '${squashfs}'`,
    '"$cli" event --events "$events" --kind stage --id usb --label "" --state DONE',
  ].join('\n'));
  const result = spawnSync(CLI, ['run', '--title', 'SQUASHFS INFO PROGRESS', '--root', TEMP,
    '--sudo=none', '--', script], { encoding: 'utf8', env });
  if (result.error) throw result.error;
  assert.equal(result.status, 0, result.stdout + result.stderr);
  const events = fs.readFileSync(path.join(logRun(data), 'events.jsonl'), 'utf8')
    .trim().split('\n').map(JSON.parse);
  const progress = events.filter((event) => event.kind === 'progress' && event.phase_id === 'squashfs');
  assert.deepEqual(progress.map((event) => [event.completed, event.total, event.source]), [
    [0, 4, 'counter'], [1, 4, 'squashfs-info'], [2, 4, 'squashfs-info'],
    [3, 4, 'squashfs-info'], [4, 4, 'squashfs-info'], [4, 4, 'completed'],
  ]);
  const output = fs.readFileSync(path.join(logRun(data), 'output.log'), 'utf8');
  assert.match(output, /directory \/\nfile \/first/);
  assert.match(output, /71\.25%/);
  assert.doesNotMatch(result.stdout, /directory \/|file \/first|71\.25%/);
});

test('DNF package download progress counts completed RPM rows against the resolved package total', () => {
  const { data, env } = envFor('dnf-package-progress');
  const dnf = fixture('fake-dnf-download.sh', [
    `printf '%s\\n' 'Fedora 44 - Updates 100% | 1.0 KiB/s | 1.0 KiB | 00m01s'`,
    `printf '%s\\n' 'Downloading Packages:'`,
    `printf '%s\\r' ' alpha-1.0-1.fc44.x86_64  35% | 1.0 MiB/s | 350.0 KiB | 00m01s'`,
    `printf '%s\\n' ' alpha-1.0-1.fc44.x86_64 100% | 1.0 MiB/s | 1.0 MiB | 00m01s'`,
    `printf '%s\\n' ' alpha-1.0-1.fc44.x86_64 100% | 1.0 MiB/s | 1.0 MiB | 00m01s'`,
    `printf '%s\\n' ' beta-1.0-1.fc44.noarch 100% | 1.0 MiB/s | 1.0 MiB | 00m01s'`,
  ].join('\n'));
  const script = fixture('dnf-package-progress.sh', [
    `cli='${CLI}'`, 'events=$TMOS_CLI_EVENT_FILE',
    '"$cli" event --events "$events" --kind plan_stage --id resolve --label "Resolve installer packages"',
    '"$cli" event --events "$events" --kind plan_lock',
    '"$cli" event --events "$events" --kind stage --id resolve --label "Resolve installer packages" --state RUN',
    `TMOS_CLI_PROGRESS_TOTAL=3 "$cli" command --events "$events" --stage-id resolve --phase-id dnf-download --label dnf5 --parser dnf5-packages --unit packages --reuse-phase -- '${dnf}'`,
    '"$cli" event --events "$events" --kind stage --id resolve --label "" --state DONE',
  ].join('\n'));
  const result = spawnSync(CLI, ['run', '--title', 'DNF PACKAGE PROGRESS', '--root', TEMP,
    '--sudo=none', '--', script], { encoding: 'utf8', env });
  if (result.error) throw result.error;
  assert.equal(result.status, 0, result.stdout + result.stderr);
  const events = fs.readFileSync(path.join(logRun(data), 'events.jsonl'), 'utf8')
    .trim().split('\n').map(JSON.parse);
  const progress = events.filter((event) => event.kind === 'progress' && event.phase_id === 'dnf-download');
  assert.deepEqual(progress.map((event) => [event.completed, event.total, event.source]), [
    [0, 3, 'counter'], [1, 3, 'dnf5-packages'], [2, 3, 'dnf5-packages'],
    [3, 3, 'completed'],
  ]);
  const output = fs.readFileSync(path.join(logRun(data), 'output.log'), 'utf8');
  assert.match(output, /Fedora 44 - Updates 100%/);
  assert.doesNotMatch(result.stdout, /Fedora 44 - Updates|Downloading Packages|alpha-1\.0/);
});

test('fixed phase plans exclude nested work, wrapper output and retain checksum phases', () => {
  const binary = path.join(TEMP, 'test-cli-progress');
  const compiled = spawnSync('cc', ['-std=c17', '-Wall', '-Wextra', '-Werror', '-O2',
    '-o', binary, path.join(ROOT, 'tests/test-cli-progress.c'), path.join(ROOT, 'build/cli_core.c')], { encoding: 'utf8' });
  if (compiled.error) throw compiled.error;
  assert.equal(compiled.status, 0, compiled.stderr);
  const result = spawnSync(binary, [], { encoding: 'utf8' });
  if (result.error) throw result.error;
  assert.equal(result.status, 0, result.stdout + result.stderr);
});

test('dracut module lines advance a pre-counted phase', () => {
  const { data, env } = envFor('dracut-progress');
  const script = fixture('dracut-progress.sh', [
    `cli='${CLI}'`, 'events=$TMOS_CLI_EVENT_FILE',
    '"$cli" event --events "$events" --kind plan_stage --id initrd --label "Build initramfs"',
    '"$cli" event --events "$events" --kind plan_lock',
    '"$cli" event --events "$events" --kind stage --id initrd --label "Build initramfs" --state RUN',
    'TMOS_CLI_PROGRESS_TOTAL=3 "$cli" command --events "$events" --stage-id initrd --phase-id initrd-dracut --label dracut --parser dracut --unit items --reuse-phase -- bash -c \'printf "*** Including module: base\\n*** Including module: systemd\\n*** Including module: plymouth\\n"\'',
    '"$cli" event --events "$events" --kind stage --id initrd --label "" --state DONE',
  ].join('\n'));
  const result = spawnSync(CLI, ['run', '--title', 'DRACUT PROGRESS', '--root', TEMP,
    '--sudo=none', '--', script], { encoding: 'utf8', env });
  if (result.error) throw result.error;
  const run = logRun(data);
  const progress = fs.readFileSync(path.join(run, 'events.jsonl'), 'utf8').trim()
    .split('\n').map(JSON.parse)
    .filter((event) => event.kind === 'progress' && event.phase_id === 'initrd-dracut');
  assert.ok(progress.some((event) => event.source === 'dracut' && event.completed === 3 && event.total === 3));
});

test('USB image workflow preserves the Node interpreter after progress arguments', (t) => {
  for (const tool of ['parted', 'mformat', 'mcopy']) {
    const available = spawnSync('bash', ['-c', 'command -v "$1"', 'bash', tool]);
    if (available.error) throw available.error;
    if (available.status !== 0) { t.skip(`${tool} is not available`); return; }
  }
  const invocation = fs.readFileSync(path.join(ROOT, 'build/build-usb.sh'), 'utf8')
    .match(/^tma_tool_progress usb-image[^\n]*\\\n[^\n]+/m)?.[0];
  assert.ok(invocation, 'USB image progress invocation was not found');
  const { data, env } = envFor('usb-image-command');
  const stage = path.join(TEMP, 'usb-fat-stage');
  const image = path.join(TEMP, 'usb-image-command.img');
  fs.mkdirSync(path.join(stage, 'EFI', 'BOOT'), { recursive: true });
  fs.writeFileSync(path.join(stage, 'EFI', 'BOOT', 'fixture.txt'), 'USB fixture\n');
  fs.writeFileSync(path.join(stage, 'payload.txt'), 'Payload fixture\n');
  fs.writeFileSync(path.join(stage, 'media.squashfs'), Buffer.alloc(17 * 1024 * 1024, 0x5a));
  const script = fixture('usb-image-command.sh', [
    'ROOT=$TEST_REPO_ROOT; FAT_STAGE=$TEST_FAT_STAGE; IMAGE=$TEST_IMAGE',
    'source "$ROOT/App/TMB/scripts/tma_ui.sh"',
    `cli='${CLI}'`, 'events=$TMOS_CLI_EVENT_FILE',
    '"$cli" event --events "$events" --kind plan_stage --id usb --label "Assemble USB image"',
    '"$cli" event --events "$events" --kind plan_lock',
    '"$cli" event --events "$events" --kind stage --id usb --label "Assemble USB image" --state RUN',
    'export TMOS_CLI_CURRENT_STAGE=usb',
    invocation,
    '"$cli" event --events "$events" --kind stage --id usb --label "" --state DONE',
  ].join('\n'));
  const result = spawnSync(CLI, ['run', '--title', 'USB IMAGE COMMAND', '--root', TEMP,
    '--sudo=none', '--', script], { encoding: 'utf8', env: { ...env, TMOS_CLI_BIN: CLI,
    TEST_REPO_ROOT: ROOT, TEST_FAT_STAGE: stage, TEST_IMAGE: image } });
  if (result.error) throw result.error;
  const run = logRun(data);
  const output = fs.readFileSync(path.join(run, 'output.log'), 'utf8');
  assert.equal(result.status, 0, result.stdout + result.stderr + output);
  const checked = spawnSync(process.execPath, [path.join(ROOT, 'build/usb-image.cjs'), 'check', image], { encoding: 'utf8' });
  if (checked.error) throw checked.error;
  assert.equal(checked.status, 0, checked.stderr);
  assert.equal(JSON.parse(checked.stdout).filesystem, 'FAT32');
  const progress = fs.readFileSync(path.join(run, 'events.jsonl'), 'utf8').trim()
    .split('\n').map(JSON.parse).filter((event) => event.kind === 'progress' && event.phase_id === 'usb-image');
  assert.ok(progress.some((event) => event.source === 'items' && event.completed > 0));
  assert.ok(progress.length >= 8, 'large payload should emit multiple byte-progress updates');
  assert.ok(progress.every((event) => event.unit === 'bytes'));
  assert.ok(progress.some((event) => event.completed > 8 * 1024 * 1024));
  assert.equal(progress.at(-1).completed, progress.at(-1).total);
  assert.match(output, /Built USB image:/);
});

test('nested shell scopes close successful and exec children without leaving RUN stages', () => {
  const { data, env: baseEnv } = envFor('nested-scopes');
  const env = { ...baseEnv, TMOS_CLI_BIN: CLI };
  const child = fixture('scoped-child.sh', [
    `ROOT='${ROOT}'`, 'source "$ROOT/App/TMB/scripts/tma_ui.sh"',
    'tma_ui_bootstrap CHILD "$ROOT" "$ROOT/legacy.log" "$0" "$@"',
    'tma_ui_begin "Child"', "trap 'printf \"CLEANUP_SENTINEL\\n\"' EXIT",
    "tma_stage_start child-first 'Child first step'", 'tma_stage_done child-first',
    "tma_stage_start child-last 'Child final step'", "printf 'CHILD_OUTPUT_SENTINEL\\n'",
  ].join('\n'));
  const execChild = fixture('scoped-exec-child.sh', [
    `ROOT='${ROOT}'`, 'source "$ROOT/App/TMB/scripts/tma_ui.sh"',
    'tma_ui_bootstrap EXEC_CHILD "$ROOT" "$ROOT/legacy.log" "$0" "$@"',
    'tma_ui_begin "Exec child"', "tma_stage_start exec-last 'Exec final step'",
    "exec /bin/bash -c 'printf EXEC_OUTPUT_SENTINEL\\n'",
  ].join('\n'));
  const parent = fixture('scoped-parent.sh', [
    `ROOT='${ROOT}'`, 'source "$ROOT/App/TMB/scripts/tma_ui.sh"',
    'tma_ui_bootstrap PARENT "$ROOT" "$ROOT/legacy.log" "$0" "$@"',
    'tma_ui_begin "Parent"', "tma_plan_singleton parent-work 'Parent step'",
    'bash "$1"', 'tma_stage_done parent-work', 'bash "$2"',
  ].join('\n'));
  const result = spawnSync(CLI, ['run', '--title', 'NESTED TEST', '--root', ROOT,
    '--sudo=none', '--', parent, child, execChild], { encoding: 'utf8', env });
  if (result.error) throw result.error;
  assert.equal(result.status, 0, result.stdout + result.stderr);
  assert.doesNotMatch(`${result.stdout}${result.stderr}`, /CHILD_OUTPUT_SENTINEL|EXEC_OUTPUT_SENTINEL/);
  const run = logRun(data);
  const events = fs.readFileSync(path.join(run, 'events.jsonl'), 'utf8').trim().split('\n').map(JSON.parse);
  const metadata = JSON.parse(fs.readFileSync(path.join(run, 'metadata.json'), 'utf8'));
  const states = Object.fromEntries(events.filter((event) => event.kind === 'stage').map((event) => [event.id, event.state]));
  assert.equal(states['child-first'], 'DONE');
  assert.equal(states['child-last'], 'DONE');
  assert.equal(states['exec-last'], 'DONE');
  assert.equal(states['parent-work'], 'DONE');
  assert.ok(metadata.scopes.some((scope) => scope.entry === child && scope.exit_code === 0));
  assert.ok(metadata.scopes.some((scope) => scope.entry === execChild && scope.exit_code === 0));
  assert.match(fs.readFileSync(path.join(run, 'output.log'), 'utf8'), /CLEANUP_SENTINEL/);
  assert.equal(Object.values(states).includes('RUN'), false);
});

test('sudo policy defaults to none and an explicit required policy reaches sudo before work', () => {
  const bin = path.join(TEMP, 'fake-bin');
  fs.mkdirSync(bin, { recursive: true });
  const calls = path.join(TEMP, 'sudo-calls.log');
  const fakeSudo = path.join(bin, 'sudo');
  fs.writeFileSync(fakeSudo, `#!/usr/bin/env bash\nprintf '%s\\n' "$*" >>'${calls}'\nexit 0\n`);
  fs.chmodSync(fakeSudo, 0o755);

  const runScenario = (label, args) => {
    const { data, env: baseEnv } = envFor(label);
    const env = { ...baseEnv, PATH: `${bin}:${process.env.PATH}` };
    const script = fixture(`${label}.sh`, [
      `cli='${CLI}'`, 'events=$TMOS_CLI_EVENT_FILE',
      '"$cli" event --events "$events" --kind plan_stage --id policy --label "Sudo policy fixture"',
      '"$cli" event --events "$events" --kind plan_lock',
      '"$cli" event --events "$events" --kind stage --id policy --label "Sudo policy fixture" --state RUN',
      'printf "POLICY:%s\\n" "${TMOS_CLI_SUDO_POLICY:-unset}"',
      '"$cli" event --events "$events" --kind stage --id policy --label "" --state DONE',
    ].join('\n'));
    const result = spawnSync(CLI, ['run', '--title', 'SUDO POLICY', '--root', TEMP, ...args, '--', script], {
      encoding: 'utf8', env,
    });
    if (result.error) throw result.error;
    assert.equal(result.status, 0, result.stdout + result.stderr);
    const output = fs.readFileSync(path.join(logRun(data), 'output.log'), 'utf8');
    assert.match(output, /POLICY:(none|required)/);
    return { data, result, output };
  };

  fs.rmSync(calls, { force: true });
  const noSudo = runScenario('sudo-none', []);
  assert.match(noSudo.output, /POLICY:none/);
  assert.equal(fs.existsSync(calls), false, 'none must not probe sudo even when fake sudo exists');

  const required = runScenario('sudo-required', ['--sudo=required']);
  assert.match(required.output, /POLICY:required/);
  assert.match(fs.readFileSync(calls, 'utf8'), /-n -v/, 'required must preflight sudo before work');
  assert.equal(JSON.parse(fs.readFileSync(path.join(logRun(required.data), 'metadata.json'), 'utf8')).exit_code, 0);
});

test('Ctrl+C propagates through nested CLI scopes and closes the running stage', async () => {
  const {data,env}=envFor('cancel');
  const ready=path.join(data,'nested-child-ready');
  const worker=fixture('cancel-worker.sh',[
    'touch "$1"',
    'sleep 30',
  ].join('\n'));
  const script=fixture('cancel.sh',[
    `cli='${CLI}'`,'events=$TMOS_CLI_EVENT_FILE',
    '"$cli" event --events "$events" --kind plan_stage --id active --label "Long work"',
    '"$cli" event --events "$events" --kind plan_lock',
    '"$cli" event --events "$events" --kind stage --id active --label "Long work" --state RUN',
    `"$cli" scope --events "$events" --parent active --entry '${worker}' -- /bin/bash '${worker}' '${ready}'`,
  ].join('\n'));
  const child=spawn(CLI,['run','--title','CANCEL TEST','--root',TEMP,'--',script],{env,stdio:['ignore','pipe','pipe']});
  let text=''; child.stdout.on('data',(chunk)=>{text+=chunk.toString();}); child.stderr.on('data',(chunk)=>{text+=chunk.toString();});
  const timeout=setTimeout(()=>child.kill('SIGKILL'),10000);
  await new Promise((resolve,reject)=>{
    const started=Date.now();
    const poll=setInterval(()=>{
      if(fs.existsSync(ready)){clearInterval(poll);resolve();}
      else if(Date.now()-started>5000){clearInterval(poll);reject(new Error('nested worker did not start'));}
    },10);
  });
  child.kill('SIGINT');
  const code=await new Promise((resolve,reject)=>{child.once('error',reject);child.once('close',(status,signal)=>resolve(status ?? (signal==='SIGINT'?130:1)));});
  clearTimeout(timeout);
  assert.equal(code,130,text);
  const metadata=JSON.parse(fs.readFileSync(path.join(logRun(data),'metadata.json'),'utf8'));
  assert.equal(metadata.exit_code,130);
  assert.ok(metadata.stages.some((stage)=>stage.id==='active'&&stage.state==='FAIL'),JSON.stringify(metadata.stages));
  assert.ok(metadata.scopes.some((scope)=>scope.entry===worker&&scope.exit_code===130),JSON.stringify(metadata.scopes));
});

test('shared retries resume ordinary failures but preserve cancellation without retrying', () => {
  const worker=fixture('retry-command.sh',[
    'attempt=0', 'if [[ -f $1 ]]; then read -r attempt < "$1"; fi',
    'attempt=$((attempt + 1))', 'printf "%s\\n" "$attempt" > "$1"',
    'if [[ $2 == interrupt ]]; then exit 130; fi',
    'if ((attempt < 3)); then exit 23; fi',
  ].join('\n'));
  const caller=fixture('retry-caller.sh',[
    `source '${ROOT}/App/TMB/scripts/tma_ui.sh'`,
    'tma_retry 3 0 "Fixture command" "$@"',
  ].join('\n'));
  for(const scenario of [{mode:'ordinary',code:0,attempts:3},{mode:'interrupt',code:130,attempts:1}]) {
    const counter=path.join(TEMP,`retry-${scenario.mode}-attempts`);
    const result=spawnSync(caller,[worker,counter,scenario.mode],{
      encoding:'utf8',env:{...process.env,TMOS_CLI_SESSION:'0'},
    });
    assert.equal(result.status,scenario.code,result.stdout+result.stderr);
    assert.equal(Number(fs.readFileSync(counter,'utf8').trim()),scenario.attempts);
    if(scenario.mode==='interrupt') assert.doesNotMatch(result.stdout,/retrying/);
  }
});

test('batch execution with a controlling terminal does not wait for Enter', () => {
  const {data,env}=envFor('batch-controlling-tty');
  const command=fixture('batch-complete.sh', [
    '"$TEST_CLI" event --events "$TMOS_CLI_EVENT_FILE" --kind plan_stage --id batch --label Batch',
    '"$TEST_CLI" event --events "$TMOS_CLI_EVENT_FILE" --kind plan_lock',
    '"$TEST_CLI" event --events "$TMOS_CLI_EVENT_FILE" --kind stage --id batch --label Batch --state RUN',
    '"$TEST_CLI" event --events "$TMOS_CLI_EVENT_FILE" --kind stage --id batch --label Batch --state DONE',
  ].join('\n'));
  const output=path.join(TEMP,'batch-controlling-tty.out');
  const pty=path.join(TEMP,'batch-pty');
  const compile=spawnSync('cc',['-std=c17','-Wall','-Wextra','-Werror','-O2','-o',pty,
    path.join(__dirname,'pty-fixture.c'),'-lutil'],{encoding:'utf8'});
  assert.equal(compile.status,0,compile.stderr);
  const result=spawnSync(pty,['24','80',
    'exec "$TEST_CLI" run --title BATCH --root "$TEST_ROOT" --sudo=none -- "$TEST_COMMAND" </dev/null >"$TEST_OUTPUT"'],
    {encoding:'utf8',timeout:5000,env:{...env,TEST_CLI:CLI,TEST_ROOT:TEMP,TEST_COMMAND:command,TEST_OUTPUT:output}});
  assert.ifError(result.error);
  assert.equal(result.status,0,result.stdout+result.stderr);
  assert.doesNotMatch(fs.readFileSync(output,'utf8'),/Press Enter/);
  const metadata=JSON.parse(fs.readFileSync(path.join(logRun(data),'metadata.json'),'utf8'));
  assert.equal(metadata.exit_code,0);
});
