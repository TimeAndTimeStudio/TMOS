#!/usr/bin/env bash
# Owner: Time And Time Studio
# module-unit.sh <module_dir>... — install a module's systemd units into $DESTDIR.
#
# Units live in <module>/systemd/ and are named by the module's `services=` list
# (desktop entries are accepted but skipped: they belong to the launcher, not to
# PID 1).  This is the one place that decides where a unit goes, so packing and
# image assembly cannot drift apart.
#
# Usage: module-unit.sh <module_dir> [<module_dir>...]
# Env:   DESTDIR (required) — install root, e.g. /tmp/opencode/qemu-m8/rootfs
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=tools/td-module.sh
. "$HERE/td-module.sh"

DESTDIR="${DESTDIR:?module-unit: set DESTDIR}"
(($#)) || { echo "usage: module-unit.sh MODULE_DIR..." >&2; exit 2; }

installed=0
for dir in "$@"; do
  dir="$(cd -- "$dir" && pwd)"
  conf="$dir/module.conf"
  name="$(td_conf_get "$conf" name)"
  services="$(td_conf_get "$conf" services)"

  [[ -n "$services" ]] || continue
  IFS=, read -ra list <<<"$services"
  for entry in "${list[@]}"; do
    entry="$(printf '%s' "$entry" | tr -d '[:space:]')"
    [[ -n "$entry" ]] || continue
    case "$entry" in
      *.service)
        src="$dir/systemd/$entry"
        [[ -f "$src" ]] || {
          printf 'module-unit: %s declares %s but systemd/%s is missing\n' \
            "$name" "$entry" "$entry" >&2
          exit 1
        }
        mkdir -p "$DESTDIR/usr/lib/systemd/system"
        install -m 0644 "$src" "$DESTDIR/usr/lib/systemd/system/$entry"
        installed=$((installed + 1))
        ;;
      default|*.desktop)
        ;; # not a PID 1 unit
      *)
        printf 'module-unit: %s: unsupported service kind %s\n' "$name" "$entry" >&2
        exit 1
        ;;
    esac
  done
done

printf 'module-unit: installed %s unit(s) into %s\n' "$installed" \
  "${DESTDIR#/}"
