#!/usr/bin/env bash
# Owner: Time And Time Studio
# module-test.sh <module_dir> — compile and run a module's tests/*.c headlessly.
#
# Each test is a standalone C program that returns 0 on success.  Tests link
# against the module under test (and its library deps) from build/.
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TD_ROOT="$(cd -- "$HERE/.." && pwd)"
# shellcheck source=tools/td-module.sh
. "$HERE/td-module.sh"

dir="${1:?usage: module-test.sh MODULE_DIR}"
dir="$(cd -- "$dir" && pwd)"
conf="$dir/module.conf"
name="$(td_conf_get "$conf" name)"
kind="$(td_conf_get "$conf" kind)"

CC="${CC:-cc}"
CFLAGS=(-std=c17 -O1 -g -Wall -Wextra -Werror -D_GNU_SOURCE)

mapfile -t tests < <(find "$dir/tests" -maxdepth 1 -name 'test-*.c' | sort)
if [[ ${#tests[@]} -eq 0 ]]; then
  echo "test: $name has no tests (skipped)"
  exit 0
fi

incs=(-I"$dir/src" -I"$dir/tests" -I"$TD_ROOT/tools")
[[ -d "$dir/include" ]] && incs+=(-I"$dir/include")
libs_flags=(-L"$dir/build" -Wl,-rpath,"$dir/build")
if [[ "$kind" == "lib" ]]; then
  libs_flags+=("-l${name#lib}")
fi
while IFS= read -r dep; do
  [[ -z "$dep" ]] && continue
  depdir="$TD_ROOT/modules/$dep"
  [[ -d "$depdir" ]] || continue
  [[ -d "$depdir/src" ]] && incs+=(-I"$depdir/src")
  [[ -d "$depdir/include" ]] && incs+=(-I"$depdir/include")
  if [[ "$(td_conf_get "$depdir/module.conf" kind)" == "lib" ]]; then
    libs_flags+=(-L"$depdir/build" -Wl,-rpath,"$depdir/build" "-l${dep#lib}")
  fi
done < <(td_conf_list "$conf" deps)

# System libraries from the module's `pkgconfig` plus test-only `test-pkgconfig`
# (comma-separated pkg-config module names).  test-pkgconfig is for fixtures only
# (e.g. libwayland-client used to drive a server test) and never links the module.
for key in pkgconfig test-pkgconfig; do
  while IFS= read -r pc; do
    [[ -z "$pc" ]] && continue
    # shellcheck disable=SC2207  # intentional word-splitting of pkg-config output
    incs+=($(pkg-config --cflags "$pc"))
    # shellcheck disable=SC2207
    libs_flags+=($(pkg-config --libs "$pc"))
  done < <(td_conf_list "$conf" "$key")
done

# Runtime search path + transitive link resolution for all module libs.
while IFS= read -r mdir; do
  [[ -d "$mdir/build" ]] && libs_flags+=(-Wl,-rpath,"$mdir/build" -Wl,-rpath-link,"$mdir/build")
done < <(td_module_dirs "$TD_ROOT")

tmp="$(mktemp -d "${TMPDIR:-/tmp}/td-test.XXXXXX")"
trap 'rm -rf "$tmp"' EXIT

# Wayland protocol codegen for tests: generate client headers + private-code
# from protocols/*.xml so fixtures can bind generated interfaces.
proto_dir="$tmp/protocols"
td_gen_protocols "$dir" "$proto_dir"
proto_srcs=()
if [[ -d "$proto_dir" ]]; then
  incs+=(-I"$proto_dir")
  while IFS= read -r pc; do proto_srcs+=("$pc"); done < <(td_protocol_cfiles "$proto_dir")
fi

# Runtime lookup for the module libs and their transitive deps.
lddirs=""
while IFS= read -r mdir; do
  [[ -d "$mdir/build" ]] && lddirs+="$mdir/build:"
done < <(td_module_dirs "$TD_ROOT")

# Build auxiliary shared objects (tests/aux/*.c -> <tmp>/aux/<name>.so) that
# tests may dlopen (e.g. a mock Vulkan ICD). Exposed via TD_TEST_AUX_DIR.
auxdir="$tmp/aux"
mkdir -p "$auxdir"
if [[ -d "$dir/tests/aux" ]]; then
  for a in "$dir/tests/aux"/*.c; do
    [[ -e "$a" ]] || continue
    "$CC" -std=c17 -O1 -g -Wall -Wextra -Werror -fPIC -shared \
      "$a" -o "$auxdir/$(basename "${a%.c}").so"
  done
fi
export TD_TEST_AUX_DIR="$auxdir"
# Let fixtures locate the module's build artifacts (e.g. a prog binary to exec).
export TD_TEST_MODULE_DIR="$dir"

pass=0
for t in "${tests[@]}"; do
  bin="$tmp/$(basename "${t%.c}")"
  "$CC" "${CFLAGS[@]}" "${incs[@]}" "$t" "${proto_srcs[@]}" -o "$bin" "${libs_flags[@]}"
  if LD_LIBRARY_PATH="${lddirs}${LD_LIBRARY_PATH:-}" "$bin"; then
    printf 'test: %s/%s PASS\n' "$name" "$(basename "${t%.c}")"
    pass=$((pass + 1))
  else
    printf 'test: %s/%s FAIL\n' "$name" "$(basename "${t%.c}")" >&2
    exit 1
  fi
done
printf 'test: %s OK (%d)\n' "$name" "$pass"
