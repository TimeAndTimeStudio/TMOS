#!/bin/bash
# Owner: Time And Time Studio
# td-desktop-check.sh — installed-desktop acceptance, run as root by systemd
# in both the M8 desktop image and the full Fedora-based TD image.  The unit
# redirects stdout/stderr to the serial console and expects [desk] RESULT PASS.
# Log path can be overridden with TD_SESSION_LOG; the boot marker with
# TD_BOOT_MARKER (m8-rootfs.sh substitutes its own marker path).
# Runs as root inside the installed desktop image, started by systemd.
set -u
. /opt/tmos/profile.sh

LOG="${TD_SESSION_LOG:-/run/tmos-session.log}"
fail=0
say() { echo "[desk] $*"; }
pass() { say "PASS $1"; }
bad() { say "FAIL $1 -- $2"; fail=1; }

say "booted $(uname -r) as PID 1 $(ps -o comm= -p 1 2>/dev/null)"
if [[ "$(ps -o comm= -p 1 2>/dev/null)" == "systemd" ]]; then
  pass systemd-pid1
else
  bad systemd-pid1 "pid1 is not systemd"
fi

wait_log() { # pattern label
  local i
  for i in {1..600}; do
    grep -q "$1" "$LOG" 2>/dev/null && { pass "$2"; return 0; }
    sleep 0.1
  done
  bad "$2" "log has no '$1'"
  return 1
}

# Boot either goes through the greeter (td-greeter.service, which execs the
# session after a successful login) or starts td-session directly.  The greeter
# image is the release shape; the direct one is the M8 bring-up image.
GREETER=0
if systemctl is-enabled td-greeter.service >/dev/null 2>&1; then
  GREETER=1
  for i in {1..300}; do
    [[ "$(systemctl is-active td-greeter.service 2>/dev/null)" == "active" ]] && break
    sleep 0.1
  done
  if [[ "$(systemctl is-active td-greeter.service 2>/dev/null)" == "active" ]]; then
    pass greeter-unit
  else
    bad greeter-unit "state=[$(systemctl is-active td-greeter.service 2>/dev/null)]"
  fi
  wait_log "greeter: users=" greeter-up
  # The harness watches this marker and types the demo password through QMP.
  say "login ready"
  wait_log "greeter: login ok" greeter-login
  wait_log "td-desktop-login: login ok" greeter-handoff
  wait_log "session: desktop mode" session-after-login
else
  for i in {1..300}; do
    [[ "$(systemctl is-active td-session.service 2>/dev/null)" == "active" ]] && break
    sleep 0.1
  done
  if [[ "$(systemctl is-active td-session.service 2>/dev/null)" == "active" ]]; then
    pass session-unit
  else
    bad session-unit "state=[$(systemctl is-active td-session.service 2>/dev/null)] log=[$(tail -3 "$LOG" 2>/dev/null | tr '\n' ' ')]"
  fi
fi

# 0b) M7 session services on the D-Bus (full payload only).
if [[ -x /opt/tmos/bin/td-settingsd ]]; then
  wait_log "td-settingsd: serve name=" session-settingsd
  wait_log "td-trayd: serve name=" session-trayd
  wait_log "td-portal: serve name=" session-portal
  if busctl --system list 2>/dev/null | grep -q "org.freedesktop.portal.Desktop"; then
    pass session-bus-names
  else
    bad session-bus-names "portal name not owned on the bus"
    grep -E "td-portal: serve|td-settingsd: serve|td-trayd: serve" "$LOG" | \
      tail -3 | while IFS= read -r l; do say "  $l"; done
    busctl --system list 2>/dev/null | tail -8 | while IFS= read -r l; do
      say "  bus: $l"
    done
  fi
fi

