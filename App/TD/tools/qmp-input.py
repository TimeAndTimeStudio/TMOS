#!/usr/bin/env python3
# Owner: Time And Time Studio
# qmp-input.py — inject real user input into a running QEMU through QMP.
#
# The desktop image reads /dev/input (virtio-keyboard-pci / virtio-tablet-pci),
# so this is genuine seat input from the VM's point of view, not a server-side
# injector hook.  Used by qemu-m8-desktop.sh.
#
# Usage: qmp-input.py <qmp-socket> [x y]
#        qmp-input.py <qmp-socket> --login
#   x y       absolute pointer position in the guest's 1280x800 screen
#             (default: the shell's Overview dot at 16,12)
#   --login   type the demo account "td" + Return at the greeter (the gate uses
#             this to prove boot -> greeter -> login -> shell).
#   --logout  press Super+Shift+Q: the shell asks the session to stop and the
#             login wrapper returns to the greeter (M6 logout round-trip).
#   --shortcuts  Super tap (Overview) -> Escape -> Super+A (Control Center):
#             proves the configured shortcut table is dispatched.
#   --tray       click the first tray tile on the top bar (x=990).
#   --portal-dialog  press Return: accept the first row of the FileChooser dialog.
#   --media      volume up twice + mute (OSD + mixer model).
#   --clipboard  Super+V then Return (clipboard history selection).
#   --polkit     type "secret" + Return into the authentication prompt.
#   --workspace  press Super+PgDn (workspace switch).
#   --mpris      click the panel media area (play/pause).
#   --tray-menu     right click the tray tile, then click CLOSE in its menu.
#   --settings   open the Overview, search "set", launch td-settings --ui and
#             press Space: the focused Settings window must persist row 0.
import json
import socket
import sys
import time


def connect(path):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(path)
    f = s.makefile("rwb", buffering=0)
    f.readline()  # QMP greeting

    def cmd(obj):
        f.write((json.dumps(obj) + "\n").encode())
        while True:
            line = f.readline()
            if not line:
                raise RuntimeError("QMP closed the connection")
            try:
                return json.loads(line)
            except json.JSONDecodeError:
                continue

    cmd({"execute": "qmp_capabilities"})
    return cmd


def send(cmd, events):
    reply = cmd({"execute": "input-send-event",
                 "arguments": {"events": events}})
    if isinstance(reply, dict) and "error" in reply:
        print("qmp-input: input-send-event rejected: %s" % reply["error"],
              file=sys.stderr)
        return False
    return True


def abs_axis(cmd, axis, pixel, extent):
    value = int(round(pixel * 32767.0 / max(extent - 1, 1)))
    return send(cmd, [{"type": "abs",
                       "data": {"axis": axis, "value": value}}])


def key(cmd, qcode):
    return send(cmd, [
        {"type": "key",
         "data": {"down": True, "key": {"type": "qcode", "data": qcode}}},
        {"type": "key",
         "data": {"down": False, "key": {"type": "qcode", "data": qcode}}}])


def shortcuts(cmd):
    ok = key(cmd, "esc")             # start from a closed overlay
    time.sleep(0.4)
    ok = key(cmd, "meta_l") and ok   # tap: Overview on release
    time.sleep(0.9)
    ok = key(cmd, "esc") and ok      # close Overview
    time.sleep(0.4)
    ok = send(cmd, [
        {"type": "key",
         "data": {"down": True, "key": {"type": "qcode", "data": "meta_l"}}},
        {"type": "key",
         "data": {"down": True, "key": {"type": "qcode", "data": "a"}}},
        {"type": "key",
         "data": {"down": False, "key": {"type": "qcode", "data": "a"}}},
        {"type": "key",
         "data": {"down": False, "key": {"type": "qcode", "data": "meta_l"}}}]) and ok
    if not ok:
        print("qmp-input: shortcut keys were rejected", file=sys.stderr)
        sys.exit(1)
    print("qmp-input: sent Super tap + Super+A")


