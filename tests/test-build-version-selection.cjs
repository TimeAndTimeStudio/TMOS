'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { spawnSync } = require('node:child_process');

const ROOT = path.resolve(__dirname, '..');
const TEMP = fs.mkdtempSync(path.join(os.tmpdir(), 'tmos-build-version-test-'));
const releasesFixture = path.join(TEMP, 'fedora-releases.json');
fs.writeFileSync(releasesFixture, JSON.stringify({releases:[
  {name:'F47',state:'current'}, {name:'F46',state:'current'},
  {name:'F45',state:'current'}, {name:'F44',state:'current'},
  {name:'F43',state:'archived'}, {name:'F48',state:'pending'},
  {name:'rawhide',state:'current'},
]}));
test.after(() => fs.rmSync(TEMP, { recursive: true, force: true }));

function isolatedTmosEnv(overrides = {}) {
  const env = { ...process.env };
  for (const key of Object.keys(env)) {
    if (key.startsWith('TMOS_')) delete env[key];
  }
  return { ...env, ...overrides };
}

function select(args, hostFedora = 44, extraEnv = {}) {
  const result = spawnSync('bash', ['-c', [
    'rpm(){ case "$*" in "-E %{fedora}") printf "%s\\n" "$TMOS_TEST_HOST_FEDORA";; "-E %{_arch}") printf "x86_64\\n";; *) command rpm "$@";; esac; }',
    `source ${JSON.stringify(path.join(ROOT, 'build/select-build-versions.sh'))}`,
    'tmos_resolve_tag_commit(){ printf "%040d" 1; }',
    `tmos_select_build_versions ${args}`,
    'printf "FEDORA=%s\\n" "$TMOS_FEDORA_RELEASE"',
    'printf "MESA=%s\\n" "$TMOS_MESA_RESOLVED_TAG"',
    'printf "FFMPEG=%s\\n" "$TMOS_FFMPEG_TAG"',
    'printf "LIBVA=%s\\n" "$TMOS_LIBVA_VERSION"',
    'printf "GMM=%s\\n" "$TMOS_GMMLIB_TAG"',
  ].join('; ')], {
    encoding: 'utf8',
    env: isolatedTmosEnv({
      TMOS_SOURCE_ROOT: ROOT,
      TMOS_DATA_ROOT: path.join(TEMP, 'data'),
      TMOS_WORK_ROOT: path.join(TEMP, 'work'),
      TMOS_TMOS_OUTPUT_ROOT: path.join(TEMP, 'output'),
      TMOS_FEDORA_RELEASES_JSON: releasesFixture,
      TMOS_FEDORA_SKIP_REPO_CHECK: '1',
      TMOS_TEST_HOST_FEDORA: String(hostFedora),
      ...extraEnv,
    }),
  });
  return result;
}

test('version selector accepts a pinned GmmLib release and records its tag', () => {
  const result = select('--fedora 44 --mesa mesa-26.3.2 --ffmpeg n9.1 --libva 2.24.1 --gmmlib 22.10.2 --non-interactive');
  assert.equal(result.status, 0, result.stderr);
  assert.match(result.stdout, /GMM=intel-gmmlib-22\.10\.2/);
  const manifests = fs.readdirSync(path.join(TEMP, 'work/TMOS/build-selection'));
  const manifest = JSON.parse(fs.readFileSync(path.join(TEMP, 'work/TMOS/build-selection', manifests[0], 'manifest.json'), 'utf8'));
  assert.equal(manifest.gmmlibTag, 'intel-gmmlib-22.10.2');
});

test('interactive version selection does not print a redundant summary or a paired placeholder', () => {
  const selector = fs.readFileSync(path.join(ROOT, 'build/select-build-versions.sh'), 'utf8');
  assert.doesNotMatch(selector, /TMOS IMAGE BUILD — Versions/);
  assert.doesNotMatch(selector, /TMOS_GMMLIB_VERSION:-paired/);
  assert.match(selector, /tmos_prompt_choice 'GmmLib release' "\$TMOS_GMMLIB_VERSION"/);
});