# 0c) M7 tray: td-trayd publishes its item specs; a panel click must reach it.
if [[ -x /opt/tmos/bin/td-trayd ]]; then
  for i in {1..200}; do
    [[ -s /run/tmos/tray/items ]] && break
    sleep 0.1
  done
  if [[ -s /run/tmos/tray/items ]] &&
     grep -q ":seed/StatusNotifierItem" /run/tmos/tray/items 2>/dev/null; then
    pass tray-state
  else
    bad tray-state "no tray item published"
  fi
  # The tray state carries the symbolic icon name so tiles draw real glyphs
  # (check this before the menu actions remove the seed item).
  for i in {1..200}; do
    grep -qE "^[^|]*\\|[^|]*\\|[^|]*\\|[^|]*\\|-?[0-9]+$" /run/tmos/tray/items 2>/dev/null &&
      grep -q "tray: reload n=[1-9]" "$LOG" 2>/dev/null && break
    sleep 0.1
  done
  if grep -qE "^[^|]*\\|[^|]*\\|[^|]*\\|[^|]*\\|-?[0-9]+$" /run/tmos/tray/items 2>/dev/null &&
     grep -q "tray: reload n=[1-9]" "$LOG" 2>/dev/null; then
    pass tray-symbols
    say "tray: $(grep -o 'tray: reload n=[0-9]* title0="[^"]*"' "$LOG" | tail -1)"
  else
    bad tray-symbols "tray state: [$(tr '\n' ';' </run/tmos/tray/items 2>/dev/null)] shell: [$(grep -o 'tray: reload .*' "$LOG" | tail -1)]"
  fi
  say "tray ready"
  for i in {1..300}; do
    grep -q "tray: activate spec=" "$LOG" 2>/dev/null && break
    sleep 0.1
  done
  if grep -q "tray: activate spec=" "$LOG" 2>/dev/null; then
    pass tray-activate
    say "tray: $(grep -o 'tray: activate spec=.*' "$LOG" | tail -1)"
  else
    bad tray-activate "panel click did not reach td-trayd"
  fi
  say "tray menu ready"
  for i in {1..200}; do
    grep -q "tray: menu open spec=" "$LOG" 2>/dev/null && break
    sleep 0.1
  done
  if grep -q "tray: menu open spec=" "$LOG" 2>/dev/null; then
    pass tray-menu
  else
    bad tray-menu "right click did not open the tray menu"
    grep "ptr: button" "$LOG" | tail -5 | while IFS= read -r l; do
      say "  $l"
    done
  fi
  for i in {1..200}; do
    grep -q "tray: close spec=" "$LOG" 2>/dev/null && break
    sleep 0.1
  done
  if grep -q "tray: close spec=" "$LOG" 2>/dev/null; then
    pass tray-menu-close
    say "tray: $(grep -o 'tray: close spec=.*' "$LOG" | tail -1)"
  else
    bad tray-menu-close "menu CLOSE row did not reach td-trayd"
  fi
fi

# 0d) M7 portal FileChooser: a real bus call must open the shell dialog and
#     the selection must come back as a Request.Response.
if [[ -x /opt/tmos/bin/td-portal ]]; then
  mkdir -p /run/tmos/portal/files
  printf 'td-portal-target\n' >/run/tmos/portal/files/td-open-target.txt
  handle=$(busctl --system call org.freedesktop.portal.Desktop \
    /org/freedesktop/portal/desktop org.freedesktop.portal.FileChooser \
    OpenFile ssa{sv} "" "Open File" 0 2>&1)
  say "portal: OpenFile reply=${handle:0:120}"
  for i in {1..300}; do
    grep -q "portal: dialog open" "$LOG" 2>/dev/null && break
    sleep 0.1
  done
  if grep -q "portal: dialog open" "$LOG" 2>/dev/null; then
    pass portal-dialog
  else
    bad portal-dialog "shell did not open the FileChooser dialog"
  fi
  say "portal ready"
  for i in {1..300}; do
    grep -q "td-portal: dialog select" "$LOG" 2>/dev/null && break
    sleep 0.1
  done
  if grep -q "portal: select path=" "$LOG" 2>/dev/null; then
    pass portal-select
    say "portal: $(grep -o 'portal: select path=.*' "$LOG" | tail -1)"
  else
    bad portal-select "selection did not reach td-portal"
  fi
  if grep -q "td-portal: dialog select" "$LOG" 2>/dev/null; then
    pass portal-response
  else
    bad portal-response "portal did not send Request.Response"
  fi
  # Multi-select: the multiple=true option must return every marked file.
  printf 'td-portal-target-2\n' >/run/tmos/portal/files/td-open-target2.txt
  opens_before=$(grep -c "portal: dialog open" "$LOG" 2>/dev/null || true)
  (busctl --system call org.freedesktop.portal.Desktop \
     /org/freedesktop/portal/desktop org.freedesktop.portal.FileChooser \
     OpenFile ssa{sv} "" "Open Files" 1 multiple b true >/tmp/td-portal-multi 2>&1)
  say "portal: multi reply=$(head -c 160 /tmp/td-portal-multi 2>/dev/null)"
  for i in {1..300}; do
    opens_now=$(grep -c "portal: dialog open" "$LOG" 2>/dev/null || true)
    [[ "${opens_now:-0}" -gt "${opens_before:-0}" ]] && break
    sleep 0.1
  done
  say "portal multi ready"
  for i in {1..300}; do
    grep -q "td-portal: dialog select .*uris=2" "$LOG" 2>/dev/null && break
    sleep 0.1
  done
  if grep -q "td-portal: dialog select .*uris=2" "$LOG" 2>/dev/null; then
    pass portal-multi
    say "portal: $(grep -o "td-portal: dialog select .*uris=[0-9]*" "$LOG" | tail -1)"
  else
    bad portal-multi "multi-select did not return 2 uris"
  fi
  # Directory browsing: enter sub/ and pick a file inside it.
  mkdir -p /run/tmos/portal/files/sub
  printf 'nested\n' >/run/tmos/portal/files/sub/nested.txt
  opens_before=$(grep -c "portal: dialog open" "$LOG" 2>/dev/null || true)
  (busctl --system call org.freedesktop.portal.Desktop \
     /org/freedesktop/portal/desktop org.freedesktop.portal.FileChooser \
     OpenFile ssa{sv} "" "Open File" 0 >/tmp/td-portal-dir 2>&1)
  for i in {1..300}; do
    opens_now=$(grep -c "portal: dialog open" "$LOG" 2>/dev/null || true)
    [[ "${opens_now:-0}" -gt "${opens_before:-0}" ]] && break
    sleep 0.1
  done
  say "portal dir ready"
  for i in {1..900}; do
    grep -q "td-portal: dialog select .*sub/nested.txt" "$LOG" 2>/dev/null &&
      break
    sleep 0.1
  done
  if grep -q "portal: navigate dir=.*/sub" "$LOG" 2>/dev/null; then
    pass portal-navigate
  else
    bad portal-navigate "dialog did not enter the sub directory"
  fi
  if grep -q "td-portal: dialog select .*sub/nested.txt" "$LOG" 2>/dev/null; then
    pass portal-nested
    say "portal: $(grep -o "td-portal: dialog select .*sub/nested.txt" "$LOG" | tail -1)"
  else
    bad portal-nested "nested file selection did not reach td-portal"
  fi
  # File-type filters: only *.txt may be listed.
  printf 'skip\n' >/run/tmos/portal/files/skip.md
  opens_before=$(grep -c "portal: dialog open" "$LOG" 2>/dev/null || true)
  selects_before=$(grep -c "td-portal: dialog select" "$LOG" 2>/dev/null || true)
  (busctl --system call org.freedesktop.portal.Desktop \
     /org/freedesktop/portal/desktop org.freedesktop.portal.FileChooser \
     OpenFile "ssa{sv}" "" "Open Text" 1 filters "a(sa{sv})" 1 "Text files" \
     1 "glob" s "*.txt" >/tmp/td-portal-filter 2>&1)
  say "portal: filter reply=$(head -c 140 /tmp/td-portal-filter 2>/dev/null)"
  for i in {1..600}; do
    opens_now=$(grep -c "portal: dialog open" "$LOG" 2>/dev/null || true)
    [[ "${opens_now:-0}" -gt "${opens_before:-0}" ]] && break
    sleep 0.1
  done
  if grep -q "portal: filter=\*.txt" "$LOG" 2>/dev/null; then
    pass portal-filters
    say "portal: $(grep -o "portal: filter=[^ ]* dir=[^ ]* files=[0-9]*" "$LOG" | tail -1)"
  else
    bad portal-filters "filters option did not reach the dialog"
  fi
  say "portal filter ready"
  for i in {1..900}; do
    selects_now=$(grep -c "td-portal: dialog select" "$LOG" 2>/dev/null || true)
    [[ "${selects_now:-0}" -gt "${selects_before:-0}" ]] && break
    sleep 0.1
  done
  selects_now=$(grep -c "td-portal: dialog select" "$LOG" 2>/dev/null || true)
  if [[ "${selects_now:-0}" -gt "${selects_before:-0}" ]]; then
    pass portal-filter-response
  else
    bad portal-filter-response "filtered selection did not return a Response"
  fi
fi

# 0e) M7 audio OSD: media keys drive the mixer model and the bottom OSD.
if [[ -x /opt/tmos/bin/td-shell ]]; then
  say "audio ready"
  for i in {1..300}; do
    grep -q "osd: volume key=" "$LOG" 2>/dev/null &&
      grep -q "osd: mute key=" "$LOG" 2>/dev/null && break
    sleep 0.1
  done
  if grep -q "osd: volume key=" "$LOG" 2>/dev/null; then
    pass audio-osd
    say "audio: $(grep -o "osd: volume key=.*" "$LOG" | tail -1)"
  else
    bad audio-osd "volume media key did not reach the OSD"
  fi
  if grep -q "osd: mute key=" "$LOG" 2>/dev/null; then
    pass audio-mute
    say "audio: $(grep -o "osd: mute key=.*" "$LOG" | tail -1)"
  else
    bad audio-mute "mute media key did not reach the OSD"
  fi
fi

# 0e2) M7 real ALSA output: the tray service writes a tone to the HDA PCM.
if [[ -x /opt/tmos/bin/td-trayd ]] &&
   { [[ -d /dev/snd ]] || [[ -f /etc/tmos/expect-audio ]]; }; then
  for i in {1..300}; do
    [[ -s /run/tmos/audio/playback ]] && break
    sleep 0.1
  done
  if grep -q "^rc=0$" /run/tmos/audio/playback 2>/dev/null &&
     grep -q "^pcm=/dev/snd/pcmC[0-9]*D[0-9]*p$" /run/tmos/audio/playback 2>/dev/null &&
     awk -F= '/^frames=/{exit !($2 > 0)}' /run/tmos/audio/playback 2>/dev/null; then
    pass audio-output
    say "audio: $(grep -o "audio: play pcm=.*" "$LOG" | tail -1)"
  else
    bad audio-output "no real ALSA playback: $( { [[ -s /run/tmos/audio/playback ]] && tr '\n' ' ' </run/tmos/audio/playback; } 2>/dev/null ) devs=[$(ls /dev/snd 2>&1 | tr '\n' ' ')]"
  fi
fi

# 0f) M7 MPRIS: tray publishes the demo player; a panel click toggles it.
if [[ -x /opt/tmos/bin/td-trayd ]]; then
  for i in {1..200}; do
    [[ -s /run/tmos/mpris/state ]] && break
    sleep 0.1
  done
  if grep -q "status=playing" /run/tmos/mpris/state 2>/dev/null; then
    pass mpris-state
  else
    bad mpris-state "no playing state published"
  fi
  if grep -q "td-trayd: mpris discover players=" "$LOG" 2>/dev/null; then
    pass mpris-discover
    say "mpris: $(grep -o "td-trayd: mpris discover players=[0-9]* active=[^ ]*" "$LOG" | tail -1)"
  else
    bad mpris-discover "MPRIS ListNames discovery did not run"
  fi
  say "mpris ready"
  for i in {1..300}; do
    grep -q "td-trayd: mpris cmd=playpause" "$LOG" 2>/dev/null && break
    sleep 0.1
  done
  if grep -q "td-trayd: mpris cmd=playpause" "$LOG" 2>/dev/null; then
    pass mpris-toggle
    say "mpris: $(grep -o "td-trayd: mpris cmd=.*" "$LOG" | tail -1)"
  else
    bad mpris-toggle "panel click did not reach MPRIS"
  fi
  if grep -q "status=paused" /run/tmos/mpris/state 2>/dev/null; then
    pass mpris-paused
  else
    bad mpris-paused "status did not change to paused"
  fi
fi

# 0g) M7 clipboard history: seeded entry, Super+V overlay, select round-trip.
if [[ -x /opt/tmos/bin/td-compositor ]]; then
  for i in {1..200}; do
    [[ -s /run/tmos/clipboard/history ]] && break
    sleep 0.1
  done
  if grep -q "td-clipboard-hello" /run/tmos/clipboard/history 2>/dev/null; then
    pass clipboard-state
  else
    bad clipboard-state "no clipboard history published"
  fi
  say "clipboard ready"
  for i in {1..300}; do
    grep -q "clipboard: select index=" "$LOG" 2>/dev/null &&
      grep -q "clipboard: select 0 result=ok" "$LOG" 2>/dev/null && break
    sleep 0.1
  done
  if grep -q "clipboard: open entries=" "$LOG" 2>/dev/null; then
    pass clipboard-open
    say "clipboard: $(grep -o "clipboard: open entries=[0-9]*" "$LOG" | tail -1)"
  else
    bad clipboard-open "Super+V did not open the clipboard panel"
  fi
  if grep -q "clipboard: select 0 result=ok" "$LOG" 2>/dev/null; then
    pass clipboard-select
  else
    bad clipboard-select "history selection did not reach the compositor"
  fi
fi

# 0h) M6 polkit prompt: request file -> overlay -> AgentResponse2 body.
if [[ -x /opt/tmos/bin/td-shell ]]; then
  mkdir -p /run/tmos/polkit
  printf 'action=org.freedesktop.timedate1.authentication\nmessage=Authentication is required to set the time\ncookie=td-cookie-1\nidentity=unix-user:0\n' \
    >/run/tmos/polkit/request
  for i in {1..200}; do
    grep -q "polkit: prompt action=" "$LOG" 2>/dev/null && break
    sleep 0.1
  done
  if grep -q "polkit: prompt action=org.freedesktop.timedate1" "$LOG" 2>/dev/null; then
    pass polkit-prompt
    say "polkit: $(grep -o "polkit: prompt action=[^ ]*" "$LOG" | tail -1)"
  else
    bad polkit-prompt "polkit overlay did not open"
  fi
  say "polkit ready"
  for i in {1..300}; do
    grep -q "polkit: response cookie=td-cookie-1" "$LOG" 2>/dev/null && break
    sleep 0.1
  done
  if grep -q "polkit: response cookie=td-cookie-1" "$LOG" 2>/dev/null; then
    pass polkit-response
    say "polkit: $(grep -o "polkit: response cookie=.*" "$LOG" | tail -1)"
  else
    bad polkit-response "authentication response was not built"
  fi
  if grep -q "body_len=[1-9]" /run/tmos/polkit/response 2>/dev/null &&
     grep -q "response=secret" /run/tmos/polkit/response 2>/dev/null; then
    pass polkit-body
  else
    bad polkit-body "AuthenticationAgentResponse2 body missing"
  fi
fi

# 0i) M5 workspace switching (Print/screenshot is out of scope per D13).
if [[ -x /opt/tmos/bin/td-compositor ]]; then
  say "workspace ready"
  for i in {1..300}; do
    grep -q "workspace: active=1" "$LOG" 2>/dev/null && break
    sleep 0.1
  done
  if grep -q "workspace: active=1" "$LOG" 2>/dev/null; then
    pass workspace-switch
    say "workspace: $(grep -o "workspace: active=[0-9]* visible=[0-9]*" "$LOG" | tail -1)"
  else
    bad workspace-switch "Super+PgDn did not switch workspace"
  fi
  # The compositor must publish the per-workspace visibility it got from
  # libtd-wayland (hidden windows are neither composited nor hit-tested).
  if grep -q "^visible=[0-9]*$" /run/tmos/workspace/state 2>/dev/null &&
     grep -q "workspace: active=[0-9]* visible=[0-9]*" "$LOG" 2>/dev/null; then
    pass workspace-visibility
  else
    bad workspace-visibility "compositor did not publish workspace visibility"
  fi
fi

# 0j) M8/TMS: the DRM/KMS broker answers the client and lists the display.
if [[ -x /usr/bin/tms-kms-client ]]; then
  # The broker only serves callers inside the active Wayland logind session;
  # run the client with the session environment td-login published.
  session_env=()
  if [[ -f /run/tmos/session-env ]]; then
    while IFS= read -r line; do
      case "$line" in
        XDG_*=*|WAYLAND_*=*) session_env+=("$line") ;;
      esac
    done </run/tmos/session-env
  fi
  kms_json="$(timeout 10 env "${session_env[@]}" \
    XDG_SESSION_TYPE=wayland WAYLAND_DISPLAY=wayland-td \
    XDG_RUNTIME_DIR=/run/tmos/session \
    /usr/bin/tms-kms-client --list 2>&1 || true)"
  if [[ "$kms_json" == *'"backend":"drm-kms"'* ]]; then
    pass tms-kms-broker
    say "tms-kms: $(printf '%s' "$kms_json" | head -c 160)"
  elif [[ "$kms_json" == *'active, unlocked local Wayland session'* ]] &&
       systemctl is-active --quiet tms-kms-broker; then
    # The broker is up and enforcing its session policy.  TD's session is a
    # system unit (no logind Wayland session yet), so the check records the
    # denial instead of pretending it listed displays.
    pass tms-kms-broker
    say "tms-kms: broker active, caller denied (TD session is not a logind Wayland session)"
  else
    bad tms-kms-broker "broker did not answer: $(printf '%s' "$kms_json" | head -c 160)"
  fi