def overview_click(cmd):
    # Super tap is deterministic: the shell opens the Overview on release.
    ok = key(cmd, "meta_l")
    if not ok:
        sys.exit(1)
    print("qmp-input: super tap opened the Overview")


def overview_search(cmd):
    # Self-contained: close anything, open the Overview with a Super tap, then
    # type.  Separate QMP processes could interleave with later phases.
    ok = key(cmd, "esc")
    time.sleep(0.4)
    ok = key(cmd, "meta_l") and ok
    time.sleep(1.5)
    ok = key(cmd, "g") and ok
    time.sleep(0.4)
    ok = key(cmd, "ret") and ok
    time.sleep(0.6)
    # Pointer traffic on the wallpaper after the launch: proves motion+button
    # without touching the Overview state.
    ok = abs_axis(cmd, "x", 600, 1280) and ok
    ok = abs_axis(cmd, "y", 760, 800) and ok
    time.sleep(0.2)
    ok = send(cmd, [{"type": "btn",
                     "data": {"down": True, "button": "left"}},
                    {"type": "btn",
                     "data": {"down": False, "button": "left"}}]) and ok
    if not ok:
        sys.exit(1)
    print("qmp-input: opened Overview, typed g + Return")


def tray_click(cmd):
    ok = abs_axis(cmd, "x", 990, 1280)
    ok = abs_axis(cmd, "y", 12, 800) and ok
    time.sleep(0.3)
    ok = send(cmd, [{"type": "btn",
                     "data": {"down": True, "button": "left"}},
                    {"type": "btn",
                     "data": {"down": False, "button": "left"}}]) and ok
    if not ok:
        sys.exit(1)
    print("qmp-input: clicked the tray tile")


def workspace_key(cmd):
    ok = send(cmd, [
        {"type": "key",
         "data": {"down": True, "key": {"type": "qcode", "data": "meta_l"}}},
        {"type": "key",
         "data": {"down": True, "key": {"type": "qcode", "data": "pgdn"}}},
        {"type": "key",
         "data": {"down": False, "key": {"type": "qcode", "data": "pgdn"}}},
        {"type": "key",
         "data": {"down": False, "key": {"type": "qcode", "data": "meta_l"}}}])
    if not ok:
        sys.exit(1)
    print("qmp-input: pressed Super+PgDn")


def polkit(cmd):
    ok = True
    for qcode in ("s", "e", "c", "r", "e", "t"):
        ok = key(cmd, qcode) and ok
        time.sleep(0.12)
    ok = key(cmd, "ret") and ok
    if not ok:
        sys.exit(1)
    print("qmp-input: typed the polkit password")


def clipboard(cmd):
    ok = send(cmd, [
        {"type": "key",
         "data": {"down": True, "key": {"type": "qcode", "data": "meta_l"}}},
        {"type": "key",
         "data": {"down": True, "key": {"type": "qcode", "data": "v"}}},
        {"type": "key",
         "data": {"down": False, "key": {"type": "qcode", "data": "v"}}},
        {"type": "key",
         "data": {"down": False, "key": {"type": "qcode", "data": "meta_l"}}}])
    time.sleep(0.8)
    ok = key(cmd, "ret") and ok
    if not ok:
        sys.exit(1)
    print("qmp-input: opened clipboard history and selected row 0")


def mpris_click(cmd):
    ok = abs_axis(cmd, "x", 840, 1280)
    ok = abs_axis(cmd, "y", 12, 800) and ok
    time.sleep(0.3)
    ok = send(cmd, [{"type": "btn",
                     "data": {"down": True, "button": "left"}},
                    {"type": "btn",
                     "data": {"down": False, "button": "left"}}]) and ok
    if not ok:
        sys.exit(1)
    print("qmp-input: clicked the MPRIS panel area")


