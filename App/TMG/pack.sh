#!/usr/bin/env bash
# Owner: Time And Time Studio
# Date: 2026-10-13 10:50 +0700
#
# Packs the whole editor (app + server + desktop files) into one
# self-contained folder you can copy to another machine:
#
#   ./pack.sh                       -> dist/tmg-<version>/  (+ .tar.gz)
#
# Bundle layout (flat — the app binary sits next to run-tmg.sh):
#   run-tmg.sh  tmg  content_shell.pak  ...   (no tmg_resources: the
#   startup is a URL, so there is no packaged page and no locales)
#   server/  public/  tool/  TME/  TSL/  APP_VERSION  api.json  tsl-api.json
#   TMG.desktop  favicon.svg
#
# Requirements on the target machine: node, curl, a Wayland session,
# and the usual Chromium runtime libs (GTK3 etc. — same as any Chromium).

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMA/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
tma_ui_bootstrap 'TMG PACK' "$REPO_ROOT" "$ROOT/pack.log" "$0" "$@"
tma_ui_begin 'TMG PACK'
tma_plan_singleton "action-${BASHPID}-pack" 'TMG PACK'
APP_SRC="$(tmos_app_work_dir "$ROOT")/build"

die() { printf 'error: %s\n' "$*" >&2; exit 1; }

[[ -x "$APP_SRC/tmg" ]] || die "app not built — run: ./build.sh"
[[ -s "$APP_SRC/libwidevinecdm.so" && -s "$APP_SRC/manifest.json" ]] \
  || die "Widevine CDM or manifest missing — run ./build.sh before packing Spotify playback"

command -v node >/dev/null || die "node is required to read the version"

VER="$(cat "$ROOT/APP_VERSION")"
NAME="tmg-$VER"
DIST="$APP_OUTPUT_DIR"
OUT="$DIST/$NAME"

printf 'Packing %s …\n' "$NAME"
rm -rf "$OUT"
mkdir -p "$OUT"

# --- app (Chromium shell, flat) --------------------------------------------
cp -a "$APP_SRC/." "$OUT/"
rm -f -- "$OUT/browser.svg" "$OUT/tmb.svg" "$OUT/tmg.svg"
rm -f "$OUT/content_shell.log"

# --- server + UI + metadata -------------------------------------------------
# server/paths.js resolves everything from the bundle root. Include the
# bundled TME/TSL templates so project creation works without a network.
cp -a "$ROOT/server"        "$OUT/server"
cp -a "$ROOT/public"        "$OUT/public"
cp -a "$ROOT/tool"          "$OUT/tool"
cp -a "$ROOT/TME"           "$OUT/TME"
cp -a "$ROOT/TSL"           "$OUT/TSL"
rm -rf "$OUT/TME/.git" "$OUT/TME/website" "$OUT/TSL/.git" "$OUT/TSL/website"
rm -rf "$OUT/TME/TSL" "$OUT/TME/node_modules"
cp "$ROOT/APP_VERSION"     "$OUT/APP_VERSION"
cp "$ROOT/api.json"         "$OUT/api.json"
cp "$ROOT/tsl-api.json"     "$OUT/tsl-api.json"
cp "$ROOT/run-tmg.sh"       "$OUT/run-tmg.sh"
cp "$ROOT/TMG.desktop"      "$OUT/TMG.desktop"
cp "$ROOT/public/favicon.svg" "$OUT/favicon.svg"
cp "$REPO_ROOT/App/TMC/src/app-process.cjs" "$REPO_ROOT/App/TMA/scripts/managed_app_lifecycle.sh" "$OUT/"

chmod +x "$OUT/run-tmg.sh" "$OUT/tmg"

node "$ROOT/../TMA/scripts/prepare_app_bundle.cjs" "$OUT" tmg "$VER"
command -v desktop-file-validate >/dev/null && desktop-file-validate "$OUT/TMG.desktop"

# --- tarball for moving -----------------------------------------------------
tar -C "$DIST" -czf "$DIST/$NAME.tar.gz" "$NAME"

printf '\n  folder    %s  (%s)\n' "$OUT"   "$(du -sh --apparent-size "$OUT" | cut -f1)"
printf '  tarball   %s  (%s)\n' "$DIST/$NAME.tar.gz" "$(du -sh "$DIST/$NAME.tar.gz" | cut -f1)"
printf '\nOn the other machine:\n'
printf '  1. untar, then run:      ./run-tmg.sh\n'
printf '  2. desktop launcher is ready for /opt/tmos/apps/tmg/\n'
