#!/usr/bin/env bash
# Owner: Time And Time Studio
# Date: 2026-10-11 19:30 +0700
#
# Syncs the Node.js app (src/, web/, metadata) into an existing dist bundle
# without touching the packed Chromium app — use after ./pack.sh has run once
# and only the file manager code changed:
#
#   ./update.sh          -> dist/tmf-<version>/ refreshed (+ .tar.gz)
#
# The `tmf` binary, content_shell.pak and the rest of the Chromium pack stay
# exactly as they are.

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMB/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
tma_ui_bootstrap 'TMF UPDATE' "$REPO_ROOT" "$ROOT/update.log" "$0" "$@"
tma_ui_begin 'TMF UPDATE'
tma_plan_singleton "action-${BASHPID}-update" 'TMF UPDATE'

die() { printf 'error: %s\n' "$*" >&2; exit 1; }

command -v node >/dev/null || die "node is required to read the version"
VER="$(cat "$ROOT/APP_VERSION")"
DIST="$APP_OUTPUT_DIR"
OUT="$DIST/tmf-$VER"

[[ -d "$OUT" ]] || die "dist/tmf-$VER does not exist — run ./pack.sh first"

"$ROOT/install-deps.sh"

printf 'Updating the Node.js app in %s …\n' "$OUT"

rm -rf "$OUT/src" "$OUT/web" "$OUT/portal"
cp -a "$ROOT/src"        "$OUT/src"
cp -a "$ROOT/web"        "$OUT/web"
cp -a "$ROOT/portal"     "$OUT/portal"
"$OUT/portal/build-portal.sh" "$OUT/portal/tmf-portal"
cp "$ROOT/APP_VERSION"  "$OUT/APP_VERSION"
cp "$ROOT/run-tmf.sh"    "$OUT/run-tmf.sh"
cp "$ROOT/install.sh"    "$OUT/install.sh"
cp "$ROOT/install-policy.sh" "$OUT/install-policy.sh"
cp "$ROOT/TMF.desktop"   "$OUT/TMF.desktop"
cp "$ROOT/web/favicon.svg" "$OUT/favicon.svg"
date -u +%Y%m%dT%H%M%S%N > "$OUT/build-id"

chmod +x "$OUT/run-tmf.sh" "$OUT/install.sh" "$OUT/portal/tmf-portal"
chmod +x "$OUT/install-policy.sh"
chmod +x "$OUT"/src/disk-actions/tmf*

node "$ROOT/../TMB/scripts/prepare_app_bundle.cjs" "$OUT" tmf "$VER"
command -v desktop-file-validate >/dev/null && desktop-file-validate "$OUT/TMF.desktop"

tar -C "$DIST" -czf "$DIST/tmf-$VER.tar.gz" "tmf-$VER"

printf '\n  folder    %s  (%s)\n' "$OUT" "$(du -sh --apparent-size "$OUT" | cut -f1)"
printf '  tarball   %s  (%s)\n' "$DIST/tmf-$VER.tar.gz" "$(du -sh "$DIST/tmf-$VER.tar.gz" | cut -f1)"
printf '  node app synced, tmf binary untouched\n'
