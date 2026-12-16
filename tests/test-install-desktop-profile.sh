#!/usr/bin/env bash
# Regression checks for the M8 TD desktop profile (GNOME/nodejs removal).
#
# The real Fedora image needs root (dnf/dracut), so this test covers everything
# that can be verified on a normal developer account: the profile contents, the
# installer script invariants, the offline package resolver wiring and the
# removal checker's own selftest.
set -euo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
CLEAN="$ROOT/App/TD/tools/check-desktop-clean.sh"
PROFILE="$ROOT/config/packages/desktop-profile.txt"
INSTALL="$ROOT/runtime/config/install/desktop.sh"
VERIFY="$ROOT/runtime/config/first-boot-test/usr/libexec/tmos-verify-desktop"

fail() {
    printf 'test-install-desktop-profile: FAIL %s\n' "$*" >&2
    exit 1
}

[[ -s $PROFILE ]] || fail 'desktop-profile.txt missing'
[[ -x $INSTALL ]] || fail 'install/desktop.sh missing or not executable'
[[ -x $VERIFY ]] || fail 'tmos-verify-desktop missing or not executable'

bash -n "$INSTALL" || fail 'desktop.sh has a syntax error'
bash -n "$VERIFY" || fail 'tmos-verify-desktop has a syntax error'

# The TD desktop must not install the GNOME stack or nodejs, and the old GNOME
# profile is kept only as a reference that the checker must reject.
bash "$CLEAN" --packages "$PROFILE" >/dev/null ||
    fail 'desktop-profile.txt contains GNOME/nodejs packages'
legacy_probe=$(mktemp)
printf 'gdm\nnodejs\ngnome-shell\n' >"$legacy_probe"
if bash "$CLEAN" --packages "$legacy_probe" >/dev/null 2>&1; then
    rm -f "$legacy_probe"
    fail 'the checker accepted a legacy GNOME/nodejs package list'
fi
rm -f "$legacy_probe"
bash "$CLEAN" --selftest >/dev/null || fail 'check-desktop-clean selftest failed'

# Installer invariants: the TD session is preferred when its unit is present
# (full payload), with the headless compositor unit as the fallback.
grep -q 'systemctl enable td-session.service' "$INSTALL" ||
    fail 'desktop.sh does not enable td-session'
grep -q 'systemctl enable td-compositor.service' "$INSTALL" ||
    fail 'desktop.sh lost the td-compositor fallback'
grep -q 'tmos-verify-desktop' "$INSTALL" ||
    fail 'desktop.sh does not run tmos-verify-desktop'
grep -q 'dnf --color=never -y remove' "$INSTALL" ||
    fail 'desktop.sh does not remove the GNOME/nodejs packages'

# Kanit is vendored, not a Fedora package: the profile must not pin a font
# package for it, and desktop.sh must install the vendored overlay + helper.
if grep -v '^[[:space:]]*#' "$PROFILE" | grep -qi 'kanit'; then
    fail 'desktop-profile.txt still pins a Kanit font package'
fi
grep -q 'usr/share/fonts/tmos/kanit' "$INSTALL" ||
    fail 'desktop.sh does not install the vendored Kanit fonts'
grep -q 'tmos-configure-kanit-fonts' "$INSTALL" ||
    fail 'desktop.sh does not run tmos-configure-kanit-fonts'
[[ -d "$ROOT/runtime/config/desktop/usr/share/fonts/tmos/kanit" ]] ||
    fail 'vendored Kanit TTF directory is missing'
grep -q 'repo/desktop' "$ROOT/build/build-usb.sh" ||
    fail 'build-usb.sh does not stage the desktop overlay'

# Verifier invariants: the gdm display-manager symlink and node packages are
# both checked.
grep -q 'display-manager.service' "$VERIFY" ||
    fail 'tmos-verify-desktop does not check display-manager.service'
grep -q 'nodejs' "$VERIFY" || fail 'tmos-verify-desktop does not check nodejs'

# The media must carry the TD installer script, its profile and the verifier.
grep -q 'install/desktop.sh' "$ROOT/build/build-usb.sh" ||
    fail 'build-usb.sh does not stage install/desktop.sh'
grep -q 'repo/install/desktop-profile.txt' "$ROOT/build/build-usb.sh" ||
    fail 'build-usb.sh does not stage the desktop profile'
grep -q 'repo/install/tmos-verify-desktop' "$ROOT/build/build-usb.sh" ||
    fail 'build-usb.sh does not stage the desktop verifier'

# Offline payload + host checks must know about the TD profile.
grep -q 'desktop-profile.txt' "$ROOT/build/resolve-packages.sh" ||
    fail 'resolve-packages.sh does not include desktop-profile.txt'
grep -q 'desktop-profile.txt' "$ROOT/build/check-host.sh" ||
    fail 'check-host.sh does not require desktop-profile.txt'

printf 'test-install-desktop-profile: ok\n'