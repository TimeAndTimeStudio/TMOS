#!/usr/bin/env bash
# Owner: Time And Time Studio
# Date: 2026-10-11 22:55 +0700
#
# TML — one command:
#
#   ./build.sh            remove tma/ (always), copy ../TMA locally, drop
#                         our tma.conf over the copy's (app_name=tml, app_id=TML —
#                         the one file upstream reads for binary name, resource
#                         directory and Wayland app_id), then run tma's own build
#                         + pack and print every output path.
#
# Identity lives only in ./tma.conf.
#
# This script only manages tma/ — nothing else in this repository is touched.
#
# Requires: git, node, curl (a Wayland session to run, not to build).

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMA/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
export TMOS_CLI_SUDO_POLICY=required
tma_ui_bootstrap 'TML BUILD' "$REPO_ROOT" "$ROOT/build.log" "$0" "$@"
tma_ui_begin 'TML BUILD'
tma_plan_singleton "action-${BASHPID}-build" 'TML BUILD'
TMA_DIR="$(tmos_app_work_dir "$ROOT")"
TMA_SOURCE="$(cd "$ROOT/.." && pwd)/TMA"

die() { printf 'error: %s\n' "$*" >&2; exit 1; }
log() { tma_log "$@"; }

case "${1:-}" in
  '') [[ $# -eq 0 ]] || die "usage: ./build.sh" ;;
  *) die "usage: ./build.sh" ;;
esac

# --- tma/ exists → drop it ----------------------------------------------------
if [[ -e "$TMA_DIR" ]]; then
  log "Removing the old tma/ — every run starts from a fresh local copy"
  rm -rf "$TMA_DIR"
fi

# --- fresh local copy ---------------------------------------------------------
[[ -x "$TMA_SOURCE/build.sh" ]] || die "missing local TMA source or executable build.sh: $TMA_SOURCE"
log "Copying TMA from $TMA_SOURCE"
mkdir -p "$TMA_DIR"
tar -C "$TMA_SOURCE" --exclude='./build' --exclude='./dist' --exclude='./browser' --exclude='./browser.svg' -cf - . | tar -C "$TMA_DIR" -xf -

# --- identity: our tma.conf replaces the local copy's -------------------------------
[[ -f "$ROOT/tma.conf" ]] || die "missing $ROOT/tma.conf"
log "Installing the TML tma.conf (app_name/app_id)"
cp "$ROOT/tma.conf" "$TMA_DIR/tma.conf"

# --- build + pack -------------------------------------------------------------
log "Building (tma/build.sh)"
node "$TMA_DIR/scripts/enable_single_instance.cjs"
"$TMA_DIR/build.sh"

log "Packing (pack.sh)"
"$ROOT/pack.sh"

VER="$(cat "$ROOT/APP_VERSION")"
printf '\n==> build finished\n'
printf '  app (working build)   %s/tma/build/tml\n' "$ROOT"
printf '  portable bundle       %s/tml-%s/\n' "$APP_OUTPUT_DIR" "$VER"
printf '  tarball               %s/tml-%s.tar.gz\n' "$APP_OUTPUT_DIR" "$VER"
printf '  run it now            %s/tml-%s/run-tml.sh\n' "$APP_OUTPUT_DIR" "$VER"
printf '  on another machine    untar, then ./run-tml.sh\n'
