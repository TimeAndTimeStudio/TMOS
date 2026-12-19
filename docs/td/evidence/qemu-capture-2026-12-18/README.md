# QEMU install + TD desktop capture — 2026-12-19

Screenshots of the real installer UI and the installed TD desktop, taken from
the QEMU VGA console (`screendump`) on the r80 release image.

- Image: `TMOS-data/output/TMOS/usb/tmos-1.0.0-x86_64.img`
  - sha256 `c8f41984fa2cec2255286d325b08692846d4353764bdb944488072b645de6015`
  - built without `TT_SERIAL_CONSOLE` (installer on tty1)
- Install target: TD Desktop, VM graphics, user `tttest`, hostname `tttest`
- Installer reached `Installation complete. Remove USB, then press Enter to reboot`

## Files

Wizard screens (each prompt before the answer was accepted):

| File | Step |
|---|---|
| `install-00-boot.png` | boot / installer start |
| `install-01-disk.png` | disk list and `Disk number` |
| `install-02-disk-confirm.png` | disk confirmation |
| `install-03-profile.png` | installation type |
| `install-04-profile-confirm.png` | TD Desktop confirmation |
| `install-05-graphics.png` | graphics target |
| `install-06-name.png` | graphics confirmation |
| `install-07-name.png` | display-name prompt |
| `install-08-name-confirm.png` | name confirmation |
| `install-09-username.png` | username prompt |
| `install-10-username-confirm.png` | username confirmation |
| `install-11-hostname.png` | hostname prompt |
| `install-12-hostname-confirm.png` | hostname confirmation |
| `install-13-password.png` | password prompt |
| `install-14-password-confirm.png` | confirm-password prompt |
| `install-15-review.png` | password confirmation |
| `install-16-review.png` | final review (`[Y] install`) |
| `install-stage-01..06.png` | installation progress |
| `install-99-complete.png` | installation complete |

Installed system:

| File | Content |
|---|---|
| `boot-01.png` | boot to login |
| `boot-td-desktop-01.png` | TD desktop (panel + wallpaper) |
| `boot-td-desktop-02-overview.png` | Super-key app overview (Steam card) |
| `boot-td-desktop-03-search.png` | app search filtered to TMC |
| `boot-td-desktop-04-tmc.png` | same grid after Enter |

`install-progress.txt` contains the OCR text used to detect each progress
screen.

## Why the first files did not open

Early captures were written by QEMU as **PPM** (`P6` binary Netpbm) while
carrying a `.png` extension, so image viewers rejected them. They are now
converted to real PNG (`file` reports `PNG image data, 1280 x 800`). All files
in this directory are valid PNG.

## TD desktop notes (QEMU/VM target)

The desktop session starts, but on this QEMU build the kernel boots on
`simpledrm`; `bochs` (the QEMU std-VGA KMS driver) is not autoloaded, so the
compositor reports:

```
td-compositor: scanout found no drivable output (rc=-3)
auto: no drivable DRM output, serving headless
```

Loading the module and restarting the session brings the real scanout up:

```
modprobe bochs
systemctl restart td-session
scanout: 1280x800 on Virtual-1 (75 Hz)
scanout: first page flip on Virtual-1 1280x800
```

That is how the desktop screenshots above were taken. The first boot still
raced the DRM connector: `td-session` started while `/dev/dri/card0` existed but
no connector was `connected`, so the compositor went headless and the VT login
stayed visible. `systemctl restart td-session` then brought the desktop up.
The installer now installs `tmos-vm-gpu.service`, which loads `bochs` and waits
for a `connected` connector before `td-session` starts.

## Services (installed system, this run)

- `systemd-logind.service`: active
- `chronyd.service`: active (the installer now creates `/var/lib/chrony`)
- `auditd.service`: still fails under systemd in QEMU with
  `Unsafe audit log directory for /var/log/audit/audit.log (Operation not permitted)`
  even though `/var/log/audit` is `0700 root:root` with
  `systemd_u:object_r:auditd_log_t:s0`. Running `sudo auditd -f` by hand
  succeeds, so this is an open service-start issue.
- TD stack: compositor + shell + panel were running; the panel clock was
  visible in `boot-td-desktop-01.png`.

## Not run

- Hardware acceptance (AMD RX 6600 / Intel N100): **NOT RUN**.

## r84 verification (2026-12-19)

- `installation-smoke --profile desktop --gpu vm` → `rc=0`
- `installed-system-smoke` → `rc=0` (`TMG-REMOVED`, `8251 200`, `8650 200`,
  no system XWayland/i686 Mesa)
- The desktop now starts on the first boot without a manual restart: the
  `tmos-vm-gpu.service` waits for a connected DRM connector before
  `td-session`.
- Overview shows the installed app bundles (TMB, TMC, TMF, TML, TMS, TMT, TMV)
  plus STEAM: `final-overview.png`
- The calendar popover and its drawing code are gone; the clock is
  display-only.
- `audit-rules`/`auditd` still fail in QEMU; `chronyd` is active.
