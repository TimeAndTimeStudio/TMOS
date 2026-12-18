#!/usr/bin/env bash
# Build and pack the TD desktop payload for the installed image.
#
# Output layout (installed by desktop.sh):
#   opt/tmos/bin/<prog>                 TD programs (compositor, shell, servers)
#   opt/tmos/lib/libtd-*.so*            TD libraries
#   usr/lib/systemd/system/*.service    session/compositor/server units
#   usr/share/tmos/td-payload.json      module versions
#
# Usage: build-td-payload.sh OUTPUT-DIR
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
out_dir=${1:-}
[[ -n $out_dir ]] || { echo 'usage: build-td-payload.sh OUTPUT-DIR' >&2; exit 2; }
TD_ROOT="$ROOT/App/TD"
[[ -x $TD_ROOT/tools/build-all.sh ]] || { echo 'build-td-payload: TD tools are missing.' >&2; exit 1; }
# shellcheck source=../App/TD/tools/td-module.sh
. "$TD_ROOT/tools/td-module.sh"

bash "$TD_ROOT/tools/build-all.sh"

work=$(mktemp -d "${TMOS_DATA_ROOT:?}/work/TMOS/tmp/td-payload.XXXXXX")
trap 'rm -rf "$work"' EXIT
stage=$work/root
mkdir -p "$stage/opt/tmos/bin" "$stage/opt/tmos/lib" "$stage/usr/lib/systemd/system" "$stage/usr/share/tmos"

versions="$stage/usr/share/tmos/td-payload.json"
printf '{\n' >"$versions"
first=1
while IFS= read -r dir; do
    name=$(td_conf_get "$dir/module.conf" name)
    kind=$(td_conf_get "$dir/module.conf" kind)
    version=$(td_conf_get "$dir/module.conf" version)
    [[ -n $name && -d $dir/build ]] || continue
    if [[ $kind == lib ]]; then
        for so in "$dir"/build/lib*.so*; do
            [[ -e $so ]] || continue
            cp -a "$so" "$stage/opt/tmos/lib/"
        done
    elif [[ $kind == prog ]]; then
        [[ -x $dir/build/$name ]] || continue
        cp -a "$dir/build/$name" "$stage/opt/tmos/bin/"
    else
        continue
    fi
    if compgen -G "$dir/systemd/*.service" >/dev/null; then
        cp -a "$dir"/systemd/*.service "$stage/usr/lib/systemd/system/"
    fi
    ((first)) || printf ',\n' >>"$versions"
    first=0
    printf '  "%s": "%s"' "$name" "$version" >>"$versions"
done < <(td_module_dirs "$TD_ROOT")
printf '\n}\n' >>"$versions"

for required in td-compositor td-shell td-session.service td-compositor.service; do
    case $required in
        *.service) path=$stage/usr/lib/systemd/system/$required ;;
        *) path=$stage/opt/tmos/bin/$required ;;
    esac
    [[ -e $path ]] || { echo "build-td-payload: $required is missing from the payload." >&2; exit 1; }
done

mkdir -p "$out_dir"
tar -C "$stage" -czf "$out_dir/td-payload.tar.gz" .
(cd "$out_dir" && sha256sum td-payload.tar.gz >td-payload.tar.gz.sha256)
printf 'build-td-payload: wrote %s (%s bytes)\n' \
    "$out_dir/td-payload.tar.gz" "$(stat -c %s "$out_dir/td-payload.tar.gz")"