#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMA/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
tma_ui_bootstrap 'TMV UPDATE' "$REPO_ROOT" "$ROOT/update.log" "$0" "$@"
tma_ui_begin 'TMV UPDATE'
tma_plan_singleton "action-${BASHPID}-update" 'TMV UPDATE'

VER="$(cat "$ROOT/APP_VERSION")"
NAME="tmv-$VER"
ARCHIVE="$APP_OUTPUT_DIR/$NAME.tar.gz"
OUT="$APP_OUTPUT_DIR/$NAME"
[[ -s "$ARCHIVE" ]] || { printf 'error: existing TMV archive is missing; cannot preserve its Chromium binary\n' >&2; exit 1; }
TMP_DIR="$(mktemp -d "$APP_OUTPUT_DIR/.tmv-update.XXXXXX")"
TMP_ARCHIVE="$APP_OUTPUT_DIR/.${NAME}.tar.gz.$$"
BACKUP="$APP_OUTPUT_DIR/.${NAME}.previous.$$"
cleanup() { rm -rf -- "$TMP_DIR" "$BACKUP"; rm -f -- "$TMP_ARCHIVE"; }
trap cleanup EXIT

tar -xzf "$ARCHIVE" -C "$TMP_DIR"
TMP_OUT="$TMP_DIR/$NAME"
[[ -x "$TMP_OUT/tmv" ]] || { printf 'error: existing TMV archive has no executable Chromium shell\n' >&2; exit 1; }
printf 'Refreshing TMV server and UI from source while preserving the existing Chromium shell.\n'
rm -rf -- "$TMP_OUT/public"
cp -a "$ROOT/public" "$TMP_OUT/public"
cp "$ROOT/server.js" "$ROOT/APP_VERSION" "$ROOT/TMV.desktop" "$ROOT/run-tmv.sh" "$TMP_OUT/"
cp "$ROOT/../TMA/scripts/select-vaapi-device.sh" "$TMP_OUT/"
cp "$ROOT/public/favicon.svg" "$TMP_OUT/favicon.svg"
chmod +x "$TMP_OUT/run-tmv.sh"
node "$ROOT/../TMA/scripts/prepare_app_bundle.cjs" "$TMP_OUT" tmv "$VER"
command -v desktop-file-validate >/dev/null && desktop-file-validate "$TMP_OUT/TMV.desktop" || true
tar -C "$TMP_DIR" -czf "$TMP_ARCHIVE" "$NAME"

if [[ -e "$OUT" ]]; then mv -- "$OUT" "$BACKUP"; fi
if ! mv -- "$TMP_OUT" "$OUT"; then
  [[ -e "$BACKUP" ]] && mv -- "$BACKUP" "$OUT"
  printf 'error: could not replace the TMV bundle directory\n' >&2
  exit 1
fi
mv -f -- "$TMP_ARCHIVE" "$ARCHIVE"
rm -rf -- "$BACKUP"
printf 'Updated bundle: %s\nArchive: %s\n' "$OUT" "$ARCHIVE"
