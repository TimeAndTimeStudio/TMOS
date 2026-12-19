#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMB/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
export TMOS_CLI_SUDO_POLICY=required
tma_ui_bootstrap 'TMV BUILD' "$REPO_ROOT" "$ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMV BUILD'
tma_plan_singleton "action-${BASHPID}-build" 'TMV BUILD'
TMA_DIR="$(tmos_app_work_dir "$ROOT")"
TMB_SOURCE="$(cd "$ROOT/.." && pwd)/TMB"
die(){ printf 'error: %s\n' "$*" >&2; exit 1; }
log() { tma_log "$@"; }
case "${1:-}" in '') [[ $# -eq 0 ]] || die 'usage: ./build.sh' ;; *) die 'usage: ./build.sh' ;; esac
[[ -x "$TMB_SOURCE/build.sh" ]] || die "missing shared TMA source: $TMB_SOURCE"
[[ -f "$ROOT/tmb.conf" ]] || die 'TMV tmb.conf is missing'
if [[ -e "$TMA_DIR" ]]; then log 'Removing the old local TMA source copy'; rm -rf -- "$TMA_DIR"; fi
log "Copying shared TMA from $TMB_SOURCE"
mkdir -p "$TMA_DIR"
tar -C "$TMB_SOURCE" --exclude='./build' --exclude='./dist' --exclude='./browser' --exclude='./browser.svg' -cf - . | tar -C "$TMA_DIR" -xf -
cp "$ROOT/tmb.conf" "$TMA_DIR/tmb.conf"
node "$TMA_DIR/scripts/enable_single_instance.cjs"
log 'Building the TMV Wayland shell with TMA'
"$TMA_DIR/build.sh"
log 'Packing Time Mini Video'
"$ROOT/pack.sh"
