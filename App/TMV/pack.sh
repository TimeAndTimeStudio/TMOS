#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMA/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
tma_ui_bootstrap 'TMV PACK' "$REPO_ROOT" "$ROOT/pack.log" "$0" "$@"
tma_ui_begin 'TMV PACK'
tma_plan_singleton "action-${BASHPID}-pack" 'TMV PACK'
# TMA's package step places the stripped Chromium runtime in the shared
# TMA/stage directory; the app-specific tma/build directory is not produced.
APP_SRC="${TMOS_APP_WORK_ROOT:?TMOS_APP_WORK_ROOT is not configured}/TMA/stage"
VER="$(cat "$ROOT/APP_VERSION")"
NAME="tmv-$VER"
DIST="$APP_OUTPUT_DIR"
OUT="$DIST/$NAME"
[[ -x "$APP_SRC/tmv" ]] || { printf 'error: staged TMV binary missing at %s/tmv — run ./build.sh\n' "$APP_SRC" >&2; exit 1; }
for required in content_shell.pak icudtl.dat snapshot_blob.bin v8_context_snapshot.bin libvulkan.so.1; do
  [[ -f "$APP_SRC/$required" ]] || { printf 'error: missing %s from %s\n' "$required" "$APP_SRC" >&2; exit 1; }
done
command -v node >/dev/null || { printf 'error: node is required\n' >&2; exit 1; }
printf 'Packing %s …\n' "$NAME"
rm -rf -- "$OUT"
mkdir -p "$OUT"
cp -a "$APP_SRC/." "$OUT/"
rm -f -- "$OUT/browser.svg" "$OUT/tmb.svg" "$OUT/tmv.svg" "$OUT/content_shell.log"
cp -a "$ROOT/public" "$OUT/public"
cp "$ROOT/server.js" "$OUT/server.js"
cp "$ROOT/APP_VERSION" "$ROOT/TMV.desktop" "$ROOT/run-tmv.sh" "$OUT/"
cp "$REPO_ROOT/App/TMA/scripts/select-vaapi-device.sh" "$OUT/"
cp "$ROOT/public/favicon.svg" "$OUT/favicon.svg"
cp "$REPO_ROOT/App/TMC/src/app-process.cjs" "$REPO_ROOT/App/TMA/scripts/managed_app_lifecycle.sh" "$OUT/"
chmod +x "$OUT/tmv" "$OUT/run-tmv.sh"
node "$ROOT/../TMA/scripts/prepare_app_bundle.cjs" "$OUT" tmv "$VER"
command -v desktop-file-validate >/dev/null && desktop-file-validate "$OUT/TMV.desktop" || true
tar -C "$DIST" -czf "$DIST/$NAME.tar.gz" "$NAME"
printf 'Bundle: %s\nArchive: %s.tar.gz\n' "$OUT" "$OUT"