test('USB assembly bubbles detailed nested progress and tracks file-copy bytes', () => {
  const usb = fs.readFileSync(path.join(ROOT, 'build/build-usb.sh'), 'utf8');
  const image = fs.readFileSync(path.join(ROOT, 'build/usb-image.cjs'), 'utf8');
  assert.doesNotMatch(usb, /usb_mark|Prepare signed UEFI boot files.* 1/);
  assert.match(usb, /tma_tool_progress usb-image 'Write USB partition and files' items bytes/);
  // The step declares every weighted sub-phase up front: dependency rebuilds
  // own 18%, staging 2%, compression 35%, image write 30% and checksum 15%.
  assert.match(usb, /tma_progress_phase "\$USB_STAGE" usb-dep-amd-mesa 'Rebuild AMD Mesa payload' 3/);
  assert.match(usb, /tma_progress_phase "\$USB_STAGE" usb-dep-vm-mesa 'Rebuild VM Mesa payload' 2/);
  assert.match(usb, /tma_progress_phase "\$USB_STAGE" usb-dep-libva 'Rebuild DRM libva payload' 1/);
  assert.match(usb, /tma_progress_phase "\$USB_STAGE" usb-dep-ffmpeg 'Rebuild FFmpeg payload' 3/);
  assert.match(usb, /tma_progress_phase "\$USB_STAGE" usb-dep-rpm 'Repack TMOS RPM payloads' 5/);
  assert.match(usb, /tma_progress_phase "\$USB_STAGE" usb-prepare 'Prepare USB staging' 2/);
  assert.match(usb, /tma_progress_phase "\$USB_STAGE" usb-compress 'Compress installer media' 34/);
  assert.match(usb, /tma_progress_phase "\$USB_STAGE" usb-image 'Write USB partition and files' 30/);
  assert.match(usb, /tma_progress_phase "\$USB_STAGE" usb-checksum 'Checksum USB image' 15/);
  assert.match(usb, /usb_dep_run usb-dep-amd-mesa 'Rebuild AMD Mesa payload' bash/);
  assert.match(usb, /usb_rpm_run bash "\$ROOT\/build\/build-tms-kms-rpm[.]sh"/);
  assert.match(usb, /export TMOS_USB_DEP_RERUN=1/);
  assert.match(image, /highWaterMark: 8 \* MIB/);
  assert.match(image, /TMOS_CLI_PROGRESS \$\{completedWork\}\/\$\{totalWork\}/);
  assert.match(image, /for await \(const chunk of sourceStream\)/);
});

test('version selector rejects GmmLib outside the verified libva pairing', () => {
  const lock = path.join(TEMP, 'pairing-lock.json');
  fs.writeFileSync(lock, JSON.stringify({
    schema: 1, fedora: 45,
    mesa: { tag: 'mesa-26.1.5' },
    libva: { version: '2.23.0' },
    intelMediaDriver: { tag: 'intel-media-26.2.4' },
    gmmlib: { tag: 'intel-gmmlib-22.10.2' },
    ffmpeg: { tag: 'n8.0' },
  }));
  const result = select('--fedora 44 --mesa mesa-26.1.5 --ffmpeg n8.0 --libva 2.23.0 --gmmlib 22.10.2 --non-interactive',
    44, { TMOS_MEDIA_LOCK: lock });
  assert.equal(result.status, 2);
  assert.match(result.stderr, /not the verified pairing/);
});

test('version selector refuses to drift from the owner lock', () => {
  const result = select('--fedora 44 --mesa mesa-26.1.5 --ffmpeg n9.1 --libva 2.24.1 --gmmlib 22.10.2 --non-interactive');
  assert.equal(result.status, 2);
  assert.match(result.stderr, /conflicts with the owner lock/);
});

test('Fedora discovery uses only current numeric stable releases from the fixture', () => {
  const result = select('--fedora 44 --mesa mesa-26.3.2 --ffmpeg n9.1 --libva 2.24.1 --gmmlib 22.10.2 --non-interactive');
  assert.equal(result.status, 0, result.stderr);
  const script = `source ${JSON.stringify(path.join(ROOT, 'build/select-build-versions.sh'))}; tmos_supported_fedora_releases`;
  const listed = spawnSync('bash', ['-c', script], {encoding:'utf8', env:isolatedTmosEnv({
    TMOS_SOURCE_ROOT:ROOT, TMOS_DATA_ROOT:path.join(TEMP,'data'),
    TMOS_WORK_ROOT:path.join(TEMP,'work'), TMOS_TMOS_OUTPUT_ROOT:path.join(TEMP,'output'),
    TMOS_FEDORA_RELEASES_JSON:releasesFixture, TMOS_FEDORA_SKIP_REPO_CHECK:'1',
  })});
  assert.equal(listed.status, 0, listed.stderr);
  assert.deepEqual(listed.stdout.trim().split('\n'), ['47','46','45','44']);
});

test('non-interactive selection requires every selected release explicitly', () => {
  const result = select('--mesa mesa-26.3.2 --ffmpeg n9.1 --libva 2.24.1 --gmmlib 22.10.2 --non-interactive');
  assert.equal(result.status, 2);
  assert.match(result.stderr, /requires --fedora or TMOS_FEDORA_RELEASE/);
});

test('Fedora selector accepts a different target because the build guest matches the target', () => {
  const mismatch = select('--fedora 45 --mesa mesa-26.3.2 --ffmpeg n9.1 --libva 2.24.1 --gmmlib 22.10.2 --non-interactive', 44);
  assert.equal(mismatch.status, 0, mismatch.stderr);
  assert.match(mismatch.stdout, /FEDORA=45/);
});

test('Fedora selector rejects archived releases and argument overrides environment', () => {
  const archived = select('--fedora 43 --mesa mesa-26.3.2 --ffmpeg n9.1 --libva 2.24.1 --gmmlib 22.10.2 --non-interactive');
  assert.equal(archived.status, 2);
  assert.match(archived.stderr, /targets must be 44 or newer/);

  const precedence = spawnSync('bash', ['-c', [
    'rpm(){ case "$*" in "-E %{fedora}") printf "%s\\n" "$TMOS_TEST_HOST_FEDORA";; "-E %{_arch}") printf "x86_64\\n";; *) command rpm "$@";; esac; }',
    `source ${JSON.stringify(path.join(ROOT, 'build/select-build-versions.sh'))}`,
    'tmos_resolve_tag_commit(){ printf "%040d" 1; }',
    'tmos_select_build_versions --fedora 47 --mesa mesa-26.3.2 --ffmpeg n9.1 --libva 2.24.1 --gmmlib 22.10.2 --non-interactive',
    'printf "FEDORA=%s\\n" "$TMOS_FEDORA_RELEASE"',
  ].join('; ')], {encoding:'utf8', env:isolatedTmosEnv({
    TMOS_FEDORA_RELEASE:'44', TMOS_SOURCE_ROOT:ROOT,
    TMOS_DATA_ROOT:path.join(TEMP,'data'), TMOS_WORK_ROOT:path.join(TEMP,'work'),
    TMOS_TMOS_OUTPUT_ROOT:path.join(TEMP,'output'), TMOS_FEDORA_RELEASES_JSON:releasesFixture,
    TMOS_FEDORA_SKIP_REPO_CHECK:'1', TMOS_TEST_HOST_FEDORA:'47',
  })});
  assert.equal(precedence.status, 0, precedence.stderr);
  assert.match(precedence.stdout, /FEDORA=47/);
});

test('Intel image build uses a short top-level step and declares weighted substeps', () => {
  const main = fs.readFileSync(path.join(ROOT, 'build.sh'), 'utf8');
  assert.match(main, /'Intel VA drivers'/);
  assert.match(main, /'Intel Mesa'/);
});

test('success manifest reads AMD Mesa payload manifest from its actual share layout', () => {
  const main = fs.readFileSync(path.join(ROOT, 'build.sh'), 'utf8');
  assert.match(main, /mesaAMD:readJson\(process\.argv\[6\]\+"\/share\/tmos\/mesa-build-manifest\.json"\)/);
});

test('selection without explicit versions uses the owner lock', () => {
  const result = select('--fedora 45');
  assert.equal(result.status, 0, result.stderr);
  assert.match(result.stdout, /MESA=mesa-26[.]3[.]2/);
  assert.match(result.stdout, /FFMPEG=n9[.]1/);
  assert.match(result.stdout, /LIBVA=2[.]24[.]1/);
  assert.match(result.stdout, /GMM=intel-gmmlib-22[.]10[.]2/);
});
