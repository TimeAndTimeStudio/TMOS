#!/bin/bash
# Install the TD desktop into the freshly installed system (M8).
#
# This replaces runtime/config/install/gnome.sh: the package roots come from
# config/packages/desktop-profile.txt (TD only), the GNOME stack and nodejs are
# removed, and the TD compositor is enabled as the display server.  It ends by
# running tmos-verify-desktop, which fails the installation if any GNOME/nodejs
# leftover would survive.
#
# Usage: desktop.sh <installed administrator username>
set -Eeuo pipefail
trap 'status=$?; printf "TD desktop installation failed at line %s (exit %s): %s\n" "$LINENO" "$status" "$BASH_COMMAND" >&2; exit "$status"' ERR
[[ $EUID -eq 0 ]] || { echo 'Run this script as root.' >&2; exit 1; }
install -d -m 0755 /var/log
exec > >(tee -a /var/log/tmos-desktop-install.log) 2>&1

username=${1:?Missing installed administrator username}
getent passwd "$username" >/dev/null || { echo "No such account: $username" >&2; exit 1; }

profile=/usr/share/tmos/desktop-profile.txt
[[ -f $profile ]] || profile=/var/tmp/tmos-desktop-profile.txt
[[ -s $profile ]] || { echo "Missing desktop profile: $profile" >&2; exit 1; }

mapfile -t packages < <(sed -e 's/#.*//' -e 's/[[:space:]]//g' "$profile" | grep -v '^$')
((${#packages[@]} > 0)) || { echo "Empty desktop profile: $profile" >&2; exit 1; }

echo "Installing the TD desktop root set (${#packages[@]} packages)"
dnf --color=never -y install "${packages[@]}"

# GNOME must not stay (gdm as DisplayManager, shell, portals) and nodejs has no
# place in the TD image.  Removing gdm together with its units also removes the
# display-manager symlink.
for pkg in gdm gnome-shell gnome-session gnome-settings-daemon \
           gnome-control-center xdg-desktop-portal-gnome nodejs; do
    if rpm -q "$pkg" >/dev/null 2>&1; then
        echo "Removing $pkg"
        dnf --color=never -y remove "$pkg" || true
    fi
done

# Vendored Kanit (OFL) is the UI font: the media carries the overlay under
# repo/desktop, including the fontconfig rules and tmos-configure-kanit-fonts.
# Install it and let the helper verify the Thai/sans/mono mappings.
font_overlay=/run/install/media/repo/desktop
if [[ ! -d $font_overlay/usr/share/fonts/tmos/kanit ]]; then
    font_overlay=
fi
if [[ -n $font_overlay ]]; then
    echo "Installing vendored Kanit from $font_overlay"
    cp -a --no-preserve=ownership "$font_overlay/." /
    /usr/libexec/tmos-configure-kanit-fonts
else
    echo 'Vendored Kanit overlay is missing from the media.' >&2
    exit 1
fi

# The TD session (compositor + panel) is the display entry point when the
# payload ships it; the headless compositor service remains the fallback for
# images that only carry the M1 bring-up binary.
systemctl disable --now gdm.service 2>/dev/null || true
if [[ -f /usr/lib/systemd/system/td-session.service ]]; then
    systemctl enable td-session.service
    systemctl disable td-compositor.service 2>/dev/null || true
else
    systemctl enable td-compositor.service
fi
systemctl set-default multi-user.target

# The apps' systemd units ship as RPM content; enable what this profile needs.
for unit in tmos-tmc-server.service tmos-tmgit-server.service tmos-tmt-server.service \
            tmos-tmsystem-server.service tmos-tmf-server.service tmos-tmv-server.service \
            tmos-tms-server.service tmos-tml-server.service tmos-tmg-server.service; do
    systemctl enable "$unit" 2>/dev/null || true
done

# Final gate: no GNOME/nodejs may remain.
if ! /usr/libexec/tmos-verify-desktop; then
    echo 'TD desktop verification failed: GNOME/nodejs leftovers remain.' >&2
    exit 1
fi

echo 'TD desktop installation complete: compositor enabled, GNOME/nodejs absent.'