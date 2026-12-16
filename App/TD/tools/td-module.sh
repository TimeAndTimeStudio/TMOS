#!/usr/bin/env bash
# Owner: Time And Time Studio
# Shared helpers for TD module tooling.
#
# module.conf is a simple line-oriented `key = value` file.  Values are plain
# text; "deps" and "services" are comma-separated lists.  This is intentionally
# NOT shell syntax so it can be parsed from any language.

# td_conf_get <file> <key> -> prints the (single) value, trimmed. Empty if unset.
td_conf_get() {
  local file="$1" key="$2" line value
  [[ -f "$file" ]] || return 1
  while IFS= read -r line || [[ -n "$line" ]]; do
    # strip a trailing CR (files may be authored on other platforms)
    line="${line%$'\r'}"
    # skip blank lines and comments
    [[ -z "${line//[[:space:]]/}" ]] && continue
    [[ "${line#"${line%%[![:space:]]*}"}" == \#* ]] && continue
    [[ "$line" != *=* ]] && continue
    local k="${line%%=*}" v="${line#*=}"
    # trim surrounding whitespace
    k="${k#"${k%%[![:space:]]*}"}"; k="${k%"${k##*[![:space:]]}"}"
    v="${v#"${v%%[![:space:]]*}"}"; v="${v%"${v##*[![:space:]]}"}"
    if [[ "$k" == "$key" ]]; then
      printf '%s' "$v"
      return 0
    fi
  done < "$file"
  return 0
}

# td_conf_list <file> <key> -> prints one comma-separated item per line.
td_conf_list() {
  local v
  v="$(td_conf_get "$1" "$2")"
  [[ -z "$v" ]] && return 0
  local IFS=','
  local item
  for item in $v; do
    item="${item#"${item%%[![:space:]]*}"}"
    item="${item%"${item##*[![:space:]]}"}"
    [[ -n "$item" ]] && printf '%s\n' "$item"
  done
}

# td_modules_root <td_root>
td_modules_root() { printf '%s/modules' "$1"; }

# td_module_dirs <td_root> -> one module directory per line (sorted).
td_module_dirs() {
  local root
  for root in "$1"/modules/*/; do
    [[ -d "$root" ]] || continue
    printf '%s\n' "${root%/}"
  done
}

# td_gen_protocols <module_dir> <out_dir>
# Generate C sources + headers for every Wayland protocol XML under
# <module_dir>/protocols/ using wayland-scanner.  Writes server and client
# headers plus the shared private-code into <out_dir>.  No-op (returns 0) when
# the module ships no protocols.  Requires wayland-scanner on PATH.
td_gen_protocols() {
  local dir="$1" out="$2" xml base
  [[ -d "$dir/protocols" ]] || return 0
  if ! command -v wayland-scanner >/dev/null 2>&1; then
    echo "td_gen_protocols: wayland-scanner not found (needed for $dir/protocols)" >&2
    return 1
  fi
  mkdir -p "$out"
  for xml in "$dir"/protocols/*.xml; do
    [[ -e "$xml" ]] || continue
    base="$(basename "${xml%.xml}")"
    wayland-scanner server-header "$xml" "$out/$base-server-protocol.h"
    wayland-scanner client-header "$xml" "$out/$base-client-protocol.h"
    wayland-scanner private-code  "$xml" "$out/$base-protocol.c"
  done
}

# td_protocol_cfiles <out_dir> -> one generated private-code .c per line.
td_protocol_cfiles() {
  local out="$1" f
  [[ -d "$out" ]] || return 0
  for f in "$out"/*-protocol.c; do
    [[ -e "$f" ]] && printf '%s\n' "$f"
  done
}
