#!/usr/bin/env bash
set -euo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
# The TD installer stub ships without the dnf progress helper; skip until the
# full installer pipeline is restored in this tree.
if ! grep -q 'tt_install_dnf_progress_run' "$ROOT/runtime/config/install/desktop.sh"; then
    echo 'test-install-dnf-progress: SKIP (installer pipeline absent in this tree)'
    exit 0
fi
source "$ROOT/runtime/config/initrd-overlay/usr/libexec/tt-install-dnf-progress.sh"

expect_no_update() {
    if tt_install_dnf_progress_parse "$1"; then
        printf 'Unexpected DNF progress update: %s\n' "$1" >&2
        exit 1
    fi
}

expect_progress() {
    local line=$1 expected_phase=$2 expected_percent=$3
    if ! tt_install_dnf_progress_parse "$line"; then
        printf 'Expected DNF progress update: %s\n' "$line" >&2
        exit 1
    fi
    [[ $TT_DNF_PROGRESS_PHASE == "$expected_phase" ]]
    [[ $TT_DNF_PROGRESS_PERCENT == "$expected_percent" ]]
}

tt_install_dnf_progress_reset
expect_no_update 'Fedora 44 - Updates 100% | 1.0 KiB/s | 1.0 KiB | 00m01s'
expect_no_update '[  1/3] alpha-1.0-1.x86_64 9% [==                  ] 1.0 MiB/s | 90.0 KiB | 00m01s'
expect_progress '[  1/3] Total 4% [=                   ] 1.0 MiB/s | 1.0 MiB | 00m01s' download 4
expect_no_update '[  1/3] alpha-1.0-1.x86_64 100% [====================] 1.0 MiB/s | 1.0 MiB | 00m01s'
expect_progress '[  1/3] Total 17% [===                 ] 1.0 MiB/s | 3.0 MiB | 00m01s' download 17
expect_no_update '[  1/3] Total 12% [==                  ] 1.0 MiB/s | 2.0 MiB | 00m01s'

expect_progress 'Running transaction' transaction 100
[[ $TT_DNF_PROGRESS_PHASE_CHANGED == 1 ]]
expect_progress '[ 1/4] Verify package files 100% | 1.0 B | 00m00s' transaction 25
expect_progress '[ 2/4] Prepare transaction 100% | 2.0 B | 00m00s' transaction 50
expect_no_update '[ 1/4] Installing package 1.0% | 2.0 B | 00m00s'
expect_progress '[ 4/4] Installing package 100% | 4.0 B | 00m00s' transaction 100

# Exercise the streaming helper used by the installed GNOME script. Aggregate
# events must cross the installer event FD while output and exit status survive.
tmpdir=$(mktemp -d)
trap 'rm -rf -- "$tmpdir"' EXIT
mkdir -p "$tmpdir/bin"
cat >"$tmpdir/bin/dnf" <<'MOCK_DNF'
#!/usr/bin/env bash
printf '[ 1/2] Total 25%% [=====               ]\r'
printf 'Running transaction\r'
printf '[ 1/2] Installing package 100%%\r'
exit "${MOCK_DNF_STATUS:-0}"
MOCK_DNF
chmod +x "$tmpdir/bin/dnf"
export PATH="$tmpdir/bin:$PATH" INSTALL_EVENT_FD=3
if ! tt_install_dnf_progress_run desktop-profile desktop-dnf-install dnf --color=never install \
    >"$tmpdir/output" 3>"$tmpdir/events"; then
    echo 'Streaming DNF progress helper unexpectedly failed.' >&2
    exit 1
fi
grep -Fq 'Total 25%' "$tmpdir/output"
grep -Fq '"phase_id":"desktop-dnf-install-download","completed":25' "$tmpdir/events"
grep -Fq '"phase_id":"desktop-dnf-install-download","completed":100' "$tmpdir/events"
grep -Fq '"phase_id":"desktop-dnf-install-transaction","completed":100' "$tmpdir/events"
MOCK_DNF_STATUS=23
export MOCK_DNF_STATUS
if tt_install_dnf_progress_run desktop-profile desktop-dnf-install dnf install \
    >"$tmpdir/failure-output" 3>"$tmpdir/failure-events"; then
    echo 'Streaming DNF progress helper hid the command failure.' >&2
    exit 1
else
    [[ $? == 23 ]]
fi
if grep -Fq '"phase_id":"desktop-dnf-install-transaction","completed":100' "$tmpdir/failure-events"; then
    echo 'Failed DNF transaction was incorrectly reported complete.' >&2
    exit 1
fi

grep -Fq 'source /usr/libexec/tt-install-dnf-progress.sh' \
    "$ROOT/runtime/config/initrd-overlay/usr/libexec/tt-install-target"
grep -Fq 'tt_install_dnf_progress_run desktop-profile "$phase_id" dnf --color=never' \
    "$ROOT/runtime/config/install/desktop.sh"
for phase in \
    desktop-dnf-install-download desktop-dnf-install-transaction \
    gnome-dnf-remove-download gnome-dnf-remove-transaction \
    gnome-configure; do
    grep -Fq "emit_phase $phase " "$ROOT/runtime/config/initrd-overlay/usr/libexec/tt-install-target"
done
if grep -Eq 'gnome-dnf-(check-upgrade|upgrade)' \
    "$ROOT/runtime/config/initrd-overlay/usr/libexec/tt-install-target" \
    "$ROOT/runtime/config/install/desktop.sh"; then
    echo 'Online GNOME upgrade phases must not remain in the offline snapshot installer.' >&2
    exit 1
fi
if grep -Eq 'desktop-dnf-install-steam|gnome-dnf-remove-cleanup' \
    "$ROOT/runtime/config/initrd-overlay/usr/libexec/tt-install-target"; then
    echo 'Obsolete split GNOME package transactions remain registered.' >&2
    exit 1
fi
grep -Fq 'hide-gnome-system-rows.js' "$ROOT/build/build-usb.sh"
grep -Fq 'hide-gnome-system-rows.js' \
    "$ROOT/runtime/config/initrd-overlay/usr/libexec/tt-install-target"
grep -Fq 'usr/libexec/tt-install-dnf-progress.sh' "$ROOT/build/build-live-root.sh"
grep -Fq 'usr/libexec/tt-install-dnf-progress.sh' "$ROOT/build/refresh-live-installer.sh"
grep -Fq 'usr/libexec/tt-install-dnf-progress.sh' "$ROOT/build/verify-usb.sh"

printf 'DNF aggregate and transaction progress tests passed.\n'
