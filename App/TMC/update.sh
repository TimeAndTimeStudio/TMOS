#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMB/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
tma_ui_bootstrap 'TMC UPDATE' "$REPO_ROOT" "$ROOT/update.log" "$0" "$@"
tma_ui_begin 'TMC UPDATE'
tma_plan_singleton "action-${BASHPID}-update" 'TMC UPDATE'
command -v node >/dev/null || { printf 'error: node is required\n' >&2; exit 1; }
VER="$(cat "$ROOT/APP_VERSION")"
OUT="$APP_OUTPUT_DIR/tmc-$VER"
[[ -d "$OUT" ]] || { printf 'error: %s does not exist; run ./pack.sh first\n' "$OUT" >&2; exit 1; }
rm -rf "$OUT/src" "$OUT/web"
mkdir -p "$OUT/src"
node "$ROOT/scripts/stage-runtime.cjs" "$OUT"
cp -a "$ROOT/web" "$OUT/"
cp "$ROOT/APP_VERSION" "$ROOT/run-tmc.sh" "$ROOT/TMC.desktop" "$OUT/"
chmod +x "$OUT/run-tmc.sh"
node "$ROOT/../TMA/scripts/prepare_app_bundle.cjs" "$OUT" tmc "$VER"
command -v desktop-file-validate >/dev/null && desktop-file-validate "$OUT/TMC.desktop" || true
tar -C "$APP_OUTPUT_DIR" -czf "$APP_OUTPUT_DIR/tmc-$VER.tar.gz" "tmc-$VER"
printf 'Updated %s\n' "$OUT"
