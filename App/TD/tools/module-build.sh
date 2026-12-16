#!/usr/bin/env bash
# Owner: Time And Time Studio
# module-build.sh <module_dir> — build one TD module from its module.conf.
#
#   lib  -> build/libtd-<name>.so.<abi>  (+ .so dev symlink), soname versioned,
#           exports only td_* symbols via a linker version script.
#   prog -> build/<name>
#
# C17 strict (-std=c17 -Wall -Wextra -Werror).  No build system beyond make/cc.
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TD_ROOT="$(cd -- "$HERE/.." && pwd)"
# shellcheck source=tools/td-module.sh
. "$HERE/td-module.sh"

dir="${1:?usage: module-build.sh MODULE_DIR}"
dir="$(cd -- "$dir" && pwd)"
conf="$dir/module.conf"
[[ -f "$conf" ]] || { echo "module-build: missing $conf" >&2; exit 1; }

name="$(td_conf_get "$conf" name)"
kind="$(td_conf_get "$conf" kind)"
version="$(td_conf_get "$conf" version)"
abi="$(td_conf_get "$conf" abi_version)"
abi="${abi:-1}"
soname="$(td_conf_get "$conf" soname)"

CC="${CC:-cc}"
CFLAGS=(-std=c17 -O2 -Wall -Wextra -Werror -fPIC -D_GNU_SOURCE
        -DTD_MODULE_NAME="\"$name\"" -DTD_MODULE_VERSION="\"$version\""
        -DTD_MODULE_ABI="$abi")

build="$dir/build"
rm -rf "$build"
mkdir -p "$build"

# include paths: this module + each lib dependency's public src dir
incs=(-I"$dir/src")
[[ -d "$dir/include" ]] && incs+=(-I"$dir/include")
libs_flags=()
while IFS= read -r dep; do
  [[ -z "$dep" ]] && continue
  depdir="$TD_ROOT/modules/$dep"
  [[ -d "$depdir" ]] || continue
  [[ -d "$depdir/src" ]] && incs+=(-I"$depdir/src")
  [[ -d "$depdir/include" ]] && incs+=(-I"$depdir/include")
  # link only when the dependency is a library
  if [[ "$(td_conf_get "$depdir/module.conf" kind)" == "lib" ]]; then
    libs_flags+=(-L"$depdir/build" "-l${dep#lib}")
  fi
done < <(td_conf_list "$conf" deps)

# System library dependencies declared via `pkgconfig` (comma-separated
# pkg-config module names).  Used only for libraries the allowed-ABI list
# permits (e.g. libwayland-server) that no TD module provides.
while IFS= read -r pc; do
  [[ -z "$pc" ]] && continue
  # shellcheck disable=SC2207  # intentional word-splitting of pkg-config output
  libs_flags+=($(pkg-config --cflags --libs "$pc"))
done < <(td_conf_list "$conf" pkgconfig)

# Test-only pkg-config modules (e.g. libwayland-client): never linked into the
# library, but diagnostic probe binaries may be clients themselves.
probe_flags=()
while IFS= read -r pc; do
  [[ -z "$pc" ]] && continue
  # shellcheck disable=SC2207
  probe_flags+=($(pkg-config --cflags --libs "$pc"))
done < <(td_conf_list "$conf" test-pkgconfig)

# Let ld find transitive dependencies of the linked libraries.
while IFS= read -r mdir; do
  [[ -d "$mdir/build" ]] && libs_flags+=(-Wl,-rpath-link,"$mdir/build")
done < <(td_module_dirs "$TD_ROOT")

mapfile -t sources < <(find "$dir/src" -maxdepth 1 -name '*.c' | sort)
[[ ${#sources[@]} -gt 0 ]] || { echo "module-build: $name has no sources" >&2; exit 1; }

# Wayland protocol codegen: modules may ship protocols/*.xml (see td-module.sh).
proto_dir="$build/protocols"
td_gen_protocols "$dir" "$proto_dir"
if [[ -d "$proto_dir" ]]; then
  incs+=(-I"$proto_dir")
  while IFS= read -r pc; do sources+=("$pc"); done < <(td_protocol_cfiles "$proto_dir")
fi

if [[ "$kind" == "lib" ]]; then
  : "${soname:?lib module $name needs 'soname'}"
  out="$build/$soname"
  # version script: expose only td_* symbols
  printf '{ global: td_*; local: *; };\n' > "$build/exports.map"
  "$CC" "${CFLAGS[@]}" "${incs[@]}" -shared \
    -Wl,-soname,"$soname" -Wl,--version-script,"$build/exports.map" \
    "${sources[@]}" -o "$out" -Wl,--no-undefined "${libs_flags[@]}"
  ln -sf "$soname" "$build/${soname%%.so.*}.so"
  printf 'build: %s -> %s (%s)\n' "$name" "${out#$TD_ROOT/}" "$soname"
else
  out="$build/$name"
  "$CC" "${CFLAGS[@]}" "${incs[@]}" "${sources[@]}" -o "$out" "${libs_flags[@]}"
  printf 'build: %s -> %s\n' "$name" "${out#$TD_ROOT/}"
fi

# Optional probe/diagnostic binaries shipped with a module: probe/*.c -> build/<name>
if [[ -d "$dir/probe" ]]; then
  probe_incs=()
  probe_srcs=()
  if [[ -d "$proto_dir" ]]; then
    probe_incs+=(-I"$proto_dir")
    while IFS= read -r pc; do probe_srcs+=("$pc"); done < <(td_protocol_cfiles "$proto_dir")
  fi
  for p in "$dir/probe"/*.c; do
    [[ -e "$p" ]] || continue
    pn="$(basename "${p%.c}")"
    pro_flags=()
    [[ "$kind" == "lib" ]] && pro_flags=(-L"$build" -Wl,-rpath,"$build" "-l${name#lib}")
    "$CC" "${CFLAGS[@]}" "${incs[@]}" "${probe_incs[@]}" "$p" "${probe_srcs[@]}" \
      -o "$build/$pn" "${pro_flags[@]}" "${libs_flags[@]}" "${probe_flags[@]}"
    printf 'build: %s -> %s\n' "$pn" "${build#$TD_ROOT/}/$pn"
  done
fi
