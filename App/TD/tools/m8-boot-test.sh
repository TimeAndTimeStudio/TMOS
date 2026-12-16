#!/usr/bin/env bash
# Owner: Time And Time Studio
# m8-boot-test.sh — gate for the M8 boot path.
#
# Runs two boots of the same image builder:
#   1. the real image: systemd boots, every [m8] check passes, the guest halts
#      itself;
#   2. negative control: the same image with a check script that fails on
#      purpose must report "[m8] RESULT FAIL" and a non-zero run, proving the
#      harness is not passing because nothing ran.
#
# Usage: m8-boot-test.sh [--skip-negative]
# Env: KVER, QEMU_TIMEOUT, M8_DISK_MB (passed through to qemu-m8-boot.sh)
set -euo pipefail

TD_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${TD_QEMU_OUT:-/tmp/opencode/qemu-m8}"
NEG="${M8_NEG_OUT:-/tmp/opencode/qemu-m8-negative}"
KERNEL="/boot/vmlinuz-${KVER:-$(uname -r)}"

SKIP_NEG=0
[[ "${1:-}" == "--skip-negative" ]] && SKIP_NEG=1

die() { printf 'm8-boot-test: %s\n' "$*" >&2; exit 1; }

# ------------------------------------------------------------------ real
printf 'm8-boot-test: booting the installed image\n'
TD_QEMU_OUT="$OUT" bash "$TD_ROOT/tools/qemu-m8-boot.sh" \
  || die 'installed image did not boot and pass its checks'

# -------------------------------------------------------- negative control
if ((SKIP_NEG)); then
  printf 'm8-boot-test: negative control skipped (--skip-negative)\n'
  printf 'm8-boot-test: PASS (boot only)\n'
  exit 0
fi

printf 'm8-boot-test: negative control\n'
TD_ROOT_TREE="$NEG/rootfs"
rm -rf "$NEG"
mkdir -p "$NEG"
bash "$TD_ROOT/tools/m8-rootfs.sh" "$TD_ROOT_TREE" >/dev/null

# Replace the passing script with one that always fails, keep the same unit
# wiring, and rebuild the image.
cat >"$TD_ROOT_TREE/usr/lib/tmos/m8-check.sh" <<'NEG'
#!/bin/bash
echo "[m8] booted negative control"
echo "[m8] PASS negative-control-ran"
echo "[m8] FAIL negative-control-by-design rc=1"
echo "[m8] RESULT FAIL"
sync
exec /usr/bin/systemctl --no-block poweroff
NEG
chmod 0755 "$TD_ROOT_TREE/usr/lib/tmos/m8-check.sh"

# The check unit is renamed so a stale marker from the real run cannot be
# mistaken for this one.
rm -f "$TD_ROOT_TREE/usr/lib/systemd/system/tmos-test.service" \
      "$TD_ROOT_TREE/usr/lib/systemd/system/tmos-m8.target.wants/tmos-test.service"
cat >"$TD_ROOT_TREE/usr/lib/systemd/system/tmos-neg.service" <<'UNIT'
[Unit]
Description=TMOS M8 negative control
[Service]
Type=oneshot
ExecStart=/bin/bash /usr/lib/tmos/m8-check.sh
StandardOutput=file:/dev/console
StandardError=file:/dev/console
UNIT
ln -s ../tmos-neg.service \
  "$TD_ROOT_TREE/usr/lib/systemd/system/tmos-m8.target.wants/tmos-neg.service"
bash "$TD_ROOT/tools/m8-image.sh" "$TD_ROOT_TREE" "$NEG/rootfs.img"

set +e
timeout --foreground "${QEMU_TIMEOUT:-300}" qemu-system-x86_64 \
  -machine q35,accel=kvm:tcg -cpu host -smp 2 -m 2048 \
  -kernel "$KERNEL" \
  -drive if=virtio,format=raw,file="$NEG/rootfs.img" \
  -append "root=/dev/vda rootfstype=ext4 rootwait rw console=ttyS0 loglevel=5 panic=-1 systemd.unit=tmos-m8.target" \
  -display none -serial stdio -monitor none -no-reboot -net none \
  >"$NEG/serial.log" 2>&1
neg_rc=$?
set -e

grep -q '^\[m8\] RESULT PASS' "$NEG/serial.log" 2>/dev/null && {
  printf 'm8-boot-test: NEGATIVE CONTROL PASSED — the harness cannot detect a\n' >&2
  printf '              broken check script; refusing to trust the real run\n' >&2
  exit 1
}
grep -q '^\[m8\] RESULT FAIL' "$NEG/serial.log" 2>/dev/null || {
  printf 'm8-boot-test: negative control produced no RESULT FAIL marker (rc=%s)\n' \
    "$neg_rc" >&2
  tail -30 "$NEG/serial.log" >&2 || true
  exit 1
}
printf 'm8-boot-test: negative control failed as designed\n'
printf 'm8-boot-test: PASS\n'
