#!/usr/bin/env bash
# Install TMF as the user's GNOME file manager.
set -euo pipefail

# The same script also ships without the repository (live media/app bundles).
# Use the shared UI only when its complete runtime is available.
TMOS_UI_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
if [[ -f "$TMOS_UI_ROOT/build/with-cli-box.sh" && -f "$TMOS_UI_ROOT/App/TMA/scripts/tma_ui.sh" ]]; then
    source "$TMOS_UI_ROOT/App/TMA/scripts/tma_ui.sh"
    tma_ui_bootstrap 'TMF INSTALL' "$TMOS_UI_ROOT" "$TMOS_DATA_ROOT/log/TMF/install/output.log" "$0" "$@"
    tma_ui_begin 'TMF INSTALL'
    tma_plan_singleton "action-${BASHPID}-install" 'TMF INSTALL'
fi

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP_DIR="$HOME/.local/share/applications"
ICON_DIR="$HOME/.local/share/icons/hicolor/scalable/apps"
PORTAL_DIR="$HOME/.local/share/xdg-desktop-portal/portals"
DBUS_DIR="$HOME/.local/share/dbus-1/services"
SYSTEMD_USER_DIR="$HOME/.config/systemd/user"
PORTAL_CONFIG_DIR="${XDG_CONFIG_HOME:-$HOME/.config}/xdg-desktop-portal"
DESKTOP_ID="TMF.desktop"

[[ -x "$ROOT/run-tmf.sh" && -x "$ROOT/tmf" ]] || {
  printf 'Install from the unpacked TMF bundle directory.\n' >&2
  exit 1
}
[[ -x "$ROOT/portal/tmf-portal" && -f "$ROOT/portal/tmf.portal" ]] || {
  printf 'Portal backend files are missing. Rebuild the TMF bundle first.\n' >&2
  exit 1
}
mkdir -p "$APP_DIR" "$ICON_DIR" "$PORTAL_DIR" "$DBUS_DIR" "$PORTAL_CONFIG_DIR" "$SYSTEMD_USER_DIR"
cp "$ROOT/favicon.svg" "$ICON_DIR/tmf.svg"
cp "$ROOT/TMF.desktop" "$APP_DIR/$DESKTOP_ID"
if [[ -f "$APP_DIR/tmf.desktop" ]] && grep -q 'run-tmf.sh' "$APP_DIR/tmf.desktop"; then
  rm -f "$APP_DIR/tmf.desktop"
fi

sed "s|^Exec=.*|Exec=\"$ROOT/portal/tmf-portal\"|" \
    "$ROOT/portal/org.freedesktop.impl.portal.desktop.tmf.service" \
    > "$DBUS_DIR/org.freedesktop.impl.portal.desktop.tmf.service"
cp "$ROOT/portal/tmf.portal" "$PORTAL_DIR/tmf.portal"
sed "s|^ExecStart=.*|ExecStart=\"$ROOT/portal/tmf-portal\"|" \
    "$ROOT/portal/xdg-desktop-portal-tmf.service" \
    > "$SYSTEMD_USER_DIR/xdg-desktop-portal-tmf.service"
node - "$PORTAL_CONFIG_DIR/gnome-portals.conf" <<'JS'
const fs = require('node:fs');
const file = process.argv[2];
let text = fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : '';
if (!/^\[preferred\]\s*$/m.test(text)) text += '\n[preferred]\n';
text = text.replace(/(^\[preferred\]\s*\n)([\s\S]*?)(?=^\[|$(?![\s\S]))/m, (_, header, body) => {
  body = body.replace(/^\s*org\.freedesktop\.impl\.portal\.FileChooser\s*=.*\n?/gmi, '');
  if (!/^\s*default\s*=/m.test(body)) body += '\ndefault=gtk\n';
  return header + body.trimEnd() + '\norg.freedesktop.impl.portal.FileChooser=tmf;gtk\n';
});
fs.writeFileSync(file, text);
JS
# Do not set GTK_USE_PORTAL globally: portal backends themselves use GTK and
# can recurse into xdg-desktop-portal during startup.
rm -f "${XDG_CONFIG_HOME:-$HOME/.config}/environment.d/90-tmf-filechooser.conf"

if command -v desktop-file-validate >/dev/null; then
  desktop-file-validate "$APP_DIR/$DESKTOP_ID"
fi
if command -v update-desktop-database >/dev/null; then
  update-desktop-database "$APP_DIR"
fi
# Write MIME defaults directly too, including during an offline OS installation.
mkdir -p "${XDG_CONFIG_HOME:-$HOME/.config}"
node - "${XDG_CONFIG_HOME:-$HOME/.config}/mimeapps.list" "$DESKTOP_ID" <<'JS'
const fs = require('node:fs');
const [file, id] = process.argv.slice(2);
let text = fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : '';
if (!/^\[Default Applications\]\s*$/m.test(text)) text += '\n[Default Applications]\n';
text = text.replace(/(^\[Default Applications\]\s*\n)([\s\S]*?)(?=^\[|$(?![\s\S]))/m, (_, header, body) => {
  body = body.replace(/^(inode\/directory|x-scheme-handler\/file)\s*=.*\n?/gm, '');
  return header + body.trimEnd() + `\ninode/directory=${id};\nx-scheme-handler/file=${id};\n`;
});
fs.writeFileSync(file, text);
JS
if [[ ${TMF_INSTALL_OFFLINE:-0} != 1 ]] && command -v systemctl >/dev/null; then
  systemctl --user daemon-reload || true
  systemctl --user unset-environment GTK_USE_PORTAL GDK_DEBUG || true
  systemctl --user enable xdg-desktop-portal-tmf.service || true
  systemctl --user restart xdg-desktop-portal-tmf.service || systemctl --user start xdg-desktop-portal-tmf.service || true
fi
if [[ ${TMF_INSTALL_OFFLINE:-0} != 1 ]] && command -v systemctl >/dev/null && systemctl --user is-active --quiet xdg-desktop-portal.service; then
  systemctl --user restart xdg-desktop-portal.service || true
fi

printf 'TMF installed as the default handler for folders.\n'
printf 'TMF is also registered as GNOME’s preferred file chooser portal and started as a user service. Log out and back in if GNOME does not immediately reload the portal configuration.\n'
printf 'To choose another default later: Settings → Default Apps → File Manager.\n'