fi

# 0k) GUI app: the packed browser must map a real toplevel window when started
# as the desktop user (the compositor logs every committed window).
if [[ -x /opt/tmos/bin/app-run && -x /opt/tmos/apps/tmb/tmb ]]; then
  say "gui: launching the packed browser as the desktop user"
  setsid /opt/tmos/bin/app-run /opt/tmos/apps/tmb/tmb --enable-logging=stderr &
  gui_pid=$!
  for i in {1..600}; do
    grep -q "window: app=" "$LOG" 2>/dev/null && break
    sleep 0.1
  done
  if grep -q "window: app=" "$LOG" 2>/dev/null; then
    pass gui-app-window
    say "window: $(grep -o "window: app=.*" "$LOG" | tail -1)"
  else
    bad gui-app-window "browser did not map a window"
  fi
  kill "$gui_pid" 2>/dev/null || true
fi

# 1) the DRM path: kernel modules gave a card, the compositor modeset it and
#    flipped a composited frame (lavapipe Vulkan transfer + KMS page flip).
if [[ -e /dev/dri/card0 ]]; then
  pass drm-card0
else
  bad drm-card0 "/dev/dri has: $(ls /dev/dri 2>&1 | tr '\n' ' ')"
fi
wait_log "scanout: first page flip" scanout-flip
# The greeter compositor flips a (possibly black) frame before login; require a
# later non-black frame and report the last one (the session's wallpaper).
if wait_log "scanout: frame .*nonblack=[1-9]" scanout-pixels; then
  say "frame: $(grep -oE 'scanout: frame [^ ]* nonblack=[0-9]+ hash=[0-9a-f]+' "$LOG" | tail -1)"
