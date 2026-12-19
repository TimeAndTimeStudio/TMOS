#!/usr/bin/env bash
# Build the TMC app center using the local TMA Wayland shell source.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMB/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
TMOS_CLI_SUDO_POLICY=none
case "${1:-}" in ''|deps|run) TMOS_CLI_SUDO_POLICY=required ;; esac
export TMOS_CLI_SUDO_POLICY
tma_ui_bootstrap 'TMC BUILD' "$REPO_ROOT" "$ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMC BUILD'
tma_plan_singleton "action-${BASHPID}-build" 'TMC BUILD'
TMA_DIR="$(tmos_app_work_dir "$ROOT")"
TMA_SOURCE="$(cd "$ROOT/.." && pwd)/TMA"

usage() {
  printf 'usage: ./build.sh [build|setup|deps|package|run|clean|distclean]\n'
}
die() { printf 'error: %s\n' "$*" >&2; exit 1; }
log() { tma_log "$@"; }
prepare_tma() {
  [[ -x "$TMA_SOURCE/build.sh" ]] || die "missing TMA source or executable build.sh: $TMA_SOURCE"
  [[ -f "$ROOT/tmb.conf" ]] || die "missing $ROOT/tmb.conf"
  rm -rf "$TMA_DIR"
  log "Copying TMA from $TMA_SOURCE"
  mkdir -p "$TMA_DIR"
tar -C "$TMA_SOURCE" --exclude='./build' --exclude='./dist' --exclude='./browser' --exclude='./browser.svg' -cf - . | tar -C "$TMA_DIR" -xf -
  node "$TMA_DIR/scripts/enable_single_instance.cjs"
}

sync_config() { cp "$ROOT/tmb.conf" "$TMA_DIR/tmb.conf"; }
package_tmc() { "$ROOT/pack.sh"; }
build_all() {
  prepare_tma
  sync_config
  "$TMA_DIR/build.sh"
  package_tmc
}

MODE="${1:-}"
case "$MODE" in
  '')
    [[ $# -le 1 ]] || { usage >&2; exit 2; }
    build_all
    ;;
  build)
    [[ $# -le 1 ]] || { usage >&2; exit 2; }
    prepare_tma
    sync_config
    "$TMA_DIR/build.sh" build
    "$TMA_DIR/build.sh" package
    package_tmc
    ;;
  setup|deps)
    [[ $# -le 1 ]] || { usage >&2; exit 2; }
    prepare_tma
    sync_config
    "$TMA_DIR/build.sh" "$MODE"
    ;;
  package)
    [[ $# -le 1 ]] || { usage >&2; exit 2; }
    sync_config
    "$TMA_DIR/build.sh" package
    package_tmc
    ;;
  run)
    [[ $# -le 1 ]] || { usage >&2; exit 2; }
    build_all
    VER="$(cat "$ROOT/APP_VERSION")"
    "$APP_OUTPUT_DIR/tmc-$VER/run-tmc.sh"
    ;;
  clean)
    [[ $# -le 1 ]] || { usage >&2; exit 2; }
    "$TMA_DIR/build.sh" clean
    VER="$(cat "$ROOT/APP_VERSION")"
    rm -rf "$APP_OUTPUT_DIR/tmc-$VER" "$APP_OUTPUT_DIR/tmc-$VER.tar.gz"
    ;;
  distclean)
    [[ $# -le 1 ]] || { usage >&2; exit 2; }
    "$TMA_DIR/build.sh" distclean
    VER="$(cat "$ROOT/APP_VERSION")"
    rm -rf "$APP_OUTPUT_DIR/tmc-$VER" "$APP_OUTPUT_DIR/tmc-$VER.tar.gz"
    ;;
  -h|--help)
    usage
    ;;
  *)
    usage >&2
    exit 2
    ;;
esac

if [[ -z "$MODE" || "$MODE" == build || "$MODE" == package || "$MODE" == run ]]; then
  VER="$(cat "$ROOT/APP_VERSION")"
  printf '\nTMC build complete\n  binary: %s/build/tmc\n  bundle: %s/tmc-%s/\n' "$TMA_DIR" "$APP_OUTPUT_DIR" "$VER"
fi
