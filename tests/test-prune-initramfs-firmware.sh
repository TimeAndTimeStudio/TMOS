#!/usr/bin/env bash
set -Eeuo pipefail
ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
mkdir -p "$tmp/bin" "$tmp/source/build"
cp "$ROOT/build/prune-initramfs-firmware.sh" "$tmp/source/build/prune-initramfs-firmware.sh"
cp "$ROOT/build/prune-firmware.sh" "$tmp/source/build/prune-firmware.sh"
cat >"$tmp/bin/lsinitrd" <<'MOCK'
#!/usr/bin/env bash
set -e
if [[ $1 == --unpackearly ]]; then exit 6; fi
if [[ $1 == --unpack ]]; then
  mkdir -p usr/lib/firmware/{amdgpu,i915,xe,intel,rtl_nic,unrelated}
  for dir in amdgpu i915 xe intel rtl_nic unrelated; do printf fw >"usr/lib/firmware/$dir/test.bin"; done
  printf fw >"usr/lib/firmware/amdgpu/dimgrey_cavefish_ce.bin"
  printf fw >"usr/lib/firmware/i915/adlp_dmc.bin"
  printf fw >"usr/lib/firmware/i915/tgl_guc_70.bin"
  printf fw >"usr/lib/firmware/i915/tgl_huc.bin"
  exit 0
fi
exit 2
MOCK
cat >"$tmp/bin/cpio" <<'MOCK'
#!/usr/bin/env bash
cat >/dev/null
printf archive
MOCK
cat >"$tmp/bin/zstd" <<'MOCK'
#!/usr/bin/env bash
cat
MOCK
cat >"$tmp/bin/sudo" <<'MOCK'
#!/usr/bin/env bash
exec "$@"
MOCK
chmod +x "$tmp/bin/"*
printf original >"$tmp/initramfs.img"
PATH="$tmp/bin:$PATH" bash "$tmp/source/build/prune-initramfs-firmware.sh" "$tmp/initramfs.img" >"$tmp/output.log"
grep -Fq 'no early microcode archive (lsinitrd exit 6)' "$tmp/output.log"
grep -Fq 'Pruned initramfs firmware' "$tmp/output.log"
[[ $(cat "$tmp/initramfs.img") == archive ]]
printf 'initramfs pruning fixture passed.\n'
