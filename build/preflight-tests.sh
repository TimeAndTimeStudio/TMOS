#!/usr/bin/env bash
set -Eeuo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$ROOT"
source "$ROOT/App/TMA/scripts/tma_ui.sh"

# During the Fedora build every guest step must show live percentage. This
# black-box step has no percentage to parse, so let it advance a deterministic
# 1/4..4/4 counter through the shared guest relay (no time-based estimates).
PREFLIGHT_STAGE=${TMOS_GUEST_STEP:-${TMOS_CLI_CURRENT_STAGE:-}}
PREFLIGHT_ITEMS=0
preflight_done() {
  PREFLIGHT_ITEMS=$((PREFLIGHT_ITEMS + 1))
  [[ -z $PREFLIGHT_STAGE ]] || tma_progress_update "$PREFLIGHT_STAGE" preflight-checks \
    "$PREFLIGHT_ITEMS" 4 checks counter
}
if [[ -n $PREFLIGHT_STAGE ]]; then
  tma_progress_phase "$PREFLIGHT_STAGE" preflight-checks 'Run TMOS pre-build regression checks' 4
fi

echo 'Pre-build check 1/4: shell syntax'
while IFS= read -r -d '' file; do bash -n "$file"; done < <(
  find build runtime/config/initrd-overlay -type f \( -name '*.sh' -o -path '*/usr/libexec/tt-install-target' \) -print0
)
while IFS= read -r -d '' file; do bash -n "$file"; done < <(
  find runtime/config/install -type f -name '*.sh' -print0
)
while IFS= read -r -d '' file; do bash -n "$file"; done < <(
  find runtime/config/first-boot-test/usr/libexec -type f -name 'tmos-*' -print0
)
bash -n build.sh install-dep-ffmpeg.sh write-usb.sh
preflight_done

echo 'Pre-build check 2/4: JavaScript syntax'
while IFS= read -r -d '' file; do node --check "$file"; done < <(
  find build tests -type f -name '*.cjs' -print0
)
preflight_done

echo 'Pre-build check 3/4: build/version, offline Fedora and UI regression tests'
node --test \
  tests/test-build-version-selection.cjs \
  tests/test-cloud-listing.cjs \
  tests/test-host-target-policy.cjs \
  tests/test-prompt-entry-layout.cjs \
  tests/test-write-usb-ui.cjs \
  tests/test-tmb-downloads-patch.cjs \
  tests/test-tmb-scrollbar-jump.cjs \
  tests/test-tmf-horizontal-scrollbar.cjs \
  tests/test-user-settings-rows.cjs \
  tests/test-mesa-scripts.cjs \
  tests/test-tms-kms-plane-selection.cjs \
  tests/test-tmb-window-state.cjs \
  tests/test-tmb-https-default.cjs \
  tests/test-server-i5-support.cjs \
  tests/test-live-tty-firmware.cjs \
  tests/test-app-server-systemd.cjs \
  tests/test-wifi-firmware.cjs \
  tests/test-tms-compositor-fd.cjs \
  tests/test-tms-preview-stability.cjs \
  tests/test-tms-capture-mask.cjs \
  tests/test-topbar-control-center.cjs \
  tests/test-timezone-lock.cjs \
  tests/test-installer-completion-screen.cjs \
  tests/test-qemu-build-controller.cjs \
  tests/test-verify-usb-media.cjs \
  tests/test-installer-body.cjs \
  tests/test-steam32-gl.cjs \
  tests/test-chromium-shell-audit.cjs \
  tests/test-first-boot-diagnostics.cjs \
  tests/test-first-boot-check.cjs \
  tests/test-tmb-locked-settings-page.cjs \
  tests/test-ui-css.cjs
preflight_done

echo 'Pre-build check 4/4: installer progress, RPM resolver, firmware and native fixtures'
bash tests/test-install-desktop-profile.sh
bash tests/test-resolve-packages.sh
bash tests/test-prune-firmware.sh
bash tests/test-media-lock.sh
bash App/TMS/tests/media/run-capture-mask-reader-fixture.sh
bash App/TMS/tests/media/run-capture-mask-gpu-fixture.sh
preflight_done

echo 'All pre-build regression checks passed.'
