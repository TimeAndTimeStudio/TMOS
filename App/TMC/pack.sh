#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMB/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
tma_ui_bootstrap 'TMC PACK' "$REPO_ROOT" "$ROOT/pack.log" "$0" "$@"
tma_ui_begin 'TMC PACK'
tma_plan_singleton "action-${BASHPID}-pack" 'TMC PACK'
APP_SRC="$(tmos_app_work_dir "$ROOT")/build"
command -v node >/dev/null || { printf 'error: node is required\n' >&2; exit 1; }
[[ -x "$APP_SRC/tmc" ]] || { printf 'error: app not built; run ./build.sh\n' >&2; exit 1; }
for required in content_shell.pak icudtl.dat snapshot_blob.bin v8_context_snapshot.bin libvulkan.so.1; do
  [[ -f "$APP_SRC/$required" ]] || { printf 'error: missing %s from %s\n' "$required" "$APP_SRC" >&2; exit 1; }
done
VER="$(cat "$ROOT/APP_VERSION")"
NAME="tmc-$VER"; DIST="$APP_OUTPUT_DIR"; OUT="$DIST/$NAME"
rm -rf "$OUT"; mkdir -p "$OUT"
cp -a "$APP_SRC/tmc" "$APP_SRC/content_shell.pak" "$OUT/"
for runtime_file in icudtl.dat snapshot_blob.bin v8_context_snapshot.bin libvulkan.so.1; do
  cp -a "$APP_SRC/$runtime_file" "$OUT/"
done
if [[ -f "$APP_SRC/chrome-sandbox" ]]; then cp -a "$APP_SRC/chrome-sandbox" "$OUT/"; fi
mkdir -p "$OUT/src"
node "$ROOT/scripts/stage-runtime.cjs" "$OUT"
cp -a "$ROOT/web" "$OUT/"
rm -f -- "$OUT/browser.svg" "$OUT/tmb.svg" "$OUT/tmc.svg"
cp "$ROOT/APP_VERSION" "$ROOT/run-tmc.sh" "$ROOT/TMC.desktop" "$OUT/"
chmod +x "$OUT/run-tmc.sh" "$OUT/tmc"
node "$ROOT/../TMA/scripts/prepare_app_bundle.cjs" "$OUT" tmc "$VER"
command -v desktop-file-validate >/dev/null && desktop-file-validate "$OUT/TMC.desktop" || true
tar -C "$DIST" -czf "$DIST/$NAME.tar.gz" "$NAME"
printf 'Bundle: %s\nArchive: %s.tar.gz\n' "$OUT" "$OUT"
