#!/usr/bin/env bash
set -euo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMB/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD RESOLVE SQUASHFS TOOLS' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD RESOLVE SQUASHFS TOOLS'
tma_plan_singleton "action-${BASHPID}-resolve-squashfs-tools" 'TMOS BUILD RESOLVE SQUASHFS TOOLS'

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
OUT="$TMOS_TOOLS_ROOT/squashfs-tools"
RPM_DIR="$OUT/rpms"
TOOL_ROOT="$OUT/root"
EXTRACT="$OUT/package-root"
ARCHIVE="$OUT/package.cpio"
WORK="$OUT/work"
REPOS="$WORK/repos"
CONF="$WORK/dnf.conf"

if command -v mksquashfs >/dev/null; then
    printf 'Using host mksquashfs: %s\n' "$(command -v mksquashfs)"
    exit 0
fi
for tool in dnf5 rpm rpmkeys rpm2cpio cpio; do
    command -v "$tool" >/dev/null || {
        printf 'resolve-squashfs-tools: missing %s\n' "$tool" >&2
        exit 1
    }
done
[[ $(rpm -E '%{fedora}') == ${TMOS_FEDORA_RELEASE:-44} && $(rpm -E '%{_arch}') == x86_64 ]] || {
    printf 'resolve-squashfs-tools: run on Fedora %s x86_64.\n' "${TMOS_FEDORA_RELEASE:-44}" >&2
    exit 1
}

mkdir -p "$RPM_DIR" "$WORK" "$REPOS"
cp "$ROOT/config/repos/fedora-direct.repo" "$REPOS/fedora-direct.repo"
cat >"$CONF" <<EOF
[main]
reposdir=$REPOS
cachedir=$WORK/cache
logdir=$WORK/log
gpgcheck=1
install_weak_deps=False
max_parallel_downloads=4
EOF

find "$RPM_DIR" -maxdepth 1 -type f -name '*.rpm' -delete
chmod -R u+rwX "$TOOL_ROOT" 2>/dev/null || true
rm -rf "$TOOL_ROOT"
mkdir -p "$TOOL_ROOT"
dnf5 --config="$CONF" --releasever="${TMOS_FEDORA_RELEASE:-44}" --forcearch=x86_64 \
    download --resolve --alldeps --arch=x86_64 --arch=noarch \
    --destdir="$RPM_DIR" squashfs-tools

shopt -s nullglob
rpms=("$RPM_DIR"/*.rpm)
((${#rpms[@]} > 0)) || {
    printf 'resolve-squashfs-tools: DNF downloaded no RPMs.\n' >&2
    exit 1
}
for package in "${rpms[@]}"; do
    rpmkeys --checksig "$package"
    arch=$(rpm -qp --qf '%{ARCH}' "$package")
    [[ "$arch" == x86_64 || "$arch" == noarch ]] || {
        printf 'resolve-squashfs-tools: unexpected RPM architecture %s: %s\n' "$arch" "$package" >&2
        exit 1
    }
    chmod -R u+rwX "$EXTRACT" 2>/dev/null || true
    rm -rf "$EXTRACT"
    mkdir -p "$EXTRACT"
    rpm2cpio "$package" >"$ARCHIVE"
    (cd "$EXTRACT" && cpio -idm --quiet --no-absolute-filenames <"$ARCHIVE")
    chmod -R u+rwX "$EXTRACT"
    node "$ROOT/build/merge-rpm-tree.cjs" "$EXTRACT" "$TOOL_ROOT"
done
rm -rf "$EXTRACT" "$ARCHIVE"
[[ -x "$TOOL_ROOT/usr/bin/mksquashfs" ]] || {
    printf 'resolve-squashfs-tools: mksquashfs was not present in the downloaded RPMs.\n' >&2
    exit 1
}
tool_libs="$TOOL_ROOT/usr/lib64:$TOOL_ROOT/lib64:$TOOL_ROOT/usr/lib:$TOOL_ROOT/lib"
LD_LIBRARY_PATH="$tool_libs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    "$TOOL_ROOT/usr/bin/mksquashfs" -version
printf 'Resolved and signature-checked squashfs-tools under %s\n' "$OUT"