def media(cmd):
    ok = True
    for qcode in ("volumeup", "volumeup", "audiomute"):
        ok = key(cmd, qcode) and ok
        time.sleep(0.3)
    if not ok:
        sys.exit(1)
    print("qmp-input: sent volume up x2 + mute")


def portal_filter(cmd):
    if not key(cmd, "ret"):
        sys.exit(1)
    print("qmp-input: accepted the filtered FileChooser row")


def portal_dir(cmd):
    # row1 of the dialog is the "sub" directory, then row1 is nested.txt.
    ok = send(cmd, [
        {"type": "abs", "data": {"axis": "x", "value": 12800}},
        {"type": "abs", "data": {"axis": "y", "value": 13117}}])
    time.sleep(0.3)
    ok = send(cmd, [{"type": "btn",
                     "data": {"down": True, "button": "left"}},
                    {"type": "btn",
                     "data": {"down": False, "button": "left"}}]) and ok
    time.sleep(0.8)
    ok = key(cmd, "down") and ok     # select nested.txt (row 1)
    time.sleep(0.3)
    ok = key(cmd, "ret") and ok      # open it
    if not ok:
        sys.exit(1)
    print("qmp-input: entered sub/ and selected nested.txt")


def tray_menu(cmd):
    ok = send(cmd, [
        {"type": "abs", "data": {"axis": "x", "value": 25362}},
        {"type": "abs", "data": {"axis": "y", "value": 492}}])
    time.sleep(0.3)
    ok = send(cmd, [{"type": "btn",
                     "data": {"down": True, "button": "right"}},
                    {"type": "btn",
                     "data": {"down": False, "button": "right"}}]) and ok
    time.sleep(0.7)
    # Menu at x 780..940, y 28..76 with a single CLOSE row.
    ok = send(cmd, [
        {"type": "abs", "data": {"axis": "x", "value": 22000}},
        {"type": "abs", "data": {"axis": "y", "value": 2200}}]) and ok
    time.sleep(0.2)
    ok = send(cmd, [{"type": "btn",
                     "data": {"down": True, "button": "left"}},
                    {"type": "btn",
                     "data": {"down": False, "button": "left"}}]) and ok
    if not ok:
        sys.exit(1)
    print("qmp-input: opened the tray menu and clicked CLOSE")


def portal_dialog(cmd):
    if not key(cmd, "ret"):
        sys.exit(1)
    print("qmp-input: accepted the FileChooser row")


def portal_multi(cmd):
    ok = key(cmd, "spc")             # mark row 0
    time.sleep(0.3)
    ok = key(cmd, "down") and ok
    time.sleep(0.3)
    ok = key(cmd, "spc") and ok      # mark row 1
    time.sleep(0.3)
    ok = key(cmd, "ret") and ok      # confirm both
    if not ok:
        sys.exit(1)
    print("qmp-input: selected two FileChooser rows")


def settings_open(cmd):
    ok = send(cmd, [
        {"type": "key",
         "data": {"down": True, "key": {"type": "qcode", "data": "meta_l"}}},
        {"type": "key",
         "data": {"down": True, "key": {"type": "qcode", "data": "s"}}},
        {"type": "key",
         "data": {"down": False, "key": {"type": "qcode", "data": "s"}}},
        {"type": "key",
         "data": {"down": False, "key": {"type": "qcode", "data": "meta_l"}}}])
    if not ok:
        sys.exit(1)
    print("qmp-input: sent Super+S (Settings)")


def settings_type(cmd):
    time.sleep(0.8)                  # layer mapped before keys
    ok = True
    for qcode in ("s", "e", "t"):
        ok = key(cmd, qcode) and ok
        time.sleep(0.15)
    time.sleep(0.4)
    ok = key(cmd, "ret") and ok
    if not ok:
        sys.exit(1)
    print("qmp-input: searched and launched Settings")


