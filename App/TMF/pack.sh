#!/usr/bin/env bash
# Owner: Time And Time Studio
# Date: 2026-10-11 19:30 +0700
#
# Packs the whole file manager (app + server + desktop files) into one
# self-contained folder you can copy to another machine:
#
#   ./pack.sh                       -> dist/tmf-<version>/  (+ .tar.gz)
#
# Bundle layout (flat — the app binary sits next to run-tmf.sh):
#   run-tmf.sh  tmf  content_shell.pak  ...   (no tmf_resources: the
#   startup is a URL, so there is no packaged page and no locales)
#   src/  web/  APP_VERSION  TMF.desktop  favicon.svg
#
# Requirements on the target machine: node, a Wayland session,
# and the usual Chromium runtime libs (GTK3 etc. — same as any Chromium).

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMB/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
tma_ui_bootstrap 'TMF PACK' "$REPO_ROOT" "$ROOT/pack.log" "$0" "$@"
tma_ui_begin 'TMF PACK'
tma_plan_singleton "action-${BASHPID}-pack" 'TMF PACK'
APP_SRC="$(tmos_app_work_dir "$ROOT")/build"

die() { printf 'error: %s\n' "$*" >&2; exit 1; }

[[ -x "$APP_SRC/tmf" ]] || die "app not built — run: cd tma && ./build.sh"
"$ROOT/install-deps.sh"

command -v node >/dev/null || die "node is required to read the version"

VER="$(cat "$ROOT/APP_VERSION")"
NAME="tmf-$VER"
DIST="$APP_OUTPUT_DIR"
OUT="$DIST/$NAME"

printf 'Packing %s …\n' "$NAME"
rm -rf "$OUT"
mkdir -p "$OUT"

# --- app (Chromium shell, flat) --------------------------------------------
cp -a "$APP_SRC/." "$OUT/"
rm -f -- "$OUT/browser.svg" "$OUT/tmb.svg" "$OUT/tmf.svg"
rm -f "$OUT/content_shell.log"

# --- server + UI + metadata -------------------------------------------------
cp -a "$ROOT/src" "$OUT/src"
cp -a "$ROOT/web" "$OUT/web"
cp -a "$ROOT/portal" "$OUT/portal"
"$OUT/portal/build-portal.sh" "$OUT/portal/tmf-portal"
cp "$ROOT/APP_VERSION" "$OUT/APP_VERSION"
cp "$ROOT/run-tmf.sh"   "$OUT/run-tmf.sh"
cp "$ROOT/install.sh"   "$OUT/install.sh"
cp "$ROOT/install-policy.sh" "$OUT/install-policy.sh"
cp "$ROOT/TMF.desktop"  "$OUT/TMF.desktop"
cp "$ROOT/web/favicon.svg" "$OUT/favicon.svg"
date -u +%Y%m%dT%H%M%S%N > "$OUT/build-id"

chmod +x "$OUT/run-tmf.sh" "$OUT/install.sh" "$OUT/tmf" "$OUT/portal/tmf-portal"
chmod +x "$OUT/install-policy.sh"
chmod +x "$OUT"/src/disk-actions/tmf*

node "$ROOT/../TMB/scripts/prepare_app_bundle.cjs" "$OUT" tmf "$VER"
command -v desktop-file-validate >/dev/null && desktop-file-validate "$OUT/TMF.desktop"

# --- tarball for moving -----------------------------------------------------
tar -C "$DIST" -czf "$DIST/$NAME.tar.gz" "$NAME"

printf '\n  folder    %s  (%s)\n' "$OUT"   "$(du -sh --apparent-size "$OUT" | cut -f1)"
printf '  tarball   %s  (%s)\n' "$DIST/$NAME.tar.gz" "$(du -sh "$DIST/$NAME.tar.gz" | cut -f1)"
printf '\nOn the other machine:\n'
printf '  1. untar, then run:      ./run-tmf.sh\n'
printf '  2. after moving, install GNOME integration with: ./install.sh\n'