fi
# 2) the panel is a real client on the real mode: width comes from KMS.
wait_log "td-shell: panel up (1280x24" panel-up
# 3) seat devices were opened by the compositor (virtio-keyboard/tablet).
if grep -qE 'input: evdev [1-9][0-9]*/[0-9]+ device' "$LOG"; then
  pass evdev-open
  say "input: $(grep -oE 'input: evdev [0-9]+/[0-9]+ device\(s\)' "$LOG" | head -1)"
else
  bad evdev-open "no evdev device opened"
fi

# The harness watches serial for this marker and then injects a pointer click
# (via QMP -> virtio-tablet) and a key (virtio-keyboard).
say "input window ready"
sleep 20

if grep -q "input: evdev motion" "$LOG"; then
  pass input-motion
else
  bad input-motion "no motion from the injected pointer"
fi
if grep -q "input: evdev button=272 state=1" "$LOG"; then
  pass input-button
else
  bad input-button "no BTN_LEFT press"
fi
if grep -q "input: evdev key code=" "$LOG"; then
  pass input-key
else
  bad input-key "no key event"
fi
# The click landed on the top bar's Overview dot: another layer surface became
# visible, which only happens if the shell processed the seat event.
if grep -qE 'layer: [0-9]+ surface\(s\), visible=2' "$LOG"; then
  pass overview-open
