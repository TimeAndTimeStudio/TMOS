# QEMU install + installed-system evidence — 2026-12-18

First round where the official installer reached **Installation complete** and the
installed system was booted and exercised.

- Host: Fedora 44, QEMU/KVM, 12 vCPU · target Fedora 45 · mirror lock `freedif`
- Test image: serial-console variant (`TT_SERIAL_CONSOLE=1`), r75
  - sha256 `1ba3ec4761791217289d8de064cbced2230a8a3f4f9a03983a9b64bd60c03e8f`
  - 2.31 GB

## Install (official harness)

```
node tests/qemu/installation-smoke.cjs --profile desktop --gpu amd \
  --reuse-image --test-image TMOS-data/output/TMOS/usb/tmos-1.0.0-x86_64.img \
  --keep-disk --install-timeout-minutes 45
→ install rc=0
UEFI QEMU desktop installation completed; Enter requested reboot.
```

All stages DONE in the TUI: graphics check, Fedora repositories, partitioning,
formatting, base system, Plymouth, initial user, graphics/media stack,
TD desktop, SSH check, firmware, Wi-Fi policy, system configuration,
first-boot diagnostics, boot target, initramfs/UEFI, installation complete.

Installer fixes required to get here (all committed):
missing partition/format/base/user body, TD payload packaging, steam bundles,
offline-only dnf (metalink + vendor repos disabled, excludepkgs), firmware
packages, kernel list/Plymouth theme, `/etc/default/grub` fallback,
`desktop_install_started`, hostname/machine-id, `/etc/fstab`.

## Installed system

```
node tests/qemu/installed-system-smoke.cjs → rc=0
```

- hostname `tttest`; systemd reports sessions; `systemd-logind` healthy
- TD stack running: `td-compositor`, `td-session`, `td-shell`, app servers
  `td-tmc tmf tmg tmgit tml tms tmsystem tmt tmv trayd`
- listening: 8251–8258 + 8650
- `/api/health` on all nine: `200` with `{"ok":true,…}`
- `tmos-first-boot-test` skipped by its condition (not failed)

## Steam (installed system)

```
-rwxr-xr-x /opt/tmos/steam/bin/Xwayland
lrwxrwxrwx /opt/tmos/steam32-gl/lib/libGLX_mesa.so.0
-rwxr-xr-x /usr/bin/steam
package xorg-x11-server-Xwayland is not installed
package mesa-dri-drivers.i686 is not installed
```

- The Steam launcher, 32-bit GL bundle and bundled Xwayland exist under
  `/opt/tmos`; the wrapper exports the bundle paths only.
- A runtime `ldd` on the bundled Xwayland still reported `libGL.so.1` missing
  (libglvnd was resolved from the build host, not copied). Fixed by copying
  every resolvable 64-bit library into `steam/lib64`; the release image below
  is built with that fix.

## Known non-TD failures in QEMU

- `auditd`/`audit-rules` and `chronyd` still fail at boot inside QEMU
  (audit daemon exits; no NTP reachability). They are not part of the TD
  desktop path and are documented, not hidden.

## Final release image

- Built without `TT_SERIAL_CONSOLE` (installer on tty1), same code as r75 plus
  the Xwayland libGL fix.
- Build: `build.sh` exit 0, 21/21, 1002 s
  (log `TMOS-data/log/TMOS/build/20261218-224616-227893/output.log`).
- sha256 `8ce1b58ced7298c98b82578748d2f07a7ea96e359b5abfc3cab0f93106945446`
- Static check of the shipped bundle:
  ```
  tar -tzf repo/install/steam-xwayland.tar.gz | grep steam/lib64/libGL
  → steam/lib64/libGL.so.1   (60 entries total)
  ```
  so the installed Steam wrapper's Xwayland resolves every library from
  `/opt/tmos/steam/lib64`.

## Not run

- Hardware acceptance (AMD RX 6600 / Intel N100): **NOT RUN** (needs the
  physical machines; QEMU has no AMD GPU).