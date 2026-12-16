#!/usr/bin/env bash
# Owner: Time And Time Studio
# Date: 2026-10-15 15:40 +0700
#
# Syncs the Node.js app (src/, web/, metadata) into an existing dist bundle
# without touching the packed Chromium app — use after ./pack.sh has run once
# and only the terminal code changed:
#
#   ./update.sh          -> dist/tmt-<version>/ refreshed (+ .tar.gz)
#
# The `tmt` binary, content_shell.pak and the rest of the Chromium pack stay
# exactly as they are.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMA/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
tma_ui_bootstrap 'TMT UPDATE' "$REPO_ROOT" "$ROOT/update.log" "$0" "$@"
tma_ui_begin 'TMT UPDATE'
tma_plan_singleton "action-${BASHPID}-update" 'TMT UPDATE'

die() { printf 'error: %s\n' "$*" >&2; exit 1; }

bash "$ROOT/install-deps.sh"

command -v node >/dev/null || die "node is required to read the version"
command -v cc >/dev/null || command -v gcc >/dev/null || command -v clang >/dev/null || die "a C compiler is required to rebuild the PTY helper"
CC_BIN="${CC:-}"
if [[ -z $CC_BIN ]]; then
  for candidate in cc gcc clang; do
    if command -v "$candidate" >/dev/null 2>&1; then CC_BIN="$candidate"; break; fi
  done
fi
PTY_BIN="$TMOS_WORK_ROOT/apps/TMT/build-tools/pty_helper"
mkdir -p "$(dirname -- "$PTY_BIN")"
"$CC_BIN" -O2 -std=c11 -o "$PTY_BIN.tmp" "$ROOT/src/terminal/pty_helper.c"
chmod 0755 "$PTY_BIN.tmp"
mv -f -- "$PTY_BIN.tmp" "$PTY_BIN"
[[ $("$PTY_BIN" --protocol-revision) == 2 ]] || die "the rebuilt PTY helper protocol revision is incorrect"
"$PTY_BIN" --probe || die "the rebuilt PTY helper cannot open a PTY"
VER="$(cat "$ROOT/APP_VERSION")"
DIST="$APP_OUTPUT_DIR"
NAME="tmt-$VER"
OUT="$DIST/$NAME"
ARCHIVE="$DIST/$NAME.tar.gz"
[[ -s "$ARCHIVE" ]] || die "existing TMT archive is missing — cannot preserve the packaged Chromium binary"
TMP_DIR="$(mktemp -d "$DIST/.tmt-update.XXXXXX")"
TMP_ARCHIVE="$DIST/.${NAME}.tar.gz.$$"
BACKUP="$DIST/.${NAME}.previous.$$"
cleanup() {
  rm -rf -- "$TMP_DIR" "$BACKUP"
  rm -f -- "$TMP_ARCHIVE"
}
trap cleanup EXIT

tar -xzf "$ARCHIVE" -C "$TMP_DIR"
TMP_OUT="$TMP_DIR/$NAME"
[[ -x "$TMP_OUT/tmt" ]] || die "existing archive has no executable TMT Chromium shell"
mkdir -p "$TMP_OUT/bin"
install -m 0755 "$PTY_BIN" "$TMP_OUT/bin/pty_helper"
printf 'Refreshing TMT web and server files while preserving the packaged Chromium shell.\n'
rm -rf -- "$TMP_OUT/src" "$TMP_OUT/web"
cp -a "$ROOT/src" "$TMP_OUT/src"
cp -a "$ROOT/web" "$TMP_OUT/web"
cp "$ROOT/APP_VERSION" "$TMP_OUT/APP_VERSION"
cp "$ROOT/run-tmt.sh" "$TMP_OUT/run-tmt.sh"
cp "$ROOT/TMT.desktop" "$TMP_OUT/TMT.desktop"
cp "$ROOT/web/favicon.svg" "$TMP_OUT/favicon.svg"
chmod +x "$TMP_OUT/run-tmt.sh"

node "$ROOT/../TMA/scripts/prepare_app_bundle.cjs" "$TMP_OUT" tmt "$VER"
node "$ROOT/validate-web-bundle.cjs" "$TMP_OUT/web"
command -v desktop-file-validate >/dev/null && desktop-file-validate "$TMP_OUT/TMT.desktop"
tar -C "$TMP_DIR" -czf "$TMP_ARCHIVE" "$NAME"
node "$ROOT/validate-web-bundle.cjs" --archive "$TMP_ARCHIVE"

if [[ -e "$OUT" ]]; then mv -- "$OUT" "$BACKUP"; fi
if ! mv -- "$TMP_OUT" "$OUT"; then
  [[ -e "$BACKUP" ]] && mv -- "$BACKUP" "$OUT"
  die "could not replace the TMT bundle directory"
fi
mv -f -- "$TMP_ARCHIVE" "$ARCHIVE"
rm -rf -- "$BACKUP"

printf '\n  folder    %s  (%s)\n' "$OUT" "$(du -sh --apparent-size "$OUT" | cut -f1)"
printf '  tarball   %s  (%s)\n' "$ARCHIVE" "$(du -sh --apparent-size "$ARCHIVE" | cut -f1)"
printf '  node app refreshed, Chromium shell preserved from the existing archive\n'