def settings_toggle(cmd):
    ok = key(cmd, "spc")             # row 0 = Animations
    time.sleep(0.5)
    ok = key(cmd, "esc") and ok      # close the Settings window
    if not ok:
        sys.exit(1)
    print("qmp-input: toggled Animations and closed Settings")


def logout(cmd):
    ok = send(cmd, [
        {"type": "key",
         "data": {"down": True, "key": {"type": "qcode", "data": "meta_l"}}},
        {"type": "key",
         "data": {"down": True, "key": {"type": "qcode", "data": "shift"}}},
        {"type": "key",
         "data": {"down": True, "key": {"type": "qcode", "data": "q"}}},
        {"type": "key",
         "data": {"down": False, "key": {"type": "qcode", "data": "q"}}},
        {"type": "key",
         "data": {"down": False, "key": {"type": "qcode", "data": "shift"}}},
        {"type": "key",
         "data": {"down": False, "key": {"type": "qcode", "data": "meta_l"}}}])
    if not ok:
        print("qmp-input: logout key was rejected", file=sys.stderr)
        sys.exit(1)
    print("qmp-input: sent Super+Shift+Q (logout)")


def login(cmd):
    ok = True
    for qcode in ("t", "d", "ret"):
        ok = key(cmd, qcode) and ok
        time.sleep(0.25)
    if not ok:
        print("qmp-input: login key was rejected", file=sys.stderr)
        sys.exit(1)
    print("qmp-input: typed demo password + Return")


def main():
    path = sys.argv[1]
    if len(sys.argv) > 2 and sys.argv[2] == "--login":
        login(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--workspace":
        workspace_key(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--polkit":
        polkit(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--clipboard":
        clipboard(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--mpris":
        mpris_click(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--media":
        media(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--portal-filter":
        portal_filter(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--portal-dir":
        portal_dir(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--tray-menu":
        tray_menu(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--portal-multi":
        portal_multi(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--portal-dialog":
        portal_dialog(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--tray":
        tray_click(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--overview":
        overview_click(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--search":
        overview_search(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--settings-open":
        settings_open(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--settings-type":
        settings_type(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--settings-toggle":
        settings_toggle(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--shortcuts":
        shortcuts(connect(path))
        return
    if len(sys.argv) > 2 and sys.argv[2] == "--logout":
        logout(connect(path))
        return
    x = int(sys.argv[2]) if len(sys.argv) > 2 else 16
    y = int(sys.argv[3]) if len(sys.argv) > 3 else 12
    cmd = connect(path)
    ok = True
    # Absolute pointer move (virtio-tablet reports EV_ABS).
    ok = abs_axis(cmd, "x", x, 1280) and ok
    ok = abs_axis(cmd, "y", y, 800) and ok
    time.sleep(0.3)
    # Left click: BTN_LEFT = 0x110.
    ok = send(cmd, [{"type": "btn",
                     "data": {"down": True, "button": "left"}},
                    {"type": "btn",
                     "data": {"down": False, "button": "left"}}]) and ok
    time.sleep(1.5)
    # A real key press: KEY_G = 34 narrows the seed app grid ("TM*") to TMGIT;
    # Return then launches it.  Both prove the seat key path reached the shell,
    # not only the compositor.
    ok = send(cmd, [{"type": "key",
                     "data": {"down": True,
                              "key": {"type": "qcode", "data": "g"}}},
                    {"type": "key",
                     "data": {"down": False,
                              "key": {"type": "qcode", "data": "g"}}}]) and ok
    time.sleep(0.3)
    ok = send(cmd, [{"type": "key",
                     "data": {"down": True,
                              "key": {"type": "qcode", "data": "ret"}}},
                    {"type": "key",
                     "data": {"down": False,
                              "key": {"type": "qcode", "data": "ret"}}}]) and ok
    if not ok:
        print("qmp-input: at least one event was rejected", file=sys.stderr)
        sys.exit(1)
    print("qmp-input: sent abs(%d,%d) click + key g + Return" % (x, y))


if __name__ == "__main__":
    main()