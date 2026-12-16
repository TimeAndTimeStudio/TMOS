#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMA/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
export TMOS_CLI_SUDO_POLICY=required
tma_ui_bootstrap 'TMV BUILD' "$REPO_ROOT" "$ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMV BUILD'
tma_plan_singleton "action-${BASHPID}-build" 'TMV BUILD'
TMA_DIR="$(tmos_app_work_dir "$ROOT")"
TMA_SOURCE="$(cd "$ROOT/.." && pwd)/TMA"
die(){ printf 'error: %s\n' "$*" >&2; exit 1; }
log() { tma_log "$@"; }
case "${1:-}" in '') [[ $# -eq 0 ]] || die 'usage: ./build.sh' ;; *) die 'usage: ./build.sh' ;; esac
[[ -x "$TMA_SOURCE/build.sh" ]] || die "missing shared TMA source: $TMA_SOURCE"
[[ -f "$ROOT/tma.conf" ]] || die 'TMV tma.conf is missing'
if [[ -e "$TMA_DIR" ]]; then log 'Removing the old local TMA source copy'; rm -rf -- "$TMA_DIR"; fi
log "Copying shared TMA from $TMA_SOURCE"
mkdir -p "$TMA_DIR"
tar -C "$TMA_SOURCE" --exclude='./build' --exclude='./dist' --exclude='./browser' --exclude='./browser.svg' -cf - . | tar -C "$TMA_DIR" -xf -
cp "$ROOT/tma.conf" "$TMA_DIR/tma.conf"
node "$TMA_DIR/scripts/enable_single_instance.cjs"
log 'Building the TMV Wayland shell with TMA'
"$TMA_DIR/build.sh"
log 'Packing Time Mini Video'
"$ROOT/pack.sh"
