#!/usr/bin/env bash
set -euo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMB/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD PLYMOUTH SCRIPT PLUGIN' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD PLYMOUTH SCRIPT PLUGIN'
tma_plan_singleton "action-${BASHPID}-build-plymouth-script-plugin" 'TMOS BUILD PLYMOUTH SCRIPT PLUGIN'
PLYMOUTH_STAGE=${TMOS_CLI_CURRENT_STAGE:-}
if [[ -n $PLYMOUTH_STAGE ]]; then
    tma_progress_phase "$PLYMOUTH_STAGE" plymouth-src 'Verify shipped source RPM' 1
    tma_progress_phase "$PLYMOUTH_STAGE" plymouth-deps 'Install build dependencies' 1
    tma_progress_phase "$PLYMOUTH_STAGE" plymouth-compile 'Extract, patch, and compile the plugin' 1
    tma_progress_phase "$PLYMOUTH_STAGE" plymouth-artifact 'Emit patched script.so artifact' 1
fi
plymouth_mark() {
    [[ -z $PLYMOUTH_STAGE ]] || tma_progress_update "$PLYMOUTH_STAGE" "$1" 1 1 tasks counter
}

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
SRC_DIR="$ROOT/build/plymouth"
OUT="$TMOS_WORK_ROOT/TMOS/plymouth-patched"

if [[ $(rpm -E '%{fedora}') != ${TMOS_FEDORA_RELEASE:-44} || $(rpm -E '%{_arch}') != x86_64 ]]; then
    printf 'build-plymouth-script-plugin: build on Fedora %s x86_64 so the plugin ABI matches the target.\n' \
        "${TMOS_FEDORA_RELEASE:-44}" >&2
    exit 1
fi
for tool in rpm2cpio cpio sha256sum meson ninja sudo dnf; do
    command -v "$tool" >/dev/null || { printf 'build-plymouth-script-plugin: missing %s\n' "$tool" >&2; exit 1; }
done

# The Fedora source RPM is pinned and shipped beside this script so every
# guest build is deterministic. Verify its recorded SHA256 before touching it.
src_rpm=$(find "$SRC_DIR" -maxdepth 1 -type f -name 'plymouth-*.fc'"${TMOS_FEDORA_RELEASE:-44}"'.src.rpm' -print -quit)
[[ -n $src_rpm && -s $src_rpm ]] || {
    printf 'build-plymouth-script-plugin: shipped plymouth source RPM is missing from %s.\n' "$SRC_DIR" >&2
    exit 1
}
sha256_file="$src_rpm.sha256"
[[ -s $sha256_file ]] && (cd "$SRC_DIR" && sha256sum --check --status "$(basename "$sha256_file")") || {
    printf 'build-plymouth-script-plugin: shipped plymouth source RPM failed its checksum check.\n' >&2
    exit 1
}
plymouth_mark plymouth-src

# The regression patch and the target tools are only valid for the exact
# shipped source, so extract and verify both before any compilation.
patch_file="$SRC_DIR/0001-script-plugin-null-console-viewer-guard.patch"
[[ -s $patch_file ]] || {
    printf 'build-plymouth-script-plugin: shipped script plugin patch is missing.\n' >&2
    exit 1
}
grep -q 'display->console_viewer == NULL' "$patch_file" || {
    printf 'build-plymouth-script-plugin: shipped patch does not contain the console viewer NULL guard.\n' >&2
    exit 1
}

# Install the spec's build requirements from the target-release repos. The
# guest is provisioned with passwordless sudo, so this needs no tty.
sudo dnf install -y rpm-build meson ninja-build bzip2 patch cpio binutils patchelf
sudo dnf builddep -y "$src_rpm"
# patchelf/readelf come from the dnf step above; verify them now that the
# package set is installed so runpath removal is guaranteed to be available.
command -v patchelf >/dev/null || { printf 'build-plymouth-script-plugin: missing patchelf after dnf install.\n' >&2; exit 1; }
command -v readelf >/dev/null || { printf 'build-plymouth-script-plugin: missing readelf (binutils) after dnf install.\n' >&2; exit 1; }
plymouth_mark plymouth-deps