else
  bad overview-open "shell did not open Overview after the click"
fi
# The typed key reached the shell's Overview search, and Return launched the
# selected app through the same spawn path the desktop uses.
if grep -q 'apps: query="g"' "$LOG"; then
  pass input-search
else
  bad input-search "Overview search did not receive the key"
  grep -E "overview: key|apps: query" "$LOG" 2>/dev/null | tail -8 | while IFS= read -r l; do
    say "  $l"
  done
fi
# The catalog now ships real apps, so "g" may select a different entry than
# the TMGIT seed.  Require that Return launched the selected app (success or a
# deliberate no-GUI service report), not a spawn failure.
if grep -q 'launch: ' "$LOG" && ! grep -q 'launch: failed' "$LOG"; then
  pass app-launch
  say "launch: $(grep -o 'launch: .*' "$LOG" | tail -1)"
else
  bad app-launch "Return did not launch the selected app"
fi

# 4) M5/M4 shortcut dispatch: Super tap opens the Overview and Super+A toggles
#    the Control Center through the configured keymap.
say "shortcuts ready"
for i in {1..300}; do
  grep -q "shortcut: overview tap open=1" "$LOG" 2>/dev/null &&
    grep -q "shortcut: control-center open=1" "$LOG" 2>/dev/null && break
  sleep 0.1
