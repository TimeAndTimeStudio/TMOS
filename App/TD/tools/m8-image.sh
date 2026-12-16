#!/usr/bin/env bash
# Owner: Time And Time Studio
# m8-image.sh — turn the m8-rootfs.sh tree into a bootable ext4 root image.
#
# No root and no loop device: `mke2fs -d` copies the prepared tree straight
# into a fresh ext4 filesystem, which keeps the checksum reproducible on any
# developer machine. The image is sized from the tree, then left with 20 %
# headroom for /var/lib/systemd, journals and the test scratch space.
#
# Usage: m8-image.sh <tree-dir> <image-path>
# Env:
#   M8_MIN_SIZE_MB  floor for the image size (default: 256)
set -euo pipefail

TREE="${1:?usage: m8-image.sh <tree-dir> <image-path>}"
IMAGE="${2:?usage: m8-image.sh <tree-dir> <image-path>}"
MIN_MB="${M8_MIN_SIZE_MB:-256}"

die() { printf 'm8-image: %s\n' "$*" >&2; exit 1; }

[[ -d "$TREE/usr/lib/systemd" ]] || die "not an m8 root tree: $TREE"
[[ -f "$TREE/opt/tmos/bin/td-shell" ]] || die "payload missing in $TREE"

used_mb=$(( $(du -sm "$TREE" | cut -f1) ))
size_mb=$(( used_mb + used_mb / 5 + 16 ))
(( size_mb < MIN_MB )) && size_mb=$MIN_MB

rm -f "$IMAGE"
mkdir -p "$(dirname "$IMAGE")"
mke2fs -q -t ext4 -F -L TMOS-M8 -O ^has_journal -d "$TREE" "$IMAGE" \
  "$(( size_mb ))M"

# Label + UUID are read by the boot loader line the harness generates.
fsck.ext4 -fn "$IMAGE" >/dev/null || die 'fsck rejected the generated image'
printf 'm8-image: %s (%s MiB, tree %s MiB, label TMOS-M8)\n' "$IMAGE" \
  "$size_mb" "$used_mb"
