#!/usr/bin/env bash
# Owner: Time And Time Studio
# Date: 2026-10-09 +0700
#
# Packs the whole launcher (app + server + desktop files) into one
# self-contained folder you can copy to another machine:
#
#   ./pack.sh                       -> dist/tml-<version>/  (+ .tar.gz)
#
# Bundle layout (flat — the app binary sits next to run-tml.sh):
#   run-tml.sh  tml  content_shell.pak  ...   (no tml_resources: the
#   startup is a URL, so there is no packaged page and no locales)
#   src/  web/  APP_VERSION  TML.desktop  favicon.svg
#
# Requirements on the target machine: node, a Wayland session,
# and the usual Chromium runtime libs (GTK3 etc. — same as any Chromium).

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMB/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
tma_ui_bootstrap 'TML PACK' "$REPO_ROOT" "$ROOT/pack.log" "$0" "$@"
tma_ui_begin 'TML PACK'
tma_plan_singleton "action-${BASHPID}-pack" 'TML PACK'
APP_SRC="$(tmos_app_work_dir "$ROOT")/build"

die() { printf 'error: %s\n' "$*" >&2; exit 1; }

[[ -x "$APP_SRC/tml" ]] || die "app not built — run: cd tma && ./build.sh"

command -v node >/dev/null || die "node is required to read the version"

VER="$(cat "$ROOT/APP_VERSION")"
NAME="tml-$VER"
DIST="$APP_OUTPUT_DIR"
OUT="$DIST/$NAME"

printf 'Packing %s …\n' "$NAME"
rm -rf "$OUT"
mkdir -p "$OUT"

# --- app (Chromium shell, flat) --------------------------------------------
cp -a "$APP_SRC/." "$OUT/"
rm -f -- "$OUT/browser.svg" "$OUT/tmb.svg" "$OUT/tml.svg"
rm -f "$OUT/content_shell.log"

# --- server + UI + metadata -------------------------------------------------
cp -a "$ROOT/src" "$OUT/src"
cp -a "$ROOT/web" "$OUT/web"
cp -a "$ROOT/bundled-instances" "$OUT/bundled-instances"
cp "$ROOT/APP_VERSION" "$OUT/APP_VERSION"
cp "$ROOT/run-tml.sh"   "$OUT/run-tml.sh"
cp "$ROOT/TML.desktop"  "$OUT/TML.desktop"
cp "$ROOT/web/favicon.svg" "$OUT/favicon.svg"
cp "$REPO_ROOT/App/TMC/src/app-process.cjs" "$REPO_ROOT/App/TMB/scripts/managed_app_lifecycle.sh" "$OUT/"

chmod +x "$OUT/run-tml.sh" "$OUT/tml"

node "$ROOT/../TMA/scripts/prepare_app_bundle.cjs" "$OUT" tml "$VER"
command -v desktop-file-validate >/dev/null && desktop-file-validate "$OUT/TML.desktop"

# --- tarball for moving -----------------------------------------------------
tar -C "$DIST" -czf "$DIST/$NAME.tar.gz" "$NAME"

printf '\n  folder    %s  (%s)\n' "$OUT"   "$(du -sh --apparent-size "$OUT" | cut -f1)"
printf '  tarball   %s  (%s)\n' "$DIST/$NAME.tar.gz" "$(du -sh "$DIST/$NAME.tar.gz" | cut -f1)"
printf '\nOn the other machine:\n'
printf '  1. untar, then run:      ./run-tml.sh\n'
printf '  2. desktop launcher is ready for /opt/tmos/apps/tml/\n'
