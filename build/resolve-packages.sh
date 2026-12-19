#!/usr/bin/env bash
set -euo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMB/scripts/tma_ui.sh"
source "$TMOS_REPO_ROOT/build/build-lock.sh"
tmos_acquire_image_build_lock
tma_ui_bootstrap 'TMOS BUILD RESOLVE PACKAGES' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD RESOLVE PACKAGES'
tma_plan_singleton "action-${BASHPID}-resolve-packages" 'TMOS BUILD RESOLVE PACKAGES'
RESOLVE_STAGE=${TMOS_CLI_CURRENT_STAGE:-}
if [[ -n $RESOLVE_STAGE ]]; then
    tma_progress_phase "$RESOLVE_STAGE" resolve-preflight 'Check host and package manifest' 1
    tma_progress_phase "$RESOLVE_STAGE" resolve-plan 'Resolve RPM download set' 2
    tma_progress_phase "$RESOLVE_STAGE" resolve-download 'Download installer RPMs' 8
    tma_progress_phase "$RESOLVE_STAGE" resolve-live 'Stage live installer RPM subset' 2
    tma_progress_phase "$RESOLVE_STAGE" resolve-provider 'Verify GNOME package provider' 1
    tma_progress_phase "$RESOLVE_STAGE" resolve-signatures 'Verify RPM signatures and architecture' 2
fi
resolve_progress() {
    [[ -n $RESOLVE_STAGE ]] && tma_progress_update "$RESOLVE_STAGE" "resolve-$1" "$2" "$3" "$4" counter || true
}

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
TARGET_FEDORA=${TMOS_FEDORA_RELEASE:-44}
HOST_FEDORA=$(rpm -E '%{fedora}')
OUT="$TMOS_WORK_ROOT/TMOS/fedora-$TARGET_FEDORA/payload"
WORK="$OUT/work"
RPM_DIR="$OUT/rpms"
LIVE_RPM_DIR="$OUT/live-rpms"
KEY_DIR="$OUT/keys"
CONF="$WORK/dnf.conf"
REPOS="$WORK/repos"

for tool in dnf5 rpmkeys rpm rpm2cpio cpio zstd node; do
    command -v "$tool" >/dev/null || { printf 'resolve-packages: missing %s\n' "$tool" >&2; exit 1; }
done
[[ $(rpm -E '%{_arch}') == x86_64 ]] || {
    printf 'resolve-packages: x86_64 host required (found %s).\n' "$(rpm -E '%{_arch}')" >&2
    exit 1
}

mkdir -p "$WORK" "$RPM_DIR" "$LIVE_RPM_DIR" "$REPOS" "$KEY_DIR"
if [[ -n ${TMOS_BUILD_MIRROR_RELEASES:-} && -n ${TMOS_BUILD_MIRROR_UPDATES:-} ]]; then
    # The whole build (including this RPM resolution pass and the guest) uses
    # the single user-chosen mirror. Write a one-server repository config, then
    # substitute the releases/updates bases. No mirror failover list.
    cat >"$REPOS/fedora-direct.repo" <<'EOF'
[fedora]
name=Fedora $releasever - $basearch
baseurl=@@TMOS_RELEASES@@/$releasever/Everything/$basearch/os/
enabled=1
gpgcheck=1
repo_gpgcheck=0
gpgkey=file:///etc/pki/rpm-gpg/RPM-GPG-KEY-fedora-$releasever-primary

[updates]
name=Fedora $releasever - $basearch - Updates
baseurl=@@TMOS_UPDATES@@/$releasever/Everything/$basearch/
enabled=1
gpgcheck=1
repo_gpgcheck=0
gpgkey=file:///etc/pki/rpm-gpg/RPM-GPG-KEY-fedora-$releasever-primary
EOF
    sed -i \
        -e "s|@@TMOS_RELEASES@@|${TMOS_BUILD_MIRROR_RELEASES%/}|g" \
        -e "s|@@TMOS_UPDATES@@|${TMOS_BUILD_MIRROR_UPDATES%/}|g" \
        "$REPOS/fedora-direct.repo"
else
    cp "$ROOT/config/repos/fedora-direct.repo" "$REPOS/fedora-direct.repo"
fi
cat >"$CONF" <<EOF
[main]
reposdir=$REPOS
cachedir=$WORK/cache
logdir=$WORK/log
gpgcheck=1
install_weak_deps=False
max_parallel_downloads=8
EOF

packages=()
runtime_packages=()
for manifest in "$ROOT/config/packages/installer-runtime.txt" \
    "$ROOT/config/packages/installed-system.txt" \
    "$ROOT/config/packages/tmos-rpm-runtime.txt" \
    "$ROOT/config/packages/desktop-profile.txt" \
    "$ROOT/config/packages/amd-profile.txt" \
    "$ROOT/config/packages/server-profile.txt" \
    "$ROOT/config/packages/wifi-profile.txt" \
    "$ROOT/config/packages/steam-bundle.txt"; do
    while IFS= read -r package || [[ -n "$package" ]]; do
        package=${package%%#*}
        package=${package//[[:space:]]/}
        [[ -z "$package" ]] && continue
        [[ "$package" =~ ^[A-Za-z0-9._+-]+$ ]] || {
            printf 'resolve-packages: invalid package name in %s: %s\n' "$manifest" "$package" >&2
            exit 1
        }
        packages+=("$package")
        if [[ $manifest == "$ROOT/config/packages/installer-runtime.txt" ]]; then
            runtime_packages+=("$package")
        fi
    done < "$manifest"
done
((${#packages[@]} > 0)) || { printf 'resolve-packages: no package roots found.\n' >&2; exit 1; }
resolve_progress preflight 2 2 checks
resolve_progress plan 0 1 packages

# Preserve completed Fedora downloads so an interrupted run can resume without
# downloading a multi-gigabyte snapshot again. A URL-set fingerprint below
# invalidates the cache when repository metadata resolves to a different set.
find "$LIVE_RPM_DIR" -maxdepth 1 -type f -name '*.rpm' -delete
URL_LIST=$(mktemp "$WORK/resolved-rpm-urls.XXXXXX")
trap 'rm -f -- "$URL_LIST"' EXIT

dnf_args=(--config="$CONF" --releasever="$TARGET_FEDORA" --forcearch=x86_64)
if ! tma_tool dnf5 --refresh "${dnf_args[@]}" makecache; then
    printf 'resolve-packages: could not load Fedora repository metadata for GNOME group resolution.\n' >&2
    exit 1
fi

# The embedded repository carries Fedora's target-release comps metadata, but
# the GNOME profile is resolved from the explicit root list in
# The TD desktop profile is an explicit package list; installing a comps
# group would also
# install its `default` packagereq set (Fedora Workstation applications).
# Prefer Updates comps and fall back to Everything only when it lacks the ID.
comps_candidates=()
shopt -s nullglob
comps_candidates+=("$WORK"/cache/updates-*/repodata/*comps*.xml*)
comps_candidates+=("$WORK"/cache/fedora-*/repodata/*comps*.xml*)
shopt -u nullglob
gnome_group_packages_file="$OUT/gnome-group-packages.txt"
GNOME_COMPS="$OUT/gnome-comps.xml"
resolved_gnome_group=0
for comps_source in "${comps_candidates[@]}"; do
    candidate_xml="$GNOME_COMPS.tmp"
    case $comps_source in
        *.zst) zstd -q -d -c -- "$comps_source" >"$candidate_xml" ;;
        *.xml) cp -- "$comps_source" "$candidate_xml" ;;
        *) continue ;;
    esac
    if node "$ROOT/build/resolve-fedora-comps.cjs" "$candidate_xml" gnome-desktop \
        >"$gnome_group_packages_file.tmp"; then
        mv -f -- "$candidate_xml" "$GNOME_COMPS"
        mv -f -- "$gnome_group_packages_file.tmp" "$gnome_group_packages_file"
        resolved_gnome_group=1
        break
    fi
    rm -f -- "$candidate_xml" "$gnome_group_packages_file.tmp"
done
((resolved_gnome_group == 1)) || {
    printf 'resolve-packages: target Fedora %s comps has no usable GNOME Desktop group.\n' "$TARGET_FEDORA" >&2
    exit 1
}
mapfile -t gnome_group_packages <"$gnome_group_packages_file"
((${#gnome_group_packages[@]} >= 3)) || {
    printf 'resolve-packages: target GNOME comps resolved too few packages.\n' >&2
    exit 1
}
# Export the comps metadata for the embedded repository, but do not install
# the group's `default` packagereq set. TMOS installs GNOME from the explicit
# root list (gdm and its Requires closure) so Fedora Workstation applications
# (Boxes, Maps, Weather, Files, Terminal, Help, Software, ...) never enter the
# payload or the installed system.
printf 'Exported Fedora %s GNOME comps metadata (%s packages in the group) for repository use only.\n' \
    "$TARGET_FEDORA" "${#gnome_group_packages[@]}"

for attempt in 1 2 3; do
    # Ask DNF for the exact resolved package URL set first. This uses DNF's
    # solver and the same architecture/dependency filters as the download, so
    # the package counter has a real denominator instead of treating each
    # package's own 100% line as 100% of the entire step.
    if tma_tool dnf5 --refresh "${dnf_args[@]}" \
        download --resolve --alldeps --arch=x86_64 --arch=noarch --arch=i686 --url "${packages[@]}" \
        >"$URL_LIST"; then
        cat -- "$URL_LIST"
        download_total=$(awk '/^https?:\/\// { count++ } END { print count+0 }' "$URL_LIST")
        ((download_total > 0)) || {
            printf 'resolve-packages: DNF resolved no package URLs for download.\n' >&2
            exit 1
        }
        url_fingerprint=$(awk '/^https?:\/\// { sub(/[?].*$/, ""); n=split($0, parts, "/"); print parts[n] }' "$URL_LIST" | LC_ALL=C sort -u | sha256sum | awk '{print $1}')
        marker="$RPM_DIR/.resolved-url-set.sha256"
        if [[ -s $marker ]] && [[ $(<"$marker") != "$url_fingerprint" ]]; then
            printf 'resolve-packages: Fedora RPM URL set changed; clearing stale RPM cache.\n'
            find "$RPM_DIR" -maxdepth 1 -type f -name '*.rpm' -delete
            rm -f -- "$marker"
        fi

        missing_urls=()
        declare -A expected_package_names=()
        while IFS= read -r package_url; do
            [[ $package_url == http://* || $package_url == https://* ]] || continue
            package_name=${package_url%%\?*}
            package_name=${package_name##*/}
            expected_package_names["$package_name"]=1
            [[ -s "$RPM_DIR/$package_name" ]] || missing_urls+=("$package_url")
        done <"$URL_LIST"
        prune_unexpected_rpms() {
            local cached_rpm cached_name
            shopt -s nullglob
            for cached_rpm in "$RPM_DIR"/*.rpm; do
                cached_name=${cached_rpm##*/}
                [[ ${expected_package_names[$cached_name]+present} ]] || rm -f -- "$cached_rpm"
            done
            shopt -u nullglob
        }
        if ((${#missing_urls[@]} == 0)); then
            prune_unexpected_rpms
            printf 'Reusing %s verified-name Fedora RPM files from the matching resolved URL set.\n' "$download_total"
            printf '%s\n' "$url_fingerprint" >"$marker.tmp"
            mv -f -- "$marker.tmp" "$marker"
            resolve_progress download "$download_total" "$download_total" packages
            break
        fi
        resolve_progress plan 1 1 packages
    else
        status=$?
        cat -- "$URL_LIST"
        case $status in 129|130|131|143) exit "$status" ;; esac
        ((attempt < 3)) || {
            printf 'resolve-packages: RPM dependency resolution failed after 3 attempts (exit %s).\n' "$status" >&2
            exit "$status"
        }
        printf 'resolve-packages: dependency resolution failed (attempt %s/3, exit %s); refreshing mirror metadata before retry.\n' \
            "$attempt" "$status" >&2
        dnf5 "${dnf_args[@]}" clean metadata
        sleep "$((attempt * 5))"
        continue
    fi

    : >"$URL_LIST"
    if TMOS_CLI_PROGRESS_TOTAL="$download_total" \
        tma_tool_progress resolve-download 'Download installer RPMs' dnf5-packages packages \
        dnf5 "${dnf_args[@]}" \
        download --resolve --alldeps --arch=x86_64 --arch=noarch --arch=i686 --destdir="$RPM_DIR" "${packages[@]}"; then
        prune_unexpected_rpms
        printf '%s\n' "$url_fingerprint" >"$marker.tmp"
        mv -f -- "$marker.tmp" "$marker"
        break
    else
        status=$?
    fi
    case $status in 129|130|131|143) exit "$status" ;; esac
    ((attempt < 3)) || {
        printf 'resolve-packages: RPM download failed after 3 attempts (exit %s).\n' "$status" >&2
        exit "$status"
    }
    printf 'resolve-packages: download failed (attempt %s/3, exit %s); refreshing mirror metadata before retry.\n' \
        "$attempt" "$status" >&2
    # Metadata can point to a package removed during an updates sync. Resolve
    # again from fresh metadata and discard the incomplete transaction's RPMs
    # so older versions cannot remain mixed with the newly selected package set.
    dnf5 "${dnf_args[@]}" clean metadata
    find "$RPM_DIR" -maxdepth 1 -type f -name '*.rpm' -delete
    sleep "$((attempt * 5))"
done

# The live root needs only the installer's own runtime. Keep it separate from
# the much larger offline target snapshot so desktop RPM payloads are not
# unpacked into the booted installer filesystem. This pass only emits URLs;
# RPM signatures are verified below from the target Fedora key before use.
live_url_list=$(mktemp "$WORK/live-rpm-urls.XXXXXX")
trap 'rm -f -- "$URL_LIST" "$live_url_list"; [[ -z ${key_extract:-} ]] || rm -rf -- "$key_extract"' EXIT
TMPDIR=/tmp dnf5 --refresh "${dnf_args[@]}" --setopt=gpgcheck=0 download --resolve --alldeps \
    --arch=x86_64 --arch=noarch --url "${runtime_packages[@]}" >"$live_url_list"
live_total=$(awk '/^https?:\/\// { count++ } END { print count+0 }' "$live_url_list")
((live_total > 0)) || { printf 'resolve-packages: DNF resolved no live installer RPM URLs.\n' >&2; exit 1; }
live_copied=0
while IFS= read -r package_url; do
    [[ $package_url == http://* || $package_url == https://* ]] || continue
    package_name=${package_url%%\?*}
    package_name=${package_name##*/}
    [[ -s "$RPM_DIR/$package_name" ]] || {
        printf 'resolve-packages: live RPM %s is absent from the complete Fedora snapshot.\n' "$package_name" >&2
        exit 1
    }
    ln -- "$RPM_DIR/$package_name" "$LIVE_RPM_DIR/$package_name"
    ((live_copied += 1))
    resolve_progress live "$live_copied" "$live_total" rpms
done <"$live_url_list"
((live_copied == live_total)) || {
    printf 'resolve-packages: live RPM URL count changed while staging (%s/%s).\n' "$live_copied" "$live_total" >&2
    exit 1
}

# Use the release's own primary signing key for the embedded repository and
# post-install Fedora updates, rather than assuming the host has that key.
key_package=$(find "$RPM_DIR" -maxdepth 1 -type f -name 'fedora-gpg-keys-*.rpm' -print -quit)
[[ -n $key_package ]] || { printf 'resolve-packages: Fedora target key package is missing.\n' >&2; exit 1; }
key_extract=$(mktemp -d "$WORK/fedora-key.XXXXXX")
trap 'rm -rf -- "$key_extract"; rm -f -- "$URL_LIST"' EXIT
rpm2cpio "$key_package" | (cd "$key_extract" && cpio -idm --quiet --no-absolute-filenames)
target_key=$(find "$key_extract" -type f -name "RPM-GPG-KEY-fedora-${TARGET_FEDORA}-primary" -print -quit)
[[ -s $target_key ]] || {
    printf 'resolve-packages: target Fedora %s primary key is absent from %s.\n' "$TARGET_FEDORA" "$key_package" >&2
    exit 1
}
install -m 0644 "$target_key" "$KEY_DIR/RPM-GPG-KEY-fedora-${TARGET_FEDORA}-primary"
rm -rf -- "$key_extract"

# GNOME installs this temporary tool in the target, not in the live root.
# Verify the actual target x86_64 RPM contents directly. A DNF filelists
# repoquery would fetch the entire upstream filelists metadata even though the
# complete, signature-checked package snapshot is already available locally.
# gresource is only needed by installers that pull glib2-devel (GNOME).  The
# TD profile ships an explicit package list without it, so verify the RPM only
# when the resolved snapshot actually contains it.
glib2_devel_rpm=$(find "$RPM_DIR" -maxdepth 1 -type f -name 'glib2-devel-*.x86_64.rpm' -print -quit)
if [[ -s $glib2_devel_rpm ]]; then
    glib2_devel_name=$(rpm -qp --qf '%{NAME}' "$glib2_devel_rpm")
    glib2_devel_files=$(rpm -qpl "$glib2_devel_rpm")
    if [[ $glib2_devel_name != glib2-devel ]] || ! grep -Fxq /usr/bin/gresource <<<"$glib2_devel_files"; then
        printf 'resolve-packages: target Fedora glib2-devel RPM does not provide /usr/bin/gresource.\n' >&2
        exit 1
    fi
else
    printf 'resolve-packages: glib2-devel not in this profile; skipping the gresource guard.\n'
fi
resolve_progress provider 1 1 checks

# The installer installs gpgme and libgpg-error in the same base-system
# transaction. A packaging regression made libgpg-error own
# /usr/lib64/libgpgme.so.11, which aborts every offline install with a
# transaction test error; the same snapshot also lacked pkgconf-pkg-config for
# libgpg-error-devel. Reject such a snapshot before it reaches the image.
shopt -s nullglob
libgpg_error_devel_rpms=("$RPM_DIR"/libgpg-error-devel-[0-9]*.rpm)
if ((${#libgpg_error_devel_rpms[@]} > 0)); then
    pkgconf_config_rpms=("$RPM_DIR"/pkgconf-pkg-config-[0-9]*.rpm)
    ((${#pkgconf_config_rpms[@]} > 0)) || {
        printf 'resolve-packages: pkgconf-pkg-config x86_64 RPM is missing; libgpg-error-devel would be uninstallable.\n' >&2
        exit 1
    }
    gpgme_rpms=("$RPM_DIR"/gpgme-[0-9]*.x86_64.rpm)
    libgpg_error_rpms=("$RPM_DIR"/libgpg-error-[0-9]*.x86_64.rpm)
    ((${#gpgme_rpms[@]} > 0 && ${#libgpg_error_rpms[@]} > 0)) || {
        printf 'resolve-packages: gpgme or libgpg-error x86_64 RPM is missing from the snapshot.\n' >&2
        exit 1
    }
fi
for libgpg_error_rpm in "${libgpg_error_rpms[@]}"; do
    if rpm -qpl "$libgpg_error_rpm" | grep -Eq '^/usr/lib(64)?/libgpgme[.]so'; then
        printf 'resolve-packages: %s owns libgpgme; it conflicts with gpgme at install time.\n' \
            "$(basename "$libgpg_error_rpm")" >&2
        exit 1
    fi
done
# Compare non-directory payloads so shared directories (for example
# /usr/lib/.build-id) are not mistaken for file conflicts.
files_of() {
    rpm -qp --qf '[%{FILEMODES:perms}\t%{FILENAMES}\n]' "$1" |
        awk -F'\t' '$1 !~ /^d/ {print $2}' | sort -u
}
for gpgme_rpm in "${gpgme_rpms[@]}"; do
    overlap=$(comm -12 \
        <(files_of "$gpgme_rpm") \
        <(files_of "${libgpg_error_rpms[0]}"))
    [[ -z $overlap ]] || {
        printf 'resolve-packages: %s and %s own the same files:\n%s\n' \
            "$(basename "$gpgme_rpm")" "$(basename "${libgpg_error_rpms[0]}")" "$overlap" >&2
        exit 1
    }
done

shopt -s nullglob
rpms=("$RPM_DIR"/*.rpm)
((${#rpms[@]} > 0)) || { printf 'resolve-packages: DNF downloaded no RPMs.\n' >&2; exit 1; }
TMPDIR=/tmp bash "$ROOT/build/verify-fedora-rpm-signatures.sh" \
    "$KEY_DIR/RPM-GPG-KEY-fedora-${TARGET_FEDORA}-primary" "${rpms[@]}"
for package in "${rpms[@]}"; do
    arch=$(rpm -qp --qf '%{ARCH}' "$package")
    [[ "$arch" == x86_64 || "$arch" == noarch || "$arch" == i686 ]] || {
        printf 'resolve-packages: unexpected RPM architecture %s: %s\n' "$arch" "$package" >&2
        exit 1
    }
    checked=$(( ${checked:-0} + 1 ))
    resolve_progress signatures "$checked" "${#rpms[@]}" rpms
done
printf 'Resolved and signature-checked %s Fedora %s profile RPMs on Fedora %s in %s\n' \
    "${#rpms[@]}" "$TARGET_FEDORA" "$HOST_FEDORA" "$RPM_DIR"
printf 'Resolved installer runtime RPM subset: %s packages in %s\n' \
    "$(find "$LIVE_RPM_DIR" -maxdepth 1 -type f -name '*.rpm' | wc -l)" "$LIVE_RPM_DIR"
