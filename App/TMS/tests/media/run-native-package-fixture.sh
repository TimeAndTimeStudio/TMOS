#!/usr/bin/env bash
# Test native pack/update using placeholder Chromium files in a disposable tree.
# This never builds Chromium, starts TMS, or changes an installed/real bundle.
set -euo pipefail
APP_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
REPO_ROOT="$(cd -- "$APP_ROOT/../.." && pwd)"
fixture_cache="${TMOS_CACHE_ROOT:-${TMOS_DATA_ROOT:-$REPO_ROOT/../TMOS-data}/cache}"
fixture="$(mktemp -d "${TMPDIR:-/tmp}/tms-native-package-fixture.XXXXXX")"
trap 'rm -rf -- "$fixture"' EXIT
export TMOS_SOURCE_ROOT="$REPO_ROOT" TMOS_DATA_ROOT="$fixture"
export TMOS_OUTPUT_ROOT="$fixture/output" TMOS_WORK_ROOT="$fixture/work"
export TMOS_APP_OUTPUT_ROOT="$fixture/output/apps" TMOS_APP_WORK_ROOT="$fixture/work/apps"
export TMOS_TMOS_OUTPUT_ROOT="$fixture/output/TMOS" TMOS_CACHE_ROOT="$fixture_cache"
export TMOS_LOG_ROOT="$fixture/log" TMOS_TOOLS_ROOT="$fixture/tools"
# No UI/plan test here: exercise the package payload independently of a runner.
export TMOS_CLI_SESSION=1
unset TMOS_CLI_EVENT_FILE TMOS_CLI_SCOPE_ENTRY
stage="$TMOS_APP_WORK_ROOT/TMA/stage"
mkdir -p "$stage"
cat >"$stage/tms" <<'PLACEHOLDER'
#!/usr/bin/env bash
[[ "${1:-}" == --version-tms-media ]] || exit 2
printf 'TMS_GPU_BRIDGE=3 preview=3 overlay=2\n'
PLACEHOLDER
chmod 0755 "$stage/tms"
for file in content_shell.pak icudtl.dat snapshot_blob.bin v8_context_snapshot.bin libvulkan.so.1; do
  printf 'Chromium placeholder for native packaging fixture\n' >"$stage/$file"
done
version="$(cat "$APP_ROOT/APP_VERSION")"
bundle="$TMOS_APP_OUTPUT_ROOT/TMS/tms-$version"
bash "$APP_ROOT/pack.sh"
before="$(sha256sum "$bundle/tms")"
legacy_files=(src/stream/live-compositor.js src/stream/live-compositor-worker.js
  src/scenes/frame-converter.js src/scenes/frame-worker.js src/scenes/frame-colors.js
  web/js/compositor.js)
# Simulate an older bundle so update must remove stale CPU/PNG-era payloads.
for legacy in "${legacy_files[@]}"; do
  printf '// obsolete fixture file\n' >"$bundle/$legacy"
done
bash "$APP_ROOT/update.sh"
[[ "$(sha256sum "$bundle/tms")" == "$before" ]]
abi="$(sed -n 's/^#define TMS_KMS_GPU_COMPOSITOR_ABI_VERSION \([0-9][0-9]*\)u$/\1/p' "$APP_ROOT/src/media/kms-gpu-compositor.h")"
[[ "$("$bundle/tools/tms-kms-gpu-probe" --version)" == "TMS_KMS_GPU_PROBE_ABI=$abi" ]]
[[ "$(cat "$bundle/tools/libtms-kms-gpu.so.abi")" == "$abi" ]]
grep -Eq " gpu_abi=$abi$" "$bundle/tools/tms-kms-media.abi"
[[ -s "$bundle/src/media/kms-vulkan-copy.c" && -s "$bundle/src/media/kms-vulkan-copy.h" ]]
ldd "$bundle/tools/libtms-kms-gpu.so" >"$fixture/gpu-dependencies.txt"
grep -Fq libvulkan.so.1 "$fixture/gpu-dependencies.txt"
if grep -Fq 'not found' "$fixture/gpu-dependencies.txt"; then
  cat "$fixture/gpu-dependencies.txt" >&2; exit 1
fi
tar -tzf "$bundle.tar.gz" >"$fixture/archive.txt"
grep -Fxq "tms-$version/tools/tms-kms-media" "$fixture/archive.txt"
grep -Fxq "tms-$version/tools/libtms-kms-gpu.so" "$fixture/archive.txt"
for legacy in "${legacy_files[@]}"; do
  [[ ! -e "$bundle/$legacy" ]]
  ! grep -Fxq "tms-$version/$legacy" "$fixture/archive.txt"
done
# A stale shell must be rejected before update rewrites sources or archives.
cp "$bundle/tms" "$fixture/compatible-shell"
printf '#!/usr/bin/env bash\nprintf "TMS 1.0.0\\n"\n' >"$bundle/tms"
source_before="$(sha256sum "$bundle/src/index.js")"
archive_before="$(sha256sum "$bundle.tar.gz")"
if bash "$APP_ROOT/update.sh" >"$fixture/rejected-update.log" 2>&1; then
  printf 'Update incorrectly accepted a shell without the current bridge\n' >&2; exit 1
fi
grep -Fq 'native bridge is incompatible' "$fixture/rejected-update.log"
[[ "$(sha256sum "$bundle/src/index.js")" == "$source_before" ]]
[[ "$(sha256sum "$bundle.tar.gz")" == "$archive_before" ]]
cp "$fixture/compatible-shell" "$bundle/tms"
printf 'Native TMS pack/update fixture passed; Chromium placeholders were preserved.\n'
