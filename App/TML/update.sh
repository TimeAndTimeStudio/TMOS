#!/usr/bin/env bash
# Owner: Time And Time Studio
# Date: 2026-10-10 +0700
#
# Syncs the Node.js app (src/, web/, metadata) into an existing dist bundle
# without touching the packed Chromium app — use after ./pack.sh has run once
# and only the launcher code changed:
#
#   ./update.sh          -> dist/tml-<version>/ refreshed (+ .tar.gz)
#
# The `tml` binary, content_shell.pak and the rest of the Chromium pack stay
# exactly as they are.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMA/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
tma_ui_bootstrap 'TML UPDATE' "$REPO_ROOT" "$ROOT/update.log" "$0" "$@"
tma_ui_begin 'TML UPDATE'
tma_plan_singleton "action-${BASHPID}-update" 'TML UPDATE'

die() { printf 'error: %s\n' "$*" >&2; exit 1; }

command -v node >/dev/null || die "node is required to read the version"
VER="$(cat "$ROOT/APP_VERSION")"
DIST="$APP_OUTPUT_DIR"
OUT="$DIST/tml-$VER"

[[ -d "$OUT" ]] || die "dist/tml-$VER does not exist — run ./pack.sh first"

printf 'Updating the Node.js app in %s …\n' "$OUT"

rm -rf "$OUT/src" "$OUT/web" "$OUT/bundled-instances" "$OUT/bundled-paper"
cp -a "$ROOT/src"        "$OUT/src"
cp -a "$ROOT/web"        "$OUT/web"
cp -a "$ROOT/bundled-instances" "$OUT/bundled-instances"
cp "$ROOT/APP_VERSION"  "$OUT/APP_VERSION"
cp "$ROOT/run-tml.sh"    "$OUT/run-tml.sh"
cp "$ROOT/TML.desktop"   "$OUT/TML.desktop"
cp "$ROOT/web/favicon.svg" "$OUT/favicon.svg"

chmod +x "$OUT/run-tml.sh"

node "$ROOT/../TMA/scripts/prepare_app_bundle.cjs" "$OUT" tml "$VER"
command -v desktop-file-validate >/dev/null && desktop-file-validate "$OUT/TML.desktop"

tar -C "$DIST" -czf "$DIST/tml-$VER.tar.gz" "tml-$VER"

printf '\n  folder    %s  (%s)\n' "$OUT" "$(du -sh --apparent-size "$OUT" | cut -f1)"
printf '  tarball   %s  (%s)\n' "$DIST/tml-$VER.tar.gz" "$(du -sh "$DIST/tml-$VER.tar.gz" | cut -f1)"
printf '  node app synced, tml binary untouched\n'
