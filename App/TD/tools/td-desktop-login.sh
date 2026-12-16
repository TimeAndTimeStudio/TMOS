#!/bin/sh
# Owner: Time And Time Studio
# td-desktop-login.sh — boot-time greeter <-> desktop session loop.
#
# Each cycle:
#   1. start a scanout compositor and run td-greeter against it;
#   2. after a successful login, tear that compositor down;
#   3. run td-session --desktop (its own compositor + panel);
#   4. when the session asks for logout (TD_LOGOUT_FILE) it stops cleanly and
#      the loop returns to the greeter for the next login.
#
# Auth is the documented fallback backend with the image's demo account
# (td/td) because the minimal image has no PAM account database; it is a
# bring-up credential, not a release credential.
set -u

LOGIN_RD=/run/tmos/login
SESSION_RD=/run/tmos/session
LOGOUT_FILE="$SESSION_RD/logout"
export PATH=/opt/tmos/bin:/usr/bin:/bin:/usr/sbin:/sbin
export LD_LIBRARY_PATH=/opt/tmos/lib
export LC_ALL=C
export TD_AUTH_BACKEND=fallback

cpid=''
spid=''
cleanup() {
  [ -n "$cpid" ] && kill "$cpid" 2>/dev/null
  [ -n "$spid" ] && kill "$spid" 2>/dev/null
}
trap cleanup TERM INT

while :; do
  mkdir -p "$LOGIN_RD"
  chmod 0700 "$LOGIN_RD"
  rm -f "$LOGIN_RD/wayland-td-login"
  export XDG_RUNTIME_DIR="$LOGIN_RD"

  td-compositor --serve --auto --evdev --socket wayland-td-login &
  cpid=$!
  i=0
  while [ "$i" -lt 100 ]; do
    [ -S "$LOGIN_RD/wayland-td-login" ] && break
    kill -0 "$cpid" 2>/dev/null || break
    i=$((i + 1))
    sleep 0.1
  done

  td-greeter --ui --socket wayland-td-login --user td:TD --password td \
    --session true
  rc=$?
  kill "$cpid" 2>/dev/null
  wait "$cpid" 2>/dev/null
  cpid=''
  if [ "$rc" -ne 0 ]; then
    echo "td-desktop-login: greeter exited rc=$rc; not starting a session"
    exit "$rc"
  fi

  mkdir -p "$SESSION_RD" /run/tmos/tray /run/tmos/mpris /run/tmos/clipboard /run/tmos/workspace
  chmod 0700 "$SESSION_RD"
  rm -f "$LOGOUT_FILE"
  export XDG_RUNTIME_DIR="$SESSION_RD"
  export TD_LOGOUT_FILE="$LOGOUT_FILE"
  # The image has one system-scope dbus-broker (socket-activated by
  # dbus.socket); session services use it because there is no per-user
  # systemd instance yet.
  export DBUS_SESSION_BUS_ADDRESS="unix:path=/run/dbus/system_bus_socket"
  export DBUS_SYSTEM_BUS_ADDRESS="unix:path=/run/dbus/system_bus_socket"
  echo "td-desktop-login: login ok, starting desktop session"
  export XDG_SESSION_TYPE=wayland
  if [[ -x /opt/tmos/bin/td-login ]]; then
    /opt/tmos/bin/td-login --service tmos-session --user "${TD_LOGIN_USER:-root}" \
      --tty /dev/tty1 --env-out /run/tmos/session-env -- \
      td-session --desktop --logout-file "$LOGOUT_FILE" &
  else
    td-session --desktop --logout-file "$LOGOUT_FILE" &
  fi
  spid=$!
  wait "$spid"
  src=$?
  spid=''
  rm -f "$LOGOUT_FILE"
  if [ "$src" -ne 0 ]; then
    echo "td-desktop-login: session exited rc=$src"
    exit "$src"
  fi
  echo "td-desktop-login: logout -> returning to greeter"
done