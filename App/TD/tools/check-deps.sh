#!/usr/bin/env bash
# Owner: Time And Time Studio
# check-deps.sh — enforce the TD allowed-ABI list (plan section 4.3).
#
# Inspects every built artifact (.so / executable) under App/TD/modules/*/build
# with `ldd` and fails if it links a forbidden library or anything outside the
# allow-list.  Wayland/Vulkan usage is later allowed to *link* libwayland but
# never to link the Vulkan loader, GTK, etc.
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TD_ROOT="$(cd -- "$HERE/.." && pwd)"
MODULES_ROOT="${TD_MODULES_ROOT:-$TD_ROOT/modules}"

# Substrings that must never appear in a TD link closure.
FORBIDDEN_RE='libgtk|libgdk|libgdk_pixbuf|libadwaita|libQt|libwlroots|libweston|libcairo|libpango|libpangocairo|libfreetype|libharfbuzz|libinput|libxkbcommon|libdrm|libgbm|libseat|libglib|libgio|libgobject|libdbus|libpipewire|libspa-|libX11|libxcb|libEGL|libGL|libvulkan|libwayland-egl'

# Base names (soname minus `.so*`) allowed to appear.
# `libwayland-{client,server}` are permitted by plan 4.3; on Fedora they pull
# `libffi` (and nothing else) into their closure, so it is allowed too.
ALLOWED_RE='^(linux-vdso|ld-linux.*|libc|libm|libdl|libpthread|librt|libgcc_s|libtd-[a-z-]+|libwayland-client|libwayland-server|libffi)$'

# Names found by ldd are of the form "libfoo.so.1 => /path (0x...)".
soname_of() { printf '%s' "${1%% *}"; }

# Base name for the allow-list (strip any directory and `.so...` suffix).
base_of() {
  local b="${1##*/}"
  printf '%s' "${b%%.so*}"
}

fail=0
seen=0
while IFS= read -r dir; do
  build="$dir/build"
  [[ -d "$build" ]] || continue
  while IFS= read -r -d '' art; do
    # only ELF shared objects / executables
    file "$art" 2>/dev/null | grep -q 'ELF' || continue
    seen=$((seen + 1))
    while IFS= read -r lddline; do
      # strip leading whitespace (ldd indents entries with a tab)
      lddline="${lddline#"${lddline%%[![:space:]]*}"}"
      [[ "$lddline" == *'=>'* || "$lddline" == /* ]] || continue
      so="$(soname_of "$lddline")"
      [[ -n "$so" ]] || continue
      base="$(base_of "$so")"
      if [[ "$so" =~ $FORBIDDEN_RE ]]; then
        printf 'check-deps: FAIL %s links forbidden library %s\n' "${art#$TD_ROOT/}" "$so" >&2
        fail=$((fail + 1))
      elif ! [[ "$base" =~ $ALLOWED_RE ]]; then
        printf 'check-deps: FAIL %s links non-allowlisted library %s\n' "${art#$TD_ROOT/}" "$so" >&2
        fail=$((fail + 1))
      fi
    done < <(ldd "$art" 2>/dev/null || true)
  done < <(find "$build" -type f \( -name '*.so*' -o -perm -u+x \) -print0 2>/dev/null)
done < <(find "$MODULES_ROOT" -mindepth 1 -maxdepth 1 -type d | sort)

if [[ $seen -eq 0 ]]; then
  printf 'check-deps: no built artifacts found (run make first)\n' >&2
  exit 2
fi
if [[ $fail -gt 0 ]]; then
  printf 'check-deps: FAILED (%d violation(s)) across %d artifacts\n' "$fail" "$seen" >&2
  exit 1
fi
# --- image compose pins (M8): versions.json vs module.conf vs artifacts ---
versions_file="${TD_VERSIONS:-$TD_ROOT/versions.json}"
pins=0
pin_fail=0
if [[ -f "$versions_file" ]]; then
  while IFS= read -r line; do
    name="$(sed -E 's/^[[:space:]]*"([^"]+)".*/\1/' <<<"$line")"
    ver="$(sed -E 's/.*:[[:space:]]*"([^"]+)".*/\1/' <<<"$line")"
    [[ -n "$name" && -n "$ver" ]] || continue
    mod="$MODULES_ROOT/$name"
    if [[ ! -f "$mod/module.conf" ]]; then
      printf 'check-compose: FAIL %s is pinned but has no module.conf\n' "$name" >&2
      pin_fail=$((pin_fail + 1))
      continue
    fi
    conf_ver="$(sed -n 's/^version[[:space:]]*=[[:space:]]*//p' "$mod/module.conf" | head -1)"
    if [[ "$conf_ver" != "$ver" ]]; then
      printf 'check-compose: FAIL %s pinned %s but module.conf says %s\n' \
        "$name" "$ver" "$conf_ver" >&2
      pin_fail=$((pin_fail + 1))
      continue
    fi
    kind="$(sed -n 's/^kind[[:space:]]*=[[:space:]]*//p' "$mod/module.conf" | head -1)"
    if [[ "$kind" == "lib" ]]; then
      art="$mod/build/lib${name#lib}.so.1"
    else
      art="$mod/build/$name"
    fi
    if [[ ! -e "$art" ]]; then
      printf 'check-compose: FAIL %s artifact missing (%s)\n' "$name" \
        "${art#$TD_ROOT/}" >&2
      pin_fail=$((pin_fail + 1))
      continue
    fi
    pins=$((pins + 1))
  done < <(grep -oE '^[[:space:]]*"[^"]+"[[:space:]]*:[[:space:]]*"[^"]+"' "$versions_file" || true)
fi
if [[ $pin_fail -gt 0 ]]; then
  printf 'check-compose: FAILED (%d pin problem(s))\n' "$pin_fail" >&2
  exit 1
fi
if [[ -f "$versions_file" ]]; then
  printf 'check-compose: OK (%d pinned modules match module.conf + build)\n' \
    "$pins"
fi
# --- M8 desktop cleanliness: no GNOME/nodejs in the desktop profile ---
desktop_profile="$TD_ROOT/../../config/packages/desktop-profile.txt"
if [[ -f "$desktop_profile" ]]; then
  if ! bash "$HERE/check-desktop-clean.sh" --packages "$desktop_profile" >/dev/null; then
    printf 'check-desktop: FAILED (desktop-profile.txt lists GNOME/nodejs)\n' >&2
    exit 1
  fi
  bash "$HERE/check-desktop-clean.sh" --selftest
fi
printf 'check-deps: OK (%d artifacts, allow-ABI only)\n' "$seen"
