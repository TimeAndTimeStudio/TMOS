#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMB/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$TMOS_APP_OUTPUT_ROOT/TMB"
tma_ui_bootstrap 'TMA PACK' "$REPO_ROOT" "$ROOT/pack.log" "$0" "$@"
tma_ui_begin 'TMA PACK'
tma_plan_singleton "action-${BASHPID}-pack" 'TMA PACK'
[[ $# == 1 && $1 == browser ]] || { echo 'Usage: ./pack.sh browser' >&2; exit 2; }
command -v node >/dev/null || { echo 'error: node is required' >&2; exit 1; }
RUNTIME="$TMOS_APP_WORK_ROOT/TMB/browser"
VERSION=$(cat "$ROOT/APP_VERSION")
[[ $VERSION =~ ^[A-Za-z0-9][A-Za-z0-9._+-]*$ ]] || { echo 'Invalid APP_VERSION.' >&2; exit 1; }
for file in tmb tmb-bin TMB.desktop tmb.svg icudtl.dat resources.pak; do
    [[ -s "$RUNTIME/$file" ]] || { printf 'Missing browser runtime: %s\n' "$RUNTIME/$file" >&2; exit 1; }
done
rm -rf -- "$RUNTIME/extensions"
"$ROOT/scripts/install_tmb_desktop.sh" "$RUNTIME" --stage-only
printf '%s\n' "$VERSION" >"$RUNTIME/APP_VERSION"
node "$ROOT/scripts/prepare_app_bundle.cjs" "$RUNTIME" tmb "$VERSION"
OUT="$APP_OUTPUT_DIR/browser"
mkdir -p "$OUT"
ARCHIVE="$OUT/tmb-$VERSION.tar.gz"
temporary=$(mktemp "$OUT/.tmb-package.XXXXXX")
trap 'rm -f -- "$temporary"' EXIT
# Include the complete staged runtime, rather than maintaining a second list.
tar -C "$RUNTIME" --transform="flags=r;s,^\.,tmb-$VERSION," -czf "$temporary" .
chmod 0644 "$temporary"
mv -f -- "$temporary" "$ARCHIVE"
printf 'Packed browser: %s\n' "$ARCHIVE"
