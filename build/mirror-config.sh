#!/usr/bin/env bash
# Fedora build mirror presets (config/mirrors.json) and lookup helpers.
# Sourced by build/select-build-versions.sh (host + guest) and
# build/run-qemu-build.sh. The chosen mirror is a single server: every build
# download, the guest repositories, and RPM resolution use it exclusively.
# There is no automatic mirror fallback — if a mirror is unusable, the user
# re-runs ./build.sh and picks a different mirror.
set -Eeuo pipefail

TMOS_MIRROR_ROOT="${TMOS_MIRROR_ROOT:-$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)}"
TMOS_MIRROR_JSON="${TMOS_MIRROR_JSON:-$TMOS_MIRROR_ROOT/config/mirrors.json}"

# Print one preset line per preset: id<TAB>label (JSON order).
tmos_mirror_presets() {
  command -v node >/dev/null 2>&1 || return 1
  [[ -s $TMOS_MIRROR_JSON ]] || return 1
  node -e '
    const fs=require("fs");
    const j=JSON.parse(fs.readFileSync(process.argv[1],"utf8"));
    const mirrors=j&&j.mirrors?j.mirrors:{};
    for(const id of Object.keys(mirrors))process.stdout.write(id+"\t"+(mirrors[id]&&mirrors[id].label?mirrors[id].label:id)+"\n");
  ' "$TMOS_MIRROR_JSON"
}

# Print the resolved preset for ID:
#   id<TAB>label<TAB>releases<TAB>updates<TAB>cloud
tmos_mirror_preset() {
  local id=$1
  [[ $id =~ ^[A-Za-z0-9._-]+$ ]] || return 1
  command -v node >/dev/null 2>&1 || return 1
  [[ -s $TMOS_MIRROR_JSON ]] || return 1
  node -e '
    const fs=require("fs");
    const j=JSON.parse(fs.readFileSync(process.argv[1],"utf8"));
    const m=(j&&j.mirrors?j.mirrors:{})[process.argv[2]];
    if(!m)process.exit(1);
    const releases=m.releases||"";
    process.stdout.write([process.argv[2],m.label||process.argv[2],releases,m.updates||"",m.cloud||releases].join("\t"));
  ' "$TMOS_MIRROR_JSON" "$id"
}

# Default preset id from the JSON "default" field.
tmos_mirror_default_id() {
  command -v node >/dev/null 2>&1 || return 1
  [[ -s $TMOS_MIRROR_JSON ]] || return 1
  node -e '
    const fs=require("fs");
    const j=JSON.parse(fs.readFileSync(process.argv[1],"utf8"));
    process.stdout.write(String((j&&j.default)||"official"));
  ' "$TMOS_MIRROR_JSON"
}

# Fill TMOS_BUILD_MIRROR_* from a named preset. Returns nonzero if unknown.
tmos_mirror_apply_preset() {
  local id=$1 line
  line=$(tmos_mirror_preset "$id") || return 1
  IFS=$'\t' read -r TMOS_BUILD_MIRROR_ID TMOS_BUILD_MIRROR_LABEL TMOS_BUILD_MIRROR_RELEASES TMOS_BUILD_MIRROR_UPDATES TMOS_BUILD_MIRROR_CLOUD <<<"$line"
}
