#!/usr/bin/env bash
# Owner: Time And Time Studio
# qemu-m8-boot.sh — boot the TMOS M8 root image as a real installed system.
#
# Unlike qemu-m05-guest.sh there is no initramfs and no rdinit: the image's
# own /sbin/init (systemd) is PID 1, mounts its fstab through systemd, reaches
# multi-user.target and then runs tmos-test.service, which executes the
# installed-payload checks and halts the machine. The host script passes only
# when the serial log shows "[m8] RESULT PASS" and the guest stopped itself.
#
# Usage: qemu-m8-boot.sh [--no-run] [--keep]
# Env:
#   KVER         kernel to boot (default: uname -r)
#   TD_QEMU_OUT  scratch dir (default: /tmp/opencode/qemu-m8)
#   QEMU_TIMEOUT seconds before QEMU is killed (default: 300)
#   M8_DISK_MB   root image size floor (default: 256)
set -euo pipefail

TD_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
KVER="${KVER:-$(uname -r)}"
OUT="${TD_QEMU_OUT:-/tmp/opencode/qemu-m8}"
QEMU_TIMEOUT="${QEMU_TIMEOUT:-300}"

RUN=1
KEEP=0
while (($#)); do
  case "$1" in
    --no-run) RUN=0 ;;
    --keep) KEEP=1 ;;
    *) printf 'usage: %s [--no-run] [--keep]\n' "$0" >&2; exit 2 ;;
  esac
  shift
done

die() { printf 'qemu-m8-boot: %s\n' "$*" >&2; exit 1; }

command -v qemu-system-x86_64 >/dev/null || die 'qemu-system-x86_64 not found'
command -v mke2fs >/dev/null || die 'mke2fs not found'
KERNEL="/boot/vmlinuz-$KVER"
[[ -r "$KERNEL" ]] || die "kernel not readable: $KERNEL"

mkdir -p "$OUT"
TREE="$OUT/rootfs"
IMAGE="$OUT/rootfs.img"

bash "$TD_ROOT/tools/m8-rootfs.sh" "$TREE"
M8_MIN_SIZE_MB="${M8_DISK_MB:-256}" \
  bash "$TD_ROOT/tools/m8-image.sh" "$TREE" "$IMAGE"

ROOT_UUID=$(blkid -p -s UUID -o value "$IMAGE" 2>/dev/null || true)
[[ -n "$ROOT_UUID" ]] || die 'cannot read the root UUID from the image'
printf 'qemu-m8-boot: image UUID %s (root device /dev/vda)\n' "$ROOT_UUID"

# No initramfs means no udev to resolve /dev/disk/by-uuid, so the kernel is
# pointed at the virtio block device directly; the filesystem is pinned with
# rootfstype and rootwait covers device probe ordering. The first boot is
# read-write: systemd needs writable /var and /run, and the check service
# writes its scratch files and the result marker.
APPEND="root=/dev/vda rootfstype=ext4 rootwait rw console=ttyS0 loglevel=5"
APPEND+=" panic=-1 systemd.show_status=1 systemd.journald.forward_to_console=1"
APPEND+=" systemd.unit=tmos-m8.target"

if ((RUN == 0)); then
  printf 'qemu-m8-boot: --no-run; image at %s\n' "$IMAGE"
  printf 'qemu-m8-boot: append: %s\n' "$APPEND"
  exit 0
fi

printf 'qemu-m8-boot: booting image (%ss timeout)\n' "$QEMU_TIMEOUT"
set +e
timeout --foreground "$QEMU_TIMEOUT" qemu-system-x86_64 \
  -machine q35,accel=kvm:tcg -cpu host -smp 2 -m 2048 \
  -kernel "$KERNEL" \
  -drive if=virtio,format=raw,file="$IMAGE" \
  -append "$APPEND" \
  -display none -serial stdio -monitor none -no-reboot -net none \
  2>&1 | tee "$OUT/serial.log"
rc=${PIPESTATUS[0]}
set -e
printf 'qemu-m8-boot: QEMU exited rc=%s (log: %s)\n' "$rc" "$OUT/serial.log"

status=0
if ! grep -q '^\[m8\] RESULT PASS' "$OUT/serial.log"; then
  printf 'qemu-m8-boot: installed-system checks FAILED\n' >&2
  grep -E '^\[m8\]|systemd\[1\]: (Failed|Timed out)' "$OUT/serial.log" \
    | tail -60 >&2 || true
  status=1
else
  checks=$(grep -c '^\[m8\] PASS' "$OUT/serial.log" || true)
  printf 'qemu-m8-boot: %s checks passed on the booted system\n' "$checks"
fi
((KEEP)) || rm -rf "$TREE"
exit "$status"
