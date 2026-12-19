#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$ROOT/App/TMB/scripts/tma_ui.sh"
source "$ROOT/config/release.conf"
# Disk selection, confirmation and sudo authentication happen before the UI.
exec node "$ROOT/build/write-usb.cjs" \
    --default-image "$TMOS_TMOS_OUTPUT_ROOT/usb/tmos-$DISTRO_VERSION-x86_64.img" "$@"
