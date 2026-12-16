#!/usr/bin/env bash
# Owner: Time And Time Studio
# check-desktop-clean.sh — prove the TD desktop image carries no GNOME/nodejs.
#
# M8 removes GNOME (gdm/gnome-shell/mutter/gsd/gnome-session/control-center/
# xdg-desktop-portal-gnome) and nodejs.  This checks a composed tree and/or a
# package manifest for leftovers.  It also self-tests with a fake tree so the
# checker itself cannot silently pass (used by `make verify`).
#
# Usage:
#   check-desktop-clean.sh --tree DIR
#   check-desktop-clean.sh --packages FILE
#   check-desktop-clean.sh --selftest
set -euo pipefail

FORBIDDEN_BIN='gdm gnome-shell mutter gnome-session gnome-settings-daemon gsd- gnome-control-center xdg-desktop-portal-gnome'
# node/nodejs are matched as whole file names only: "kmod-static-nodes.service"
# and tmpfiles' "static-nodes-permissions.conf" are legitimate base files and
# must not trip the GNOME/nodejs gate on a full Fedora root.
FORBIDDEN_EXACT='node nodejs'
FORBIDDEN_PKG='^(gdm|gnome-shell|gnome-session|mutter|gnome-settings-daemon|gnome-control-center|xdg-desktop-portal-gnome|nodejs)([-.].*)?$'

fail=0
checked=0

scan_tree() {
  local tree="$1" name pat before=$fail
  [[ -d "$tree" ]] || {
    printf 'check-desktop: FAIL tree missing: %s\n' "$tree" >&2
    fail=$((fail + 1))
    return 1
  }
  checked=$((checked + 1))
  # Executables, libraries and systemd units only: those are what would keep a
  # GNOME session or node service alive.
  for pat in $FORBIDDEN_BIN; do
    while IFS= read -r -d '' hit; do
      printf 'check-desktop: FAIL %s contains %s\n' "$tree" "${hit#$tree/}" >&2
      fail=$((fail + 1))
    done < <(find "$tree/usr/bin" "$tree/usr/sbin" "$tree/usr/lib" \
                  "$tree/usr/lib64" "$tree/usr/lib/systemd" "$tree/etc/systemd" \
                  "$tree/opt" -maxdepth 3 \
                  \( -name "*${pat}*" -o -name "${pat}" \) -print0 2>/dev/null \
             | sort -z -u)
  done
  for pat in $FORBIDDEN_EXACT; do
    while IFS= read -r -d '' hit; do
      printf 'check-desktop: FAIL %s contains %s\n' "$tree" "${hit#$tree/}" >&2
      fail=$((fail + 1))
    done < <(find "$tree/usr/bin" "$tree/usr/sbin" "$tree/usr/lib" \
                  "$tree/usr/lib64" "$tree/opt" -maxdepth 3 \
                  \( -name "$pat" -o -name "$pat[0-9]*" \) -print0 2>/dev/null \
             | sort -z -u)
  done
  name="$(basename "$tree")"
  [[ -n "$name" ]] || name=tree
  ((fail == before)) || return 1
  return 0
}

scan_packages() {
  local file="$1" line pkg before=$fail
  [[ -f "$file" ]] || {
    printf 'check-desktop: FAIL package list missing: %s\n' "$file" >&2
    fail=$((fail + 1))
    return 1
  }
  checked=$((checked + 1))
  while IFS= read -r line; do
    pkg="${line%%#*}"
    pkg="${pkg//[[:space:]]/}"
    [[ -n "$pkg" ]] || continue
    if [[ "$pkg" =~ $FORBIDDEN_PKG ]]; then
      printf 'check-desktop: FAIL %s lists forbidden package %s\n' "$file" "$pkg" >&2
      fail=$((fail + 1))
    fi
  done <"$file"
  ((fail == before)) || return 1
  return 0
}

selftest() {
  local tmp bad=0 outer=$fail
  tmp="$(mktemp -d)"
  # Clean tree passes.
  if ! scan_tree "$tmp" >/dev/null 2>&1; then
    printf 'check-desktop: SELFTEST FAIL clean tree was rejected\n' >&2
    bad=$((bad + 1))
  fi
  # A gdm unit must be caught.
  mkdir -p "$tmp/usr/lib/systemd/system"
  : >"$tmp/usr/lib/systemd/system/gdm.service"
  if scan_tree "$tmp" >/dev/null 2>&1; then
    printf 'check-desktop: SELFTEST FAIL gdm.service was accepted\n' >&2
    bad=$((bad + 1))
  fi
  rm -f "$tmp/usr/lib/systemd/system/gdm.service"
  # Base systemd files containing "node" must not be mistaken for nodejs.
  : >"$tmp/usr/lib/systemd/system/kmod-static-nodes.service"
  if ! scan_tree "$tmp" >/dev/null 2>&1; then
    printf 'check-desktop: SELFTEST FAIL kmod-static-nodes was rejected\n' >&2
    bad=$((bad + 1))
  fi
  rm -f "$tmp/usr/lib/systemd/system/kmod-static-nodes.service"
  # A real node binary must still be caught (whole-name match).
  mkdir -p "$tmp/usr/bin"
  : >"$tmp/usr/bin/node"
  if scan_tree "$tmp" >/dev/null 2>&1; then
    printf 'check-desktop: SELFTEST FAIL usr/bin/node was accepted\n' >&2
    bad=$((bad + 1))
  fi
  rm -f "$tmp/usr/bin/node"
  # A nodejs pin must be caught, a commented one must not.
  printf 'nodejs\n# nodejs is gone\nbash\n' >"$tmp/packages.txt"
  if scan_packages "$tmp/packages.txt" >/dev/null 2>&1; then
    printf 'check-desktop: SELFTEST FAIL nodejs pin was accepted\n' >&2
    bad=$((bad + 1))
  fi
  printf '# nodejs\nbash\n' >"$tmp/packages.txt"
  if ! scan_packages "$tmp/packages.txt" >/dev/null 2>&1; then
    printf 'check-desktop: SELFTEST FAIL commented pin was rejected\n' >&2
    bad=$((bad + 1))
  fi
  rm -rf "$tmp"
  fail=$outer # expected detections are not failures of the checker
  if ((bad > 0)); then
    printf 'check-desktop: SELFTEST FAILED (%d)\n' "$bad" >&2
    return 1
  fi
  printf 'check-desktop: selftest OK (finds gdm + nodejs, ignores comments)\n'
  return 0
}

tree=""
packages=""
while (($#)); do
  case "$1" in
    --tree)
      tree="$2"
      shift 2
      ;;
    --packages)
      packages="$2"
      shift 2
      ;;
    --selftest)
      selftest
      exit $?
      ;;
    *)
      printf 'usage: %s [--tree DIR] [--packages FILE] [--selftest]\n' "$0" >&2
      exit 2
      ;;
  esac
done
if [[ -z "$tree" && -z "$packages" ]]; then
  printf 'usage: %s [--tree DIR] [--packages FILE] [--selftest]\n' "$0" >&2
  exit 2
fi

[[ -z "$tree" ]] || scan_tree "$tree"
[[ -z "$packages" ]] || scan_packages "$packages"

if ((fail > 0)); then
  printf 'check-desktop: FAILED (%d leftover(s) across %d input(s))\n' \
    "$fail" "$checked" >&2
  exit 1
fi
printf 'check-desktop: OK (no GNOME/nodejs in %d input(s))\n' "$checked"