#!/usr/bin/env bash
# Owner: Time And Time Studio
# Date: 2026-10-11 22:55 +0700
#
# TMT — one command:
#
#   ./build.sh            build the PTY helper (src/terminal/pty_helper.c →
#                         bin/pty_helper, shipped in every bundle so target
#                         machines do not need a compiler), remove tma/
#                         (always), clone it fresh from GitHub, drop our
#                         tmb.conf over the clone's (app_name=tmt, app_id=TMT —
#                         the one file upstream reads for binary name, resource
#                         directory and Wayland app_id), then run tma's own
#                         build + pack and print every output path.
#
# Identity lives only in ./tmb.conf.
#
# This script only manages tma/ and bin/ — nothing else in this repository is
# touched.
#
# Requires: git, node, curl, dnf and rpm. If no C compiler is installed, the
# dependency step installs Fedora's gcc package (using sudo when needed). A
# Wayland session is needed to run, not to build.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMB/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
export TMOS_CLI_SUDO_POLICY=required
tma_ui_bootstrap 'TMT BUILD' "$REPO_ROOT" "$ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMT BUILD'
tma_plan_singleton "action-${BASHPID}-build" 'TMT BUILD'
TMA_DIR="$(tmos_app_work_dir "$ROOT")"
TMA_SOURCE="$(cd "$ROOT/.." && pwd)/TMA"

die() { printf 'error: %s\n' "$*" >&2; exit 1; }
log() { tma_log "$@"; }

case "${1:-}" in
  "") [[ $# -eq 0 ]] || die "usage: ./build.sh" ;;
  *) die "usage: ./build.sh" ;;
esac

# --- pty helper: first, so a missing compiler fails before anything is touched
PTY_SRC="$ROOT/src/terminal/pty_helper.c"
PTY_BIN="$TMOS_WORK_ROOT/apps/TMT/build-tools/pty_helper"
[[ -f "$PTY_SRC" ]] || die "missing $PTY_SRC"

bash "$ROOT/install-deps.sh"

CC_BIN=""
for candidate in cc gcc clang; do
  if command -v "$candidate" >/dev/null 2>&1; then
    CC_BIN="$candidate"
    break
  fi
done
[[ -n "$CC_BIN" ]] || die "no C compiler found (tried: cc, gcc, clang)"

log "Building the PTY helper ($CC_BIN)"
mkdir -p "$(dirname -- "$PTY_BIN")"
"$CC_BIN" -O2 -std=c11 -o "$PTY_BIN.tmp" "$PTY_SRC"
chmod 755 "$PTY_BIN.tmp"
mv "$PTY_BIN.tmp" "$PTY_BIN"
[[ $("$PTY_BIN" --protocol-revision) == 2 ]] || die "the PTY helper protocol revision is incorrect"
"$PTY_BIN" --probe || die "the PTY helper built but cannot open a PTY"

# --- tma/ exists → drop it ----------------------------------------------------
if [[ -e "$TMA_DIR" ]]; then
  log "Removing the old tma/ — every run starts from a fresh clone"
  rm -rf "$TMA_DIR"
fi

# --- fresh local copy ---------------------------------------------------------
[[ -x "$TMA_SOURCE/build.sh" ]] || die "missing local TMA source or executable build.sh: $TMA_SOURCE"
log "Copying TMA from $TMA_SOURCE"
mkdir -p "$TMA_DIR"
tar -C "$TMA_SOURCE" --exclude='./build' --exclude='./dist' --exclude='./browser' --exclude='./browser.svg' -cf - . | tar -C "$TMA_DIR" -xf -

# --- identity: our tmb.conf replaces the clone's -------------------------------
[[ -f "$ROOT/tmb.conf" ]] || die "missing $ROOT/tmb.conf"
log "Installing the TMT tmb.conf (app_name/app_id)"
cp "$ROOT/tmb.conf" "$TMA_DIR/tmb.conf"

# --- build + pack -------------------------------------------------------------
log "Building (tma/build.sh)"
"$TMA_DIR/build.sh"

log "Packing (pack.sh)"
"$ROOT/pack.sh"

VER="$(cat "$ROOT/APP_VERSION")"
printf '\n==> build finished\n'
printf '  pty helper            %s\n' "$PTY_BIN"
printf '  app (working build)   %s/tma/build/tmt\n' "$ROOT"
printf '  portable bundle       %s/tmt-%s/\n' "$APP_OUTPUT_DIR" "$VER"
printf '  tarball               %s/tmt-%s.tar.gz\n' "$APP_OUTPUT_DIR" "$VER"
printf '  run it now            %s/tmt-%s/run-tmt.sh\n' "$APP_OUTPUT_DIR" "$VER"
printf '  on another machine    untar, then ./run-tmt.sh\n'