work=$(mktemp -d "$TMOS_WORK_ROOT/TMOS/tmp/plymouth-plugin.XXXXXX")
cleanup() { rm -rf -- "$work"; }
trap cleanup EXIT
cd "$work"
rpm2cpio "$src_rpm" | cpio -idm --quiet --no-absolute-filenames
tarball=$(find . -maxdepth 1 -type f -name 'plymouth-*.tar.bz2' -print -quit)
[[ -n $tarball ]] || { printf 'build-plymouth-script-plugin: source RPM did not contain the plymouth tarball.\n' >&2; exit 1; }
tar -xjf "$tarball"
source_dir=$(find . -maxdepth 1 -type d -name 'plymouth-*' -print -quit)
[[ -n $source_dir ]] || { printf 'build-plymouth-script-plugin: tarball did not extract a plymouth source directory.\n' >&2; exit 1; }
cd "$source_dir"
patch -p1 <"$patch_file"

# Faithful to the Fedora spec's tracing flag, but scoped to the boot splash
# script plugin only. Only files actually needed by script.so are compiled;
# the optional GTK/pango/freetype renderer plugins are disabled and the udev
# feature stays auto (builddep provides libudev) so libply-splash-core links
# exactly as the shipped Fedora plugin does.
meson setup build \
    -Dtracing=true \
    -Dlogo= \
    -Dgtk=disabled -Dpango=disabled -Dfreetype=disabled
ninja -C build src/plugins/splash/script/script.so
plugin_output=$(find build -path '*/src/plugins/splash/script/script.so' -type f -print -quit)
[[ -s $plugin_output ]] || {
    printf 'build-plymouth-script-plugin: script plugin build did not produce script.so.\n' >&2
    exit 1
}
# The patched source must still expose the same symbol surface as the shipped
# plugin: ply_console_viewer_hide/show stay undefined (resolved by plymouthd)
# and script_lib_sprite_refresh must be defined in this build.
syms=$(nm -D "$plugin_output" 2>/dev/null || true)
for required in 'U ply_console_viewer_hide' 'U ply_console_viewer_show' 'T script_lib_sprite_refresh'; do
    grep -Fq "$required" <<<"$syms" || {
        printf 'build-plymouth-script-plugin: rebuilt script.so is missing symbol surface %s.\n' "$required" >&2
        printf '%s\n' "$syms" >&2
        exit 1
    }
done
plymouth_mark plymouth-compile

# dracut-install's dependency resolution (-l) expands the plugin's DT_RUNPATH
# ("$ORIGIN/../../../libply-splash-core:...") in expand_runpath() and trips the
# fortified __strcpy_chk, aborting with "*** buffer overflow detected ***"
# (SIGABRT, rc=134). The include loop ignores the failure, so script.so is
# silently dropped from the installer initramfs. The shipped Fedora plugin has
# no runpath at all, so reproduce that here: drop the build-tree runpath before
# the artifact is staged. dracut-install then resolves the same dependencies
# through the default search path (plymouthd already loads the ply libraries in
# the initramfs), returning rc=0 and including the plugin byte-identical.
# Removing the runpath is deterministic: dracut-install passes 5/5 and the
# extracted archive sha1 matches the staged file. The plugin is also stripped
# like the shipped RPM so its ELF layout matches what Fedora installs.
patchelf --remove-rpath "$plugin_output"
rpath_check=$(readelf -d "$plugin_output" 2>/dev/null | grep -E '\(RPATH\)|\(RUNPATH\)' || true)
[[ -z $rpath_check ]] || {
    printf 'build-plymouth-script-plugin: removing the plugin runpath failed: %s\n' "$rpath_check" >&2
    exit 1
}
UNSTRIPPED_SIZE=$(stat -c %s "$plugin_output")
strip --strip-unneeded "$plugin_output"
STRIPPED_SIZE=$(stat -c %s "$plugin_output")
printf 'Stripped patched script plugin symbols: %s -> %s bytes (runpath removed)\n' "$UNSTRIPPED_SIZE" "$STRIPPED_SIZE"

mkdir -p "$OUT"
cp -f "$plugin_output" "$OUT/script.so"
(cd "$OUT" && sha256sum script.so >script.so.sha256)
plymouth_mark plymouth-artifact
printf 'Patched plymouth script plugin: %s (%s bytes)\n' \
    "$OUT/script.so" "$(stat -c %s "$OUT/script.so")"