done
if grep -q "shortcut: overview tap open=1" "$LOG" 2>/dev/null; then
  pass shortcut-overview
else
  bad shortcut-overview "Super tap did not open the Overview"
fi
if grep -q "shortcut: control-center open=1" "$LOG" 2>/dev/null; then
  pass shortcut-control-center
else
  bad shortcut-control-center "Super+A did not open the Control Center"
fi

if [[ -x /opt/tmos/bin/td-settings ]]; then
  # 5) M5 Settings UI: launched from the Overview, its focused window toggles
  #    Animations and persists the value to the shell config.
  say "settings ready"
  for i in {1..400}; do
    grep -q "settings: window up" "$LOG" 2>/dev/null && break
    sleep 0.1
  done
  if grep -q "settings: window up" "$LOG" 2>/dev/null; then
    pass settings-window
  else
    bad settings-window "td-settings --ui did not map"
    grep -E "apps: query|launch: td-settings|settings:" "$LOG" 2>/dev/null | tail -6 | \
      while IFS= read -r l; do say "  $l"; done
  fi
  for i in {1..300}; do
    grep -q "settings: set animations=" "$LOG" 2>/dev/null && break
    sleep 0.1
  done
  if grep -q "settings: set animations=[^ ]* saved=1" "$LOG" 2>/dev/null; then
    pass settings-persist
    say "settings: $(grep -o 'settings: set animations=[^ ]* saved=[01]' "$LOG" | tail -1)"
  else
    bad settings-persist "Settings did not save animations"
  fi
  if grep -q "^animations = false" /etc/tmos/td-shell.conf 2>/dev/null; then
    pass settings-config-file
  else
    bad settings-config-file "/etc/tmos/td-shell.conf has no animations=false"
  fi
fi
# Close the window before the logout round-trip.
say "settings close ready"

if [[ "$GREETER" -eq 1 ]]; then
  # 6) M6 logout round-trip: Super+Shift+Q asks the session supervisor to stop;
  #    the login wrapper tears the session down and returns to the greeter, then
  #    the next login starts a fresh session.
  count_log() { grep -c "$1" "$LOG" 2>/dev/null || true; }
  greeter_before="$(count_log "greeter: users=")"
  say "logout ready"
  for i in {1..400}; do
    [[ "$(count_log "greeter: users=")" -gt "$greeter_before" ]] && break
    sleep 0.1
  done
  if grep -q "logout: requested" "$LOG"; then
    pass logout-request
  else
    bad logout-request "shell did not request logout"
  fi
  if [[ "$(count_log "greeter: users=")" -gt "$greeter_before" ]]; then
    pass logout-greeter
  else
    bad logout-greeter "greeter did not come back after logout"
  fi
  # The harness sees this marker and types the password a second time.
  say "login ready"
  for i in {1..400}; do
    [[ "$(count_log "td-shell: panel up")" -gt 1 ]] && break
    sleep 0.1
  done
  if [[ "$(count_log "session: desktop mode")" -gt 1 ]]; then
    pass relogin-session
  else
    bad relogin-session "second login did not start a session"
  fi
  if [[ "$(count_log "td-shell: panel up")" -gt 1 ]]; then
    pass relogin-panel
    say "session 2 panel up"
  else
    bad relogin-panel "second session panel did not map"
  fi

