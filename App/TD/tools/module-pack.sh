#!/usr/bin/env bash
# Owner: Time And Time Studio
# module-pack.sh <module_dir> [outdir] — pack one built module into a tarball.
#
# The archive contains the built artifacts, Version and module.conf so an
# update can install/degrade a single module without rebuilding the image.
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TD_ROOT="$(cd -- "$HERE/.." && pwd)"
# shellcheck source=tools/td-module.sh
. "$HERE/td-module.sh"

dir="$(cd -- "${1:?usage: module-pack.sh MODULE_DIR [OUTDIR]}" && pwd)"
outdir="${2:-$TD_ROOT/build/packages}"
name="$(td_conf_get "$dir/module.conf" name)"
version="$(td_conf_get "$dir/module.conf" version)"

[[ -d "$dir/build" ]] || { echo "module-pack: $name not built (run make)" >&2; exit 1; }
mkdir -p "$outdir"
stage="$(mktemp -d "${TMPDIR:-/tmp}/td-pack.XXXXXX")"
trap 'rm -rf "$stage"' EXIT
mkdir -p "$stage/$name"
cp -a "$dir/build/." "$stage/$name/"
rm -f "$stage/$name/exports.map"   # build-only, not shipped
cp "$dir/Version" "$dir/module.conf" "$stage/$name/"
# Ship the systemd units with the module: an update must be able to install a
# new/changed unit, and the image builder reads them from the module tree.
if compgen -G "$dir/systemd/*.service" >/dev/null; then
  mkdir -p "$stage/$name/systemd"
  cp -a "$dir"/systemd/*.service "$stage/$name/systemd/"
fi
tar -C "$stage" -czf "$outdir/$name-$version.tar.gz" "$name"
printf 'pack: %s -> %s\n' "$name" "${outdir#$TD_ROOT/}/$name-$version.tar.gz"
