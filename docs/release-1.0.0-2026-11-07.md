# TMOS 1.0.0 release build — 2026-11-07

## Built artifacts

- USB image: `TMOS-data/output/TMOS/usb/tmos-1.0.0-x86_64.img`
- Size: 1,506,803,712 bytes.
- SHA-256: `6ddcf7948edc2f92cf8a62a475e639039b7092332025a6f9f057f1ff6c7ab765`
- UEFI GPT/FAT32 image; Fedora 44, online-only installer.
- TMB rebuilt/packaged; TMF updated/packaged; TMS native Chromium shell compiled, linked and packaged. The image assembler refreshed the TMS archive again with current scrcpy/media payloads.
- No installed app was replaced, no physical USB disk was written.

## Verification actually run

- Project Node regressions: 36 passed, zero failed/skipped.
- TMF/TMS Node regressions: 256 passed, zero failed/skipped.
- `make -C installer test`: passed.
- Native fixtures: 13 KMS/media/package fixtures plus the bounded geometry title-parser fixture passed. These use mocked GPU/session interfaces, not AMD pixel capture.
- Bash syntax checks passed for source scripts; native Chromium TMS compilation/link and the packaged bridge version guard passed.
- The complete USB verifier passed on the newly built image: boot files/signatures, initramfs, firmware/driver allowlists, RPM contents/checksums, broker sandbox, installer workflow, app bundles, live-root contents and final SHA-256.
- Original full-build log: `TMOS-data/log/TMOS/build/20261107-094236-108052/`. This run produced the image but ended with a verifier progress-accounting error. Its failure metadata is deliberately retained.
- Final successful standalone verifier: `TMOS-data/log/TMOS/verify-usb/20261107-095031-139030/` (exit 0). Progress totals were corrected to the actual 15 boot and 49 RPM checks; the broker guard now matches `DeviceAllow=char-drm rw` and additionally requires closed device policy and visible DRM devices. No content checks were skipped.
- New verifier mutation regression rejects missing broker capabilities/hardening and the obsolete device glob.

## Build fixes included

- CLI batch runs with redirected streams no longer wait for Enter merely because a controlling terminal exists; normal interactive close prompts remain.
- TMS setup patches the browser visibility list specifically, rather than treating a repeated GN dependency elsewhere as an ambiguous anchor.
- TMS uses Chromium's public media dependency. Geometry titles use bounded integer parsing, and native IPC uses checked Chromium spans. Managed single-instance/main-window cleanup remains enabled in the staged app.
- The copied TMF portal helper uses the exported source root during bundle update.

## Backup layout

Requested destination: `/home/timeandtime/Mounts/TMOS/Backup5/1.0.0/`.

- `TMOS/`: project source, including this report and handoff documents.
- `TMOS-data/output/apps/`: existing app bundles and archives, including the newly built apps.
- `TMOS-data/output/TMOS/usb/`: this image and a portable relative-path checksum file.
- `TMOS-data/output/TMOS/packages/`: release RPM payloads.
- `TMOS-data/sdk/`: matching FFmpeg SDK for native media packaging.
- `TMOS-data/log/`: build/verification logs; release test evidence is under `log/TMOS/release/20261107/`.
- `BACKUP-VERIFICATION.json`: source/backup content and image verification result, generated after copying.

Chromium checkout, compiler caches and temporary image staging trees are not part of the source backup. Build scripts can fetch/rebuild those inputs. Source and `TMOS-data` remain siblings so the default relative data-root layout is preserved.

## Not tested

No claim of AMD/Wayland pixel correctness, native preview/editor interaction, VAAPI/RTMP/A/V acceptance, 60 FPS, physical-machine boot or a VM installation is made. The image passed the complete static/content verifier; the remaining real-hardware TMS checklist is in `work.md` and `HANDOFF.md`.