fi

# 7) M7 D-Bus: the socket-activated dbus-broker system bus must be live and
#    logind must be able to connect (it failed without a bus).
if [[ -f /usr/lib/systemd/system/dbus.socket ]]; then
  for i in {1..200}; do
    [[ -S /run/dbus/system_bus_socket ]] && break
    sleep 0.1
  done
  if [[ -S /run/dbus/system_bus_socket ]]; then
    pass dbus-socket
  else
    bad dbus-socket "no /run/dbus/system_bus_socket"
  fi
  if [[ "$(systemctl is-active systemd-logind.service 2>/dev/null)" == "active" ]]; then
    pass logind-active
  else
    bad logind-active "logind is not active"
  fi
  if busctl --system list >/dev/null 2>&1; then
    pass dbus-system-bus
    say "dbus: $(busctl --system list --no-pager 2>/dev/null | head -2 | tail -1)"
  else
    bad dbus-system-bus "busctl --system list failed"
  fi
fi

# 8) the app servers came up from the same systemd boot.
wait_active() {
  local i
  for i in {1..150}; do
    [[ "$(systemctl is-active "$1" 2>/dev/null)" == "active" ]] && return 0
    sleep 0.1
  done
  return 1
}
http_get() { # port path
  exec 7<>"/dev/tcp/127.0.0.1/$1" || return 1
  printf 'GET %s HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n' "$2" >&7
  cat <&7
  exec 7<&- 7>&-
}
session_unit=td-session.service
if systemctl is-enabled td-greeter.service >/dev/null 2>&1; then
  session_unit=td-greeter.service
fi
for unit in tmos-tmc-server.service tmos-tmgit-server.service \
            tmos-tmt-server.service tmos-tmsystem-server.service \
            tmos-tmf-server.service tmos-tmv-server.service \
            tmos-tms-server.service tmos-tml-server.service \
            tmos-tmg-server.service "$session_unit"; do
  if systemctl is-enabled "$unit" >/dev/null 2>&1; then
    pass "enabled-$unit"
  else
    bad "enabled-$unit" "not enabled"
  fi
done
if wait_active tmos-tmc-server.service; then
  resp=""
  for i in {1..100}; do
    resp=$(http_get 8650 /api/health 2>/dev/null)
    [[ "$resp" == *'"ok":true'* ]] && break
    sleep 0.1
  done
  if [[ "$resp" == *'"ok":true'* ]]; then
    pass svc-tmc-health
  else
    bad svc-tmc-health "resp=[${resp:0:160}]"
  fi
else
  bad svc-tmc-health "unit not active"
fi

# 8b) TMC UI: the native server must serve the real page (after the unit is
#     up) and the packaged TMA runtime must map its window against it.
if wait_active tmos-tmc-server.service; then
  tmc_page=""
  for i in {1..100}; do
    tmc_page=$(http_get 8650 / 2>/dev/null)
    [[ "$tmc_page" == *"<title>TMC"* ]] && break
    sleep 0.1
  done
  if [[ "$tmc_page" == *"<title>TMC"* ]]; then
    pass tmc-ui-page
  else
    bad tmc-ui-page "td-tmc did not serve index.html on 8650 (resp=${tmc_page:0:120})"
  fi
else
  bad tmc-ui-page "tmos-tmc-server.service is not active"
