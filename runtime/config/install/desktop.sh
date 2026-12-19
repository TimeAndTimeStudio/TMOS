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

# TD desktop payload: compositor, shell, app servers and their units.
if [[ -s /run/install/media/repo/install/td-payload.tar.gz ]]; then
    media=/run/install/media/repo/install
    ( cd "$media" && sha256sum -c td-payload.tar.gz.sha256 )
    tar -xzf "$media/td-payload.tar.gz" -C /
    ldconfig
fi

# App bundles: the installer stages repo/apps under /var/tmp/tmos-apps.  The
# desktop entries are what the shell's Overview and TMC read, so they must be
# extracted, linked under the stable /opt/tmos/apps/<id> path and registered in
# /usr/share/applications.
apps_stage=/var/tmp/tmos-apps
if [[ -d $apps_stage ]]; then
    install -d -m 0755 /opt/tmos/apps /usr/share/applications
    for archive in "$apps_stage"/*.tar.gz; do
        [[ -s $archive ]] || continue
        tar -xzf "$archive" -C /opt/tmos/apps
        base=$(basename "$archive" .tar.gz)
        id=${base%%-*}
        if [[ -d /opt/tmos/apps/$base ]]; then
            ln -sfn "$base" "/opt/tmos/apps/$id"
            # TD renders the bundled HTML/CSS/JS with libtd-web; the node/TMA
            # run-*.sh wrappers are not installed.
            page=
            if [[ $id != tmb ]]; then
                for candidate in web/index.html public/index.html index.html; do
                    if [[ -f "/opt/tmos/apps/$base/$candidate" ]]; then
                        page="/opt/tmos/apps/$base/$candidate"
                        break
                    fi
                done
                for desk in "/opt/tmos/apps/$base"/*.desktop; do
                    [[ -f $desk ]] || continue
                    if [[ -n $page ]]; then
                        sed -i "s|^Exec=.*|Exec=td-web-view --run --title ${id^^} $page|" "$desk"
                    fi
                done
            fi
            find "/opt/tmos/apps/$base" -maxdepth 1 \( \
                -name 'run-*.sh' -o -name managed_app_lifecycle.sh -o \
                -name app_server_systemd.sh \) -delete
            for desk in "/opt/tmos/apps/$base"/*.desktop; do
                [[ -f $desk ]] || continue
                install -m 0644 "$desk" "/usr/share/applications/$(basename "$desk")"
            done
        fi
    done
    find /opt/tmos/apps -type f -exec chmod a+r {} +
    find /opt/tmos/apps -type f -name '*.sh' -exec chmod a+rx {} +
    update-desktop-database /usr/share/applications 2>/dev/null || true
fi
# Overview app icons (PPM, rendered from the bundle SVG at build time).
if [[ -d /run/install/media/repo/icons ]]; then
    install -d -m 0755 /usr/share/tmos/icons
    cp -a --no-preserve=ownership /run/install/media/repo/icons/. /usr/share/tmos/icons/
    find /usr/share/tmos/icons -type f -exec chmod a+r {} +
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
            tmos-tms-server.service tmos-tml-server.service; do
    systemctl enable "$unit" 2>/dev/null || true
done

# Steam: the system stack is x86_64-only. The launcher wrapper exposes the
# bundled 32-bit GL stack (and the bundled Xwayland when shipped) to the Steam
# process only; no i686/X11 package is installed into the system.
if [[ -s /run/install/media/repo/install/steam32-gl.tar.gz ]]; then
    echo 'Installing the Steam launcher and the 32-bit GL bundle'
    media=/run/install/media/repo/install
    ( cd "$media" && sha256sum -c steam32-gl.tar.gz.sha256 )
    install -d -m 0755 /opt/tmos
    tar -xzf "$media/steam32-gl.tar.gz" -C /opt/tmos
    if [[ -s $media/steam-xwayland.tar.gz ]]; then
        ( cd "$media" && sha256sum -c steam-xwayland.tar.gz.sha256 )
        tar -xzf "$media/steam-xwayland.tar.gz" -C /opt/tmos
    fi
    install -d -m 0755 /usr/lib/steam
    tar -xzf "$media/steam-launcher.tar.gz" -C /usr/lib/steam --strip-components=1
    cat >/usr/bin/steam <<'STEAMWRAP'
#!/bin/bash
set -euo pipefail
bundle=/opt/tmos/steam32-gl
export LD_LIBRARY_PATH="$bundle/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export LIBGL_DRIVERS_PATH="$bundle/lib/dri"
export LIBGLX_VENDOR_LIBRARY_NAME=mesa
export __EGL_VENDOR_LIBRARY_FILENAMES="$bundle/share/glvnd/egl_vendor.d/50_mesa_tmos32.json"
steam_root=/opt/tmos/steam
if [[ -d $steam_root/lib64 ]]; then
    export LD_LIBRARY_PATH="$steam_root/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
export XKB_CONFIG_ROOT="$steam_root/share/X11/xkb"
if [[ -x $steam_root/bin/Xwayland && -n ${WAYLAND_DISPLAY:-} ]]; then
    "$steam_root/bin/Xwayland" :9 -rootless -noreset >/dev/null 2>&1 &
    xw_pid=$!
    trap 'kill "$xw_pid" 2>/dev/null || true' EXIT
    export DISPLAY=:9
    for _ in $(seq 1 50); do [[ -S /tmp/.X11-unix/X9 ]] && break; sleep 0.1; done
fi
exec /usr/lib/steam/bin_steam.sh "$@"
STEAMWRAP
    chmod 0755 /usr/bin/steam
    install -d -m 0755 /usr/share/applications
    cat >/usr/share/applications/steam.desktop <<'STEAMDESKTOP'
[Desktop Entry]
Type=Application
Name=Steam
Exec=/usr/bin/steam
Terminal=false
Categories=Game;
STEAMDESKTOP
    chmod 0644 /usr/share/applications/steam.desktop
fi

# Final gate: no GNOME/nodejs may remain.
if ! /usr/libexec/tmos-verify-desktop; then
    echo 'TD desktop verification failed: GNOME/nodejs leftovers remain.' >&2
    exit 1
fi

echo 'TD desktop installation complete: compositor enabled, GNOME/nodejs absent.'