#!/usr/bin/env bash
set -Eeuo pipefail
ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

seed() {
  local root=$1
  for dir in amdgpu i915 xe intel rtl_nic wifi-test rtl_bt qca brcm mediatek mrvl; do
    mkdir -p "$root/$dir"
    printf '%s\n' "$dir firmware" >"$root/$dir/test.bin"
  done
  # Bluetooth vs Wi-Fi firmware in shared vendor folders.
  printf bt >"$root/intel/ibt-0041-0041.sfi"
  printf ddc >"$root/intel/ibt-0041-0041.ddc"
  printf wifi >"$root/brcm/brcmfmac43455-sdio.bin"
  printf bt >"$root/brcm/brcmfmac43455-sdio.hcd"
  printf bt >"$root/mediatek/BT_RAM_CODE_MT7961_1.bin"
  printf bt >"$root/mrvl/btmrvl.bin"
}
prune() {
  TMOS_CLI_SESSION=1 TMOS_CLI_EVENT_FILE=/dev/null \
    bash "$ROOT/build/prune-firmware.sh" "$1" "$2" "$3" "${4:-intel}" "${5:-all}" >/dev/null
}

seed "$tmp/amd"
prune "$tmp/amd" off amd
[[ -s $tmp/amd/amdgpu/test.bin && ! -e $tmp/amd/i915 && ! -e $tmp/amd/xe ]]
[[ -s $tmp/amd/intel/test.bin && -s $tmp/amd/rtl_nic/test.bin && ! -e $tmp/amd/wifi-test ]]
# Intel Bluetooth is kept by default; every other vendor's Bluetooth files go.
[[ -s $tmp/amd/intel/ibt-0041-0041.sfi && -s $tmp/amd/intel/ibt-0041-0041.ddc ]]
[[ ! -e $tmp/amd/rtl_bt && ! -e $tmp/amd/qca && ! -e $tmp/amd/mrvl/btmrvl.bin ]]

seed "$tmp/intel"
prune "$tmp/intel" off intel
[[ ! -e $tmp/intel/amdgpu && -s $tmp/intel/i915/test.bin && -s $tmp/intel/xe/test.bin ]]
[[ -s $tmp/intel/intel/test.bin && -s $tmp/intel/rtl_nic/test.bin && ! -e $tmp/intel/wifi-test ]]

seed "$tmp/both"
prune "$tmp/both" off both
[[ -s $tmp/both/amdgpu/test.bin && -s $tmp/both/i915/test.bin && -s $tmp/both/xe/test.bin ]]

# Console-only profiles install no GPU firmware package at all.
seed "$tmp/none"
prune "$tmp/none" off none
[[ ! -e $tmp/none/amdgpu && ! -e $tmp/none/i915 && ! -e $tmp/none/xe ]]
[[ -s $tmp/none/intel/test.bin && -s $tmp/none/rtl_nic/test.bin ]]

seed "$tmp/wifi"
prune "$tmp/wifi" on amd
[[ -s $tmp/wifi/amdgpu/test.bin && -s $tmp/wifi/i915/test.bin && -s $tmp/wifi/wifi-test/test.bin ]]
# Wi-Fi keeps the vendor folders, so only the Bluetooth-only files leave them.
[[ ! -e $tmp/wifi/brcm/brcmfmac43455-sdio.hcd && -s $tmp/wifi/brcm/brcmfmac43455-sdio.bin ]]
[[ ! -e $tmp/wifi/mediatek/BT_RAM_CODE_MT7961_1.bin && -s $tmp/wifi/mediatek/test.bin ]]
[[ -s $tmp/wifi/intel/ibt-0041-0041.sfi ]]

seed "$tmp/no-bt"
prune "$tmp/no-bt" on amd off
[[ ! -e $tmp/no-bt/intel/ibt-0041-0041.sfi && ! -e $tmp/no-bt/intel/ibt-0041-0041.ddc ]]
[[ ! -e $tmp/no-bt/rtl_bt && -s $tmp/no-bt/brcm/brcmfmac43455-sdio.bin ]]

seed_family() {
  local root=$1
  mkdir -p "$root/i915" "$root/amdgpu" "$root/xe" "$root/rtl_nic"
  for name in adlp_dmc.bin adlp_guc_70.bin tgl_guc_70.bin tgl_huc.bin bxt_dmc.bin; do
    printf '%s\n' "$name" >"$root/i915/$name"
  done
  for name in dimgrey_cavefish_ce.bin beige_goby_dmcub.bin navy_flounder_ce.bin; do
    printf '%s\n' "$name" >"$root/amdgpu/$name"
  done
  printf xe >"$root/xe/x.bin"
  printf nic >"$root/rtl_nic/x.bin"
}

seed_family "$tmp/family-adlp"
prune "$tmp/family-adlp" off intel intel adlp
[[ -s $tmp/family-adlp/i915/adlp_dmc.bin && -s $tmp/family-adlp/i915/tgl_guc_70.bin && -s $tmp/family-adlp/i915/tgl_huc.bin ]]
[[ ! -e $tmp/family-adlp/i915/bxt_dmc.bin && ! -e $tmp/family-adlp/xe && ! -e $tmp/family-adlp/amdgpu ]]
[[ -s $tmp/family-adlp/rtl_nic/x.bin ]]

seed_family "$tmp/family-navi"
prune "$tmp/family-navi" off amd intel navi23
[[ -s $tmp/family-navi/amdgpu/dimgrey_cavefish_ce.bin && -s $tmp/family-navi/amdgpu/beige_goby_dmcub.bin ]]
[[ ! -e $tmp/family-navi/amdgpu/navy_flounder_ce.bin && ! -e $tmp/family-navi/i915 && ! -e $tmp/family-navi/xe ]]
[[ -s $tmp/family-navi/rtl_nic/x.bin ]]

seed_family "$tmp/family-both"
prune "$tmp/family-both" off both intel both
[[ -s $tmp/family-both/i915/adlp_dmc.bin && -s $tmp/family-both/amdgpu/dimgrey_cavefish_ce.bin ]]
[[ ! -e $tmp/family-both/xe && ! -e $tmp/family-both/i915/bxt_dmc.bin && ! -e $tmp/family-both/amdgpu/navy_flounder_ce.bin ]]

mkdir -p "$tmp/missing-intel/rtl_nic"
printf firmware >"$tmp/missing-intel/rtl_nic/fw.bin"
if prune "$tmp/missing-intel" off intel 2>/dev/null; then
  echo 'Expected selected Intel target without GPU firmware to fail.' >&2
  exit 1
fi
printf 'prune-firmware fixture passed.\n'
