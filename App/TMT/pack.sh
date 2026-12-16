#!/usr/bin/env bash
# Owner: Time And Time Studio
# Date: 2026-10-15 15:40 +0700
#
# Packs the whole terminal (app + server + desktop files) into one
# self-contained folder you can copy to another machine:
#
#   ./pack.sh                       -> dist/tmt-<version>/  (+ .tar.gz)
#
# Bundle layout (flat — the app binary sits next to run-tmt.sh):
#   run-tmt.sh  tmt  content_shell.pak  ...   (no tmt_resources: the
#   startup is a URL, so there is no packaged page and no locales)
#   src/  web/  bin/pty_helper  APP_VERSION  TMT.desktop  favicon.svg
#
# Requirements on the target machine: node, curl, a Wayland session, and the
# usual Chromium runtime libs (GTK3 etc. — same as any Chromium). The pack
# step ensures a C compiler is installed so the PTY helper can be rebuilt.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMA/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
tma_ui_bootstrap 'TMT PACK' "$REPO_ROOT" "$ROOT/pack.log" "$0" "$@"
tma_ui_begin 'TMT PACK'
tma_plan_singleton "action-${BASHPID}-pack" 'TMT PACK'
APP_SRC="$(tmos_app_work_dir "$ROOT")/build"

die() { printf 'error: %s\n' "$*" >&2; exit 1; }

bash "$ROOT/install-deps.sh"

[[ -x "$APP_SRC/tmt" ]] || die "app not built — run: ./build.sh"
PTY_BIN="$TMOS_WORK_ROOT/apps/TMT/build-tools/pty_helper"
[[ -x "$PTY_BIN" ]] || die "pty helper not built — run: ./build.sh"
[[ $("$PTY_BIN" --protocol-revision) == 2 ]] || die "pty helper is outdated — run: ./build.sh"
"$PTY_BIN" --probe || die "pty helper cannot open a PTY"

command -v node >/dev/null || die "node is required to read the version"

VER="$(cat "$ROOT/APP_VERSION")"
NAME="tmt-$VER"
DIST="$APP_OUTPUT_DIR"
OUT="$DIST/$NAME"

printf 'Packing %s …\n' "$NAME"
rm -rf "$OUT"
mkdir -p "$OUT"

# --- app (Chromium shell, flat) --------------------------------------------
cp -a "$APP_SRC/." "$OUT/"
rm -f -- "$OUT/browser.svg" "$OUT/tmb.svg" "$OUT/tmt.svg"
rm -f "$OUT/content_shell.log"

# --- server + UI + metadata -------------------------------------------------
cp -a "$ROOT/src" "$OUT/src"
cp -a "$ROOT/web" "$OUT/web"
mkdir -p "$OUT/bin"
install -m 0755 "$PTY_BIN" "$OUT/bin/pty_helper"
cp "$ROOT/APP_VERSION" "$OUT/APP_VERSION"
cp "$ROOT/run-tmt.sh"   "$OUT/run-tmt.sh"
cp "$ROOT/TMT.desktop"  "$OUT/TMT.desktop"
cp "$ROOT/web/favicon.svg" "$OUT/favicon.svg"

chmod +x "$OUT/run-tmt.sh" "$OUT/tmt"

node "$ROOT/../TMA/scripts/prepare_app_bundle.cjs" "$OUT" tmt "$VER"
node "$ROOT/validate-web-bundle.cjs" "$OUT/web"
command -v desktop-file-validate >/dev/null && desktop-file-validate "$OUT/TMT.desktop"

# --- tarball for moving -----------------------------------------------------
tar -C "$DIST" -czf "$DIST/$NAME.tar.gz" "$NAME"
node "$ROOT/validate-web-bundle.cjs" --archive "$DIST/$NAME.tar.gz"

printf '\n  folder    %s  (%s)\n' "$OUT"   "$(du -sh --apparent-size "$OUT" | cut -f1)"
printf '  tarball   %s  (%s)\n' "$DIST/$NAME.tar.gz" "$(du -sh "$DIST/$NAME.tar.gz" | cut -f1)"
printf '\nOn the other machine:\n'
printf '  1. untar, then run:      ./run-tmt.sh\n'
printf '  2. desktop launcher is ready for /opt/tmos/apps/tmt/\n'
