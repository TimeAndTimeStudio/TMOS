#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$ROOT/App/TMA/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD BUILD GIT CORE RPM' "$ROOT" "$TMOS_LOG_ROOT/TMOS/build-git-core-rpm.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD BUILD GIT CORE RPM'
tma_plan_singleton "action-${BASHPID}-build-git-core-rpm" 'TMOS BUILD BUILD GIT CORE RPM'
source "$ROOT/config/release.conf"

PACKAGE_OUT="$TMOS_TMOS_OUTPUT_ROOT/packages"
mkdir -p "$PACKAGE_OUT"
TMP_ROOT="$TMOS_WORK_ROOT/TMOS/git-core-rpm"
rm -rf "$TMP_ROOT"
mkdir -p "$TMP_ROOT/tmp"
trap 'rm -rf "$TMP_ROOT"' EXIT

for tool in rpm rpm2cpio cpio rpmbuild sha256sum; do
    command -v "$tool" >/dev/null || {
        printf 'build-git-core-rpm: required build tool %s is missing.\n' "$tool" >&2
        exit 1
    }
done

target_fedora=${TMOS_FEDORA_RELEASE:-$FEDORA_RELEASE}
[[ $target_fedora =~ ^[0-9]+$ ]] && ((target_fedora >= 44)) || {
    printf 'build-git-core-rpm: unsupported Fedora release %s.\n' "$target_fedora" >&2
    exit 1
}

# Prefer the already-resolved offline Fedora payload RPM (no extra network call).
orig_rpm=$(find "$TMOS_WORK_ROOT/TMOS/fedora-payload/rpms" -maxdepth 1 -type f -name 'git-core-*.x86_64.rpm' -print -quit 2>/dev/null || true)
if [[ ! -s $orig_rpm ]]; then
    dl_dir="$TMP_ROOT/dl"
    mkdir -p "$dl_dir"
    dnf5 --color=never --releasever="$target_fedora" --forcearch=x86_64 \
        download --destdir="$dl_dir" --arch=x86_64 git-core >/dev/null
    orig_rpm=$(find "$dl_dir" -maxdepth 1 -type f -name 'git-core-*.x86_64.rpm' -print -quit)
fi
[[ -s $orig_rpm ]] || {
    printf 'build-git-core-rpm: failed to locate git-core RPM for Fedora %s.\n' "$target_fedora" >&2
    exit 1
}

version=$(rpm -qp --qf '%{VERSION}' "$orig_rpm")
release=$(rpm -qp --qf '%{RELEASE}' "$orig_rpm")
summary=$(rpm -qp --qf '%{SUMMARY}' "$orig_rpm")
license=$(rpm -qp --qf '%{LICENSE}' "$orig_rpm")
url=$(rpm -qp --qf '%{URL}' "$orig_rpm")

TOP="$TMP_ROOT/rpmbuild"
STAGE="$TMP_ROOT/stage"
mkdir -p "$TOP"/{BUILD,BUILDROOT,RPMS,SOURCES,SPECS,SRPMS} "$STAGE"

(cd "$STAGE" && rpm2cpio "$orig_rpm" | cpio -idm --quiet)

spec="$TOP/SPECS/tmos-git-core.spec"
{
    printf 'Name:           tmos-git-core\n'
    printf 'Version:        %s\n' "$version"
    printf 'Release:        %s.tmos\n' "$release"
    printf 'Summary:        %s (TMOS no-SSH repack)\n' "$summary"
    printf 'License:        %s\n' "$license"
    [[ -n $url ]] && printf 'URL:            %s\n' "$url"
    printf 'AutoReqProv:    no\n'
    printf 'Provides:       git-core = %s-%s\n' "$version" "$release"
    printf 'Provides:       git-core(x86-64) = %s-%s\n' "$version" "$release"
    printf 'Conflicts:      git-core\n'
    rpm -qp --provides "$orig_rpm" | while IFS= read -r prov; do
        [[ -n $prov ]] || continue
        [[ $prov == git-core* ]] && continue
        printf 'Provides:       %s\n' "$prov"
    done
    rpm -qp --requires "$orig_rpm" | while IFS= read -r req; do
        [[ -n $req ]] || continue
        [[ $req == rpmlib\(* ]] && continue
        [[ $req == *openssh* ]] && continue
        [[ $req == */usr/bin/ssh* ]] && continue
        printf 'Requires:       %s\n' "$req"
    done
    printf '\n%%description\nTMOS repack of Fedora git-core without the openssh-clients dependency.\n\n'
    printf '%%install\ncp -a "%s/." "%%{buildroot}/"\n\n' "$STAGE"
    printf '%%files\n'
    (cd "$STAGE" && find . -mindepth 1 \( -type f -o -type l \) | sed 's|^\./|/|' | sort)
} >"$spec"

rpmbuild --define "_topdir $TOP" --define "_tmppath $TMP_ROOT/tmp" --define "_binary_payload w2.xzdio" -bb "$spec" >/dev/null

built_rpm=$(find "$TOP/RPMS" -type f -name "tmos-git-core-${version}-${release}.tmos.*.rpm" -print -quit)
[[ -s $built_rpm ]] || {
    printf 'build-git-core-rpm: rpmbuild did not produce tmos-git-core RPM.\n' >&2
    exit 1
}

if rpm -qp --requires "$built_rpm" | grep -Eqi 'openssh|/usr/bin/ssh'; then
    printf 'build-git-core-rpm: OpenSSH dependency still present in %s.\n' "$built_rpm" >&2
    exit 1
fi

install -m 0644 "$built_rpm" "$PACKAGE_OUT/tmos-git-core.rpm"
(cd "$PACKAGE_OUT" && sha256sum tmos-git-core.rpm >tmos-git-core.rpm.sha256)
printf 'build-git-core-rpm: built %s (Fedora %s git-core %s-%s without openssh-clients).\n' \
    "$PACKAGE_OUT/tmos-git-core.rpm" "$target_fedora" "$version" "$release"
