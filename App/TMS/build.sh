#!/usr/bin/env bash
# Owner: Time And Time Studio
# Date: 2026-10-16 11:00 +0700
#
# ./build.sh — one command:
#
#   remove tma/ (always), copy ../TMA locally, install our tma.conf, then run
#   TMA's build + pack like TML/TMF. Screen and audio capture run in the TMS
#   server, not in Chromium.
#
# Identity lives only in ./tma.conf.
#
# Requires: git, node, and TMA's build dependencies. A Wayland session is
# needed to run the app, not to build it.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMA/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
export TMOS_CLI_SUDO_POLICY=required
tma_ui_bootstrap 'TMS BUILD' "$REPO_ROOT" "$ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMS BUILD'
tma_plan_singleton "action-${BASHPID}-build" 'TMS BUILD'
TMA_DIR="$(tmos_app_work_dir "$ROOT")"
TMA_SOURCE="$(cd "$ROOT/.." && pwd)/TMA"
TMA_REPO="https://github.com/TimeAndTimeStudio/TMA.git"

die() { printf 'error: %s\n' "$*" >&2; exit 1; }
log() { tma_log "$@"; }

case "${1:-}" in
  '') [[ $# -eq 0 ]] || die 'usage: ./build.sh' ;;
  *) die 'usage: ./build.sh' ;;
esac

command -v sudo >/dev/null || die "sudo is required to install TMS build dependencies"
command -v dnf  >/dev/null || die "dnf is required to install TMS build dependencies"

log "Installing build dependencies"
sudo dnf install -y \
  gcc \
  git \
  mesa-libEGL-devel \
  mesa-libGLES-devel \
  libdrm-devel \
  libva-devel \
  vulkan-loader-devel \
  vulkan-headers \
  glib2-devel \
  nodejs \
  pipewire-devel \
  pkgconf-pkg-config

command -v node >/dev/null || die "node is required to read the version"
command -v git  >/dev/null || die "git is required by the TMA build"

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
git -C "$TMA_DIR" remote set-url origin "$TMA_REPO"
[[ -d "$TMA_DIR/.git" ]] || die "$TMA_DIR is not a git checkout"

# --- identity: our tma.conf replaces the local copy's --------------------------
[[ -f "$ROOT/tma.conf" ]] || die "missing $ROOT/tma.conf"
log "Installing the TMS tma.conf (app_name/app_id)"
cp "$ROOT/tma.conf" "$TMA_DIR/tma.conf"

# Keep one native app process per user. A repeated launch exits without
# activating or focusing the existing window.
SINGLE_INSTANCE_SCRIPT="$TMA_DIR/scripts/enable_single_instance.cjs"
[[ -f "$SINGLE_INSTANCE_SCRIPT" ]] || die "missing TMA single-instance setup script: $SINGLE_INSTANCE_SCRIPT"
log "Enabling native lock-only single-instance behavior"
node "$SINGLE_INSTANCE_SCRIPT"

# --- build + pack -------------------------------------------------------------
log "Building (tma/build.sh)"
"$TMA_DIR/build.sh"

log "Packing (pack.sh)"
"$ROOT/pack.sh"

VER="$(cat "$ROOT/APP_VERSION")"
printf '\n==> build finished\n'
printf '  app (working build)   %s/tma/build/tms\n' "$ROOT"
printf '  portable bundle       %s/tms-%s/\n' "$APP_OUTPUT_DIR" "$VER"
printf '  tarball               %s/tms-%s.tar.gz\n' "$APP_OUTPUT_DIR" "$VER"
printf '  run it now            %s/tms-%s/run-tms.sh\n' "$APP_OUTPUT_DIR" "$VER"
printf '  on another machine    untar, then ./run-tms.sh\n'