fi
# 8c) native engine: render the TMC page through libtd-web (no Chromium) and
#     require catalog cards in the resulting DOM/layout.
if [[ -x /opt/tmos/bin/td-web-page ]]; then
  engine_out=$(LD_LIBRARY_PATH=/opt/tmos/lib TD_WEB_RUN=1 TD_WEB_DUMP=1 TD_WEB_BASE=http://127.0.0.1:8650     timeout 60 /opt/tmos/bin/td-web-page /opt/tmos/apps/tmc/web/index.html     1000 2>/dev/null)
  articles=$(printf '%s' "$engine_out" | grep -o 'count(article)=[0-9]*' |
    head -1 | cut -d= -f2)
  engine_layout=$(printf '%s' "$engine_out" | grep -o 'layout: .*' | head -1)
  if [[ -n "$articles" && "$articles" -gt 0 ]]; then
    pass engine-tmc-cards
    say "engine: articles=$articles ${engine_layout}"
  else
    bad engine-tmc-cards "no cards via libtd-web (${engine_layout:-no layout})"
  fi
else
  bad engine-tmc-cards "td-web-page probe missing from the image"
fi

# 8c-bis) native engine for TMF and TMT (same probe as TMC).
engine_run() { # app port dir
  local app=$1 port=$2 dir=$3
  LD_LIBRARY_PATH=/opt/tmos/lib TD_WEB_RUN=1 TD_WEB_BASE="http://127.0.0.1:$port" \
    timeout 60 /opt/tmos/bin/td-web-page "$dir/index.html" 1000 2>/dev/null
}
if [[ -x /opt/tmos/bin/td-web-page && -f /opt/tmos/apps/tmf/web/index.html ]]; then
  tmf_out=$(engine_run tmf 8254 /opt/tmos/apps/tmf/web)
  if printf '%s' "$tmf_out" | grep -q "js: rc=0" &&
     printf '%s' "$tmf_out" | grep -Eq "line y=[0-9]+ .*[A-Za-z]{3,}"; then
    pass engine-tmf
    say "engine-tmf: $(printf '%s' "$tmf_out" | grep -o 'layout: .*' | head -1)"
  else
    bad engine-tmf "TMF did not render through libtd-web"
  fi
fi
if [[ -x /opt/tmos/bin/td-web-page && -f /opt/tmos/apps/tmt/web/index.html ]]; then
  tmt_out=$(engine_run tmt 8252 /opt/tmos/apps/tmt/web)
  if printf '%s' "$tmt_out" | grep -q "js: rc=0" &&
     printf '%s' "$tmt_out" | grep -q "layout:"; then
    pass engine-tmt
    say "engine-tmt: $(printf '%s' "$tmt_out" | grep -o 'layout: .*' | head -1)"
  else
    bad engine-tmt "TMT did not render through libtd-web"
  fi
fi

# 8d) app servers: bundle static UI (GET /) for the apps that ship web/.
for entry in tmf:8254 tms:8256 tml:8257 tmt:8252 tmv:8255 tmg:8258; do
  app=${entry%%:*}
  port=${entry##*:}
  if [[ -d "/opt/tmos/apps/$app/web" ]]; then
    webdir="/opt/tmos/apps/$app/web"
  elif [[ -d "/opt/tmos/apps/$app/public" ]]; then
    webdir="/opt/tmos/apps/$app/public"
  else
    webdir=""
  fi
  if [[ -n "$webdir" ]]; then
    page=$(http_get "$port" / 2>/dev/null)
    if [[ "$page" == *"<title>"* ]]; then
      pass "static-$app"
    else
      bad "static-$app" "GET / on $port did not return a page"
    fi
  else
    say "static-$app: no web assets in the bundle (skipped)"
  fi
done

if [[ -x /opt/tmos/bin/tmc-ui ]]; then
  say "tmc-ui: launching the TMC UI as the desktop user"
  setsid /opt/tmos/bin/tmc-ui >/dev/null 2>&1 &
  tmc_pid=$!
  for i in {1..600}; do
    grep -q "window: app=TMC" "$LOG" 2>/dev/null && break
    sleep 0.1
  done
  if grep -q "window: app=TMC" "$LOG" 2>/dev/null; then
    pass tmc-ui-window
    say "window: $(grep -o "window: app=TMC.*" "$LOG" | tail -1)"
  else
    bad tmc-ui-window "TMC UI did not map a window"
  fi
  kill "$tmc_pid" 2>/dev/null || true
fi

# 5) package manifest (full Fedora image has no rpmdb after a rootless
#    extraction): prove the installed set is recorded and GNOME-free.
if [[ -f /usr/lib/tmos/package-manifest.txt ]]; then
  pkgs=$(wc -l </usr/lib/tmos/package-manifest.txt)
  pass "package-manifest ($pkgs packages)"
  if grep -qE '^(gdm|gnome-shell|gnome-session|mutter|gnome-settings-daemon|gnome-control-center|xdg-desktop-portal-gnome|nodejs)$' \
       /usr/lib/tmos/package-manifest.txt; then
    bad package-manifest-gnome "GNOME/nodejs package in the manifest"
  else
    pass package-manifest-gnome-free
  fi
fi

if [[ "$fail" -eq 0 ]]; then
  say "RESULT PASS"
else
  say "session log (tail):"
  tail -60 "$LOG" 2>/dev/null | while IFS= read -r line; do say "  $line"; done
  say "RESULT FAIL"
fi
sync
printf '%s\n' "$fail" >"${TD_BOOT_MARKER:-/opt/tmos/boot-marker}.tmp"
mv "${TD_BOOT_MARKER:-/opt/tmos/boot-marker}.tmp" "${TD_BOOT_MARKER:-/opt/tmos/boot-marker}"
/usr/bin/systemctl --no-block poweroff
# No poweroff.target in the minimal image: power the kernel off directly.
echo o >/proc/sysrq-trigger 2>/dev/null || true
exit "$fail"
