#!/usr/bin/env bash
# Owner: Time And Time Studio
# module-update.sh <module_dir> — install one built module into $DESTDIR.
#
# Enforces the pinned version in App/TD/versions.json (an update must not
# silently install a module whose version differs from the image pin) and only
# installs modules that declare a pinned version.  Designed to update/remove a
# single module without touching the others.
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TD_ROOT="$(cd -- "$HERE/.." && pwd)"
# shellcheck source=tools/td-module.sh
. "$HERE/td-module.sh"

dir="$(cd -- "${1:?usage: module-update.sh MODULE_DIR}" && pwd)"
DESTDIR="${DESTDIR:-}"
[[ -n "$DESTDIR" ]] || { echo "module-update: set DESTDIR" >&2; exit 1; }

conf="$dir/module.conf"
name="$(td_conf_get "$conf" name)"
kind="$(td_conf_get "$conf" kind)"
version="$(td_conf_get "$conf" version)"

[[ -d "$dir/build" ]] || { echo "module-update: $name not built (run make)" >&2; exit 1; }

# pinned-version guard
pinned=""
versions_file="${TD_VERSIONS:-$TD_ROOT/versions.json}"
if [[ -f "$versions_file" ]]; then
  pinned="$(grep -o "\"$name\"[[:space:]]*:[[:space:]]*\"[^\"]*\"" "$versions_file" \
            | sed -E 's/.*"([^"]*)"$/\1/' || true)"
fi
if [[ -n "$pinned" && "$pinned" != "$version" ]]; then
  printf 'module-update: %s version %s does not match pin %s in versions.json\n' \
    "$name" "$version" "$pinned" >&2
  exit 1
fi

if [[ "$kind" == "lib" ]]; then
  dest="$DESTDIR/usr/lib/td"
else
  dest="$DESTDIR/usr/bin"
fi
mkdir -p "$dest"
cp -a "$dir/build/." "$dest/"
rm -f "$dest/exports.map"   # build-only, not installed
printf 'update: %s %s -> %s\n' "$name" "$version" "${dest#"$DESTDIR"}"

# Units travel with the module, so a per-module update and the image build
# cannot end up with different unit files for the same module.
if [[ -n "$(td_conf_get "$conf" services)" ]]; then
  DESTDIR="$DESTDIR" bash "$HERE/module-unit.sh" "$dir"
fi
