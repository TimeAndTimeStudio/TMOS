# Build-step risk register (USB pipeline)

Fixes applied while bringing `./build.sh` (Fedora 45, no bypass) to green.

| Step | Symptom | Root cause | Fix |
|---|---|---|---|
| 7/21 preflight | 20 failing checks | tests still targeted the removed GNOME profile/extension | retargeted/deleted (see PREFLIGHT-AUDIT.md) |
| 18/21 | `FEDORA_GNOME_COMPS: unbound variable` | guard referenced a file no longer produced | removed the condition |
| 18/21 | `install: cannot create ... repo/install/plymouth-script.so` | `mkdir -p repo/install` ran after the install | moved/added mkdir before staging |
| 18/21 | offline manifest needs `steam-launcher.tar.gz` | no producer exists; file was a stale artifact | manifest accepts a missing archive (`steamLauncher: null`) |
| 19/21 | GNOME media checks fail | legacy `gnome.sh` payload absent | verify-usb self-skips GNOME-only checks when `$work/gnome.sh` is missing |

Pre-checked for later steps:

- `usb-image.cjs` uses only `parted`, `mmd`, `mcopy` (present in the guest tool check at `build-usb.sh:115`).
- `mksquashfs` ships in `TMOS-data/tools/squashfs-tools` (present).
- `repo/fedora-rpms` and its repodata come from `collect-rpms.sh` (createrepo_c in the tool check).
- verify-usb's remaining `repo/gnome/...` reads are all after the GNOME guard (lines 599+).
- Plymouth plugin artifact is produced by step 15; build-usb now stages it correctly.

Known long steps (expected, not hangs):

- 4/21 guest `dnf upgrade` (174 pkgs) and Mesa/FFmpeg builds — progress only advances per sub-step.
- 13/21 RPM resolve downloads the full manifest (~608 RPMs, multilib) at mirror speed.
