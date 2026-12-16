# TD Phase M8 — Remove GNOME & build image

สถานะ: เริ่มแล้ว (2026-12-14) — bootable root image + systemd PID 1 + in-system
check service ผ่านใน QEMU; ยังไม่ถอด GNOME/nodejs ออกจาก image หลัก;
2026-12-15 เพิ่ม compose pin verifier (`versions.json` ↔ module.conf ↔ artifact)
ใน `tools/check-deps.sh` (รันทุก `make verify`); 2026-12-15 compose rootfs
จาก payload ที่ pin ไว้ + boot gate ผ่านครบ (48 checks + negative control);
2026-12-15 GNOME/nodejs removal: `desktop-profile.txt` + `desktop.sh` +
`tmos-verify-desktop` + `check-desktop-clean.sh` (selftest ใน `make verify`,
tree check ตอน compose, boot check `no-desktop-leftovers`);
2026-12-15 desktop-profile เข้า offline resolver + preflight regression
(`tests/test-install-desktop-profile.sh`);
**2026-12-15 full Fedora 44 image ที่ไม่มี GNOME/nodejs บูตเข้า TD desktop
ใน QEMU ผ่าน 27 checks** — compose rootless จาก RPM closure (147 packages)
ด้วย `tools/td-full-rootfs.sh` + `tools/rpm-extract.py`, systemd →
`td-session.service` → compositor (KMS 1280x800@75) + panel + evdev + QMP input
(`make td-full-desktop`, negative control ผ่าน); **การ build release USB/
installer ยังบล็อกที่ sudo (ต้องรหัส)**
อ้างอิง: แผนหลักข้อ 2 (G1–G12) + ข้อ 10 · [README เฟส](README.md) · ต่อจาก [M7](M7-portal-tray-audio.md)

## เป้าหมาย (Goal)

ถอด GNOME ทั้งชุด ตัด nodejs/pipewire/steam/X11 และให้ image ประกอบจาก TD (compose จาก `versions.json`) แล้วติดตั้ง/boot ได้

## ขอบเขต (In scope)

- ลบ/แทน **G1–G12**: `gnome.sh` → `desktop.sh`, `gnome-profile.txt` → `desktop-profile.txt`
- ลบ `Extension/`, แยกส่วนที่ยังใช้จาก `runtime/config/gnome/`
- `tt-install-target`: gdm → TD, ตัด nodejs
- `first-boot-test`: เช็ค TD แทน GNOME
- `tmos-*-server.service` (node) → service ของ TD (หลัง M0.5)
- ตัด `nodejs`, `pipewire`, `steam`, GTK/dconf, X11/xkb
- compose image จาก `versions.json` + verifier
- อัปเดต `docs/*` (README index, memory, gnome-overlays → td-overlays)

## ไม่รวม (Out of scope)

- hardening/acceptance เต็ม (M9)

## สิ่งที่ต้องมีก่อน (Prerequisites)

- M7 ผ่าน
- **M0.5 (ย้ายแอปเป็น C) เสร็จ** — ถ้ายังไม่เสร็จ nodejs ตัดไม่ได้

## งาน (Tasks)

- [ ] `desktop.sh` (ติดตั้งเฉพาะที่ TD ต้องใช้) + `desktop-profile.txt`
- [ ] ลบ GNOME RPM roots + ตรวจไม่มี `gdm/gnome-shell/mutter/gsd/gnome-session/gnome-control-center/xdg-desktop-portal-gnome` เหลือ
- [ ] แทน display-manager ด้วย TD (จาก M6)
- [ ] ลบ nodejs + service node ทั้งหมด
- [ ] ตัด pipewire/steam/X11 (ตรวจ app ไม่พึ่ง)
- [ ] first-boot checks ของ TD
- [ ] verifier + manifest + compose จาก `versions.json`
- [ ] อัปเดตเอกสาร

## ผลส่งมอบ (Deliverables)

- image TD ที่ไม่มี GNOME
- `desktop.sh` + `desktop-profile.txt` + verifier ที่ผ่าน

## เกณฑ์ผ่าน (Definition of Done)

- [ ] build image สำเร็จ + verify ผ่าน
- [ ] ไม่มี GNOME/GDM/dconf/nodejs/GTK/X11/pipewire/steam เหลือใน image
- [ ] first-boot ของ TD ผ่าน (greeter → login → shell)
- [ ] แอป TM* + TMB เปิดได้
- [ ] TMB เล่น **DRM content (Widevine/EME)** ได้ + H.264/AAC (per DRM1)
- [ ] TMS DRM/KMS broker ยังทำงาน

## การทดสอบ/หลักฐาน (Tests & evidence)

- image verifier + first-boot test log
- สแกน RPM `rpm -qa` ยืนยันไม่มีแพ็กเกจต้องห้าม
- QEMU install/boot ครบวง

### Boot path ที่ทำเสร็จแล้ว (2026-12-14)

ยังไม่ใช่ image สุดท้ายจาก `versions.json` แต่เป็น **ระบบที่ติดตั้งแล้วและ boot
จริง** — ไม่ใช่ initramfs + `rdinit` และไม่ใช่ chroot:

- `tools/m8-rootfs.sh` — ประกอบ root tree แบบไม่ต้อง root: payload
  (`/opt/tmos/bin`, `/opt/tmos/lib` = 9 แอป + `td-shell`), `/sbin/init` →
  systemd 259 จริง, bash + tools, `/etc/{fstab,hostname,os-release,machine-id,
  passwd,group}`, unit graph ขั้นต่ำ (`local-fs/sysinit/basic/multi-user`) และ
  `tmos-m8.target` + `tmos-test.service`
- `tools/m8-image.sh` — `mke2fs -d` สร้าง ext4 image (label `TMOS-M8`,
  256 MiB) + `fsck.ext4 -fn` ตรวจก่อนบูต
- `tools/qemu-m8-boot.sh` — บูต `-kernel /boot/vmlinuz-$(uname -r)` กับ
  `root=/dev/vda` (ไม่มี initramfs จึงใช้ device ตรง) `systemd.unit=tmos-m8.target`
- `tools/m8-boot-test.sh` + `make m8-boot` — รันจริงแล้วตามด้วย **negative
  control** (สคริปต์ที่ fail โดยตั้งใจต้องได้ `[m8] RESULT FAIL`) เพื่อพิสูจน์ว่า
  harness ไม่ผ่านเพราะไม่มีอะไรรัน

สิ่งที่ระบบที่ boot ขึ้นมายืนยันเอง (20 checks, `[m8] RESULT PASS`):
PID 1 = systemd, `/proc/1/comm`, root mount/ext4, `os-release`,
`systemctl is-system-running` ≠ offline, target 4 ตัว active,
payload 10 แอป + `libtd-core.so.1` โหลดจาก `/opt/tmos`, TMF list, TMT VT,
TMG `<tme> build`, TMC `/api/health` และ TMGit embedded UI (`/` +
`/assets/app.css`) ผ่าน loopback ที่เปิดจากในระบบ

## `services=` → units ที่รันจริง

`services=` ใน `module.conf` เคยเป็นแค่เอกสาร ตอนนี้มันชื่อไฟล์ unit ที่ถูก
ship, ติดตั้งลง image, เปิดโดย PID 1 และถูกตรวจ **ในระบบที่บูตขึ้นมาแล้ว**

- `tools/module-unit.sh` เป็นที่เดียวที่ map `services=` →
  `<module>/systemd/<unit>` → `$DESTDIR/usr/lib/systemd/system`; ประกาศแล้วไม่มี
  ไฟล์ unit คือ error ทันที
- `tools/validate-module-conf.sh` ตรวจเรื่องเดียวกันตั้งแต่ต้นทาง: unit ที่
  ประกาศใน `services=` ต้องมีไฟล์ `systemd/<unit>` จริง และ entry ที่ไม่ใช่
  `*.service`/`*.desktop` คือ error — ตอนนี้ `validate: OK (27 modules)` และ
  ทดสอบย้อนกลับด้วยโมดูลปลอมที่ประกาศ unit ไม่มีไฟล์ ได้
  `declares tmos-fake-server.service but ... missing` + rc=1
- ข้อยกเว้นเดียวคือ desktop-session module 8 ตัว (`td-compositor`, `td-greeter`,
  `td-lock`, `td-portal`, `td-session`, `td-settingsd`, `td-shell`, `td-trayd`)
  ที่ยังไม่มี unit: `m8-rootfs.sh` ไม่ได้ติดตั้งลง image และ session ยังเป็น
  stub อยู่ การมี unit ตอนนี้คือไฟล์ที่ไม่มีใคร start — validator พิมพ์
  `validate: pending: ...` ให้เห็นทุกครั้ง ไม่ใช่กลืนหาย และรายชื่อนี้ต้องหดลง
  เมื่อ service ของ desktop แต่ละตัวเริ่มมีจริง
- unit ที่มีจริง (ทั้ง 9 app module ที่ประกาศ `services=`): `tmos-tmc-server`
  (8250), `tmos-tmgit-server` (8251), `tmos-tmt-server` (8252),
  `tmos-tmsystem-server` (8253), `tmos-tmf-server` (8254),
  `tmos-tmv-server` (8255), `tmos-tms-server` (8256), `tmos-tml-server`
  (8257), `tmos-tmg-server` (8258) — port ถัดไปคือ 8259
- ทุก server ที่ image ไม่มีเครื่องมือให้ (TMF/TMV/TMS/TML/TMG) รายงานข้อจำกัด
  ผ่าน `/api/health` เอง (`encode:false`, `download:false`, `tme:false`, ...)
  และไม่มี route ใดที่แอบ spawn process; ส่วนที่ให้บริการคือ model/argv ที่
  UI เอาไปใช้ได้จริง
- boot check ที่เพิ่ม: `enabled-tmos-*-server.service`, `svc-tmc-health`,
  `svc-tmgit-ui`, `svc-tmgit-css`, `svc-tmt-health`, `svc-tmsystem-health`,
  `svc-tmf-health`, `svc-tmf-list`, `svc-tmv-health`, `svc-tmv-limits`,
  `svc-tms-health`, `svc-tms-limits`, `svc-tms-phone`, `svc-tml-health`,
  `svc-tml-limits`, `svc-tml-memory`, `svc-tmg-health`, `svc-tmg-resolve`,
  `svc-tmg-tool`, `svc-tmgit-restart` — รวม 45 checks `[m8] RESULT PASS`
  + negative control

บั๊กสามตัวที่เจอเพราะรัน image จริง ไม่ใช่เพราะอ่านโค้ด: `.wants` link ต้องอยู่ใต้
`/etc/systemd/system/<target>.wants/`; ทุก unit ต้องมี
`Environment=LD_LIBRARY_PATH=/opt/tmos/lib` เพราะ payload ไม่มี RPATH; และ
`ReadWritePaths=` บน path ที่ยังไม่มีจะ abort namespace setup (`RuntimeDirectory=`
ต้องมาก่อน)

`td-tmf`, `td-tmv` และ `td-tms` เป็นサーバา loopback JSON (TMF ถูกจำกัดอยู่ใน
`/run/tmos/var/tmf/root` ต่อ boot; TMV ไม่มี encoder จึงรายงาน `encode:false`;
TMS ไม่มี FFmpeg/scrcpy จึงรายงาน `encode:false`/`scrcpy:false` และคืน argv ที่
"จะรัน" แทนการอ้างว่าได้เริ่มงาน)

หลักฐาน: `/tmp/td-m8-boot-gate.log`, `/tmp/td-m8-boot-gate-tmf2.log`,
`/tmp/td-m8-boot-gate-tmv.log` (`make m8-boot`), serial
`/tmp/opencode/qemu-m8/serial.log`, negative control
`/tmp/opencode/qemu-m8-negative/serial.log`

ยังค้าง (DoD ข้อที่เหลือ): ถอด GNOME/GDM/dconf/nodejs/GTK/X11/pipewire/steam,
`desktop.sh` + `desktop-profile.txt`, RPM scan, greeter→session→lock,
TMB/Widevine, และ image จาก `versions.json`

## ความเสี่ยง (Risks)

| ความเสี่ยง | บรรเทา |
|---|---|
| ถอด GNOME แล้วมี dependency แฝงพัง boot | ตรวจ dependency ก่อน, คง fallback ชั่วคราว |
| แพ็กเกจเพิ่ม/ลบขัดนโยบาย | เสนออนุมัติเป็นรายตัวก่อนทุกครั้ง |
## หลักฐานที่ทำแล้ว (Kanit font: vendored, not a Fedora package)

- Fedora ไม่มีแพ็กเกจ `kanit-fonts` (ตรวจกับ repo จริง: MISS) — TMOS ใช้ฟอนต์
  Kanit แบบ **vendored** อยู่แล้วที่
  `runtime/config/desktop/usr/share/fonts/tmos/kanit/` (Regular/Medium/SemiBold/
  Bold + OFL.txt) พร้อม `etc/fonts/conf.d/99-tmos-kanit.conf`,
  glib schema override และ `/usr/libexec/tmos-configure-kanit-fonts`
  (ตรวจ `fc-match` ว่า sans/serif/monospace/th → Kanit หรือ JetBrains Mono)
- `config/packages/desktop-profile.txt`: ไม่ pin แพ็กเกจฟอนต์ Kanit จาก Fedora
  อีกต่อไป (เพิ่ม `fontconfig` + `default-fonts-core-sans` + JetBrains Mono)
- `runtime/config/install/desktop.sh`: คัดลอก overlay ที่ vendor ไว้จาก
  ``/run/install/media/repo/desktop` (media ใหม่; media เก่าต้อง rebuild)
  แล้วรัน `tmos-configure-kanit-fonts`; ถ้า overlay หาย → ล้มการติดตั้ง
- `build/build-usb.sh`: stage overlay เดียวกันเป็น `repo/desktop` เพิ่มจาก
  `repo/gnome` (ให้ installer ฝั่ง TD ไม่ต้องอ้างโฟลเดอร์ GNOME)
- `tests/test-install-desktop-profile.sh`: เพิ่ม checks ว่า profile ไม่ pin
  Kanit จาก Fedora, desktop.sh ติดตั้ง TTF ที่ vendor ไว้ + รัน helper,
  และ build-usb stage `repo/desktop`

## หลักฐานที่ทำแล้ว (TD desktop profile packaging + build blocker)

- `config/packages/desktop-profile.txt` ถูกเพิ่มใน offline resolver
  (`build/resolve-packages.sh`) และ host preflight
  (`build/check-host.sh` ต้องมีไฟล์นี้)
- `tests/test-install-desktop-profile.sh` (ใหม่, รันใน preflight):
  ตรวจ syntax, profile ไม่มี GNOME/nodejs, GNOME profile เดิมถูก reject,
  checker selftest, `desktop.sh` enable `td-compositor` + เรียก
  `tmos-verify-desktop` + `dnf remove`, verifier ตรวจ `display-manager.service`
  และ `nodejs`, resolver/host checks รู้จัก desktop-profile
- ผล: `bash tests/test-install-desktop-profile.sh` → `ok`
  (`bash -n` ของ preflight/resolve/check-host ผ่าน)
- **BLOCKED — ยัง build main image ไม่ได้ในสภาพแวดล้อมนี้**:
  - `sudo -n true` → `sudo: a password is required` (ไม่มี passwordless sudo)
  - `mock -r fedora-45-x86_64 --init` → ขอรหัส sudo
  - `dnf --installroot=/tmp/dnfprobe … install bash` (ไม่ใช้ root) →
    `Transaction failed: Rpm transaction failed`
  → ต้องให้ผู้ใช้รัน build บนเครื่องที่มีสิทธิ์ root หรือเพิ่มสิทธิ์
  (`/etc/sudoers.d` สำหรับผู้ใช้ หรือเพิ่ม user เข้า group `mock`)

## หลักฐานที่ทำแล้ว (GNOME/nodejs removal + first-boot checks)

- `config/packages/desktop-profile.txt` (ใหม่): package roots ของ TD desktop
  เท่านั้น ไม่มี gdm/gnome-shell/mutter/gnome-session/gnome-settings-daemon/
  gnome-control-center/xdg-desktop-portal-gnome/nodejs/pipewire
- `runtime/config/install/desktop.sh` (ใหม่, แทน gnome.sh): ติดตั้ง profile,
  `dnf remove` GNOME stack + nodejs, ปิด gdm, `systemctl enable
  td-compositor.service`, ตั้ง default target เป็น multi-user, แล้วรัน
  `tmos-verify-desktop` เป็นด่านสุดท้าย (ล้มการติดตั้งถ้ายังมี leftover)
- `runtime/config/first-boot-test/usr/libexec/tmos-verify-desktop` (ใหม่):
  ตรวจ rpm packages, binaries/units (`gdm*`, `gnome-shell*`, `mutter*`,
  `node*`, …), symlink `display-manager.service` ชี้ gdm, และ
  `td-compositor.service` ต้อง enabled
- `App/TD/tools/check-desktop-clean.sh` (ใหม่): ตรวจ tree/package list
  (`--tree`, `--packages`) + `--selftest` (จับ gdm/nodejs, ไม่จับ comment)
  - เรียกจาก `tools/check-deps.sh` (selftest + desktop-profile) → part ของ
    `make verify`
  - เรียกตอน compose (`m8-rootfs.sh --tree`) และตรวจซ้ำใน boot gate
    (`[m8] PASS no-desktop-leftovers`)
- ผล: `bash tools/check-desktop-clean.sh --selftest` OK,
  `--packages desktop-profile.txt` OK, `--packages gnome-profile.txt` FAIL
  (ตามคาด), compose tree OK
- `make m8-boot`: `m8-rootfs: no GNOME/nodejs in the tree (desktop profile
  enforced)`, `[m8] PASS no-desktop-leftovers`, `[m8] RESULT PASS`
  (**48 checks**), negative control FAIL ตามออกแบบ (`m8-boot-test: PASS`)
- preflight เพิ่ม `bash -n` ให้ `runtime/config/install/*.sh`

หมายเหตุ: main image จริง (Fedora/dnf) ยังไม่ได้ build ใหม่ในรอบนี้ —
desktop.sh/profile/verifier พร้อมแล้วและถูกบังคับใน boot gate ของ TD image

## หลักฐานที่ทำแล้ว (image compose + boot gate)

- `tools/m8-rootfs.sh` ตรวจ payload กับ `versions.json` ก่อนประกอบ tree: ทุก app
  ต้องมี pin และ `--version` ของ binary ต้องตรง (`m8-rootfs: payload matches
  versions.json (11 apps)`) — binary เก่าหลุดเข้า image ไม่ได้
- แก้บั๊กใน boot check: เดิมใช้ `ls` หา socket แต่ `ls` ไม่ได้อยู่ใน image ทำให้
  `svc-compositor-socket` FAIL ตลอด; เปลี่ยนเป็น glob + `[[ -S ]]` และเพิ่ม
  `/usr/bin/ls` เข้า tool set
- ระหว่างแก้ได้ลอง `StandardOutput=append:/run/...` ใน unit — systemd เปิดไฟล์
  ก่อนสร้าง RuntimeDirectory ทำให้ unit ตาย (`Failed to set up standard output`)
  จึง revert; บทเรียน: อย่า log ลง runtime dir ของตัวเอง
- `make m8-boot` ผ่านครบ: image บูตเอง systemd เป็น PID 1, **47 checks PASS**
  (`RESULT PASS`) รวม `svc-compositor-socket`, service health/limits, restart,
  payload versions/manifest, td-shell parent; negative control FAIL ตามออกแบบ
- ยังไม่ถอด GNOME/nodejs จาก image หลัก (แยกงานถัดไป)

## หลักฐานที่ทำแล้ว (compose pins verifier)

- `tools/check-deps.sh` ตรวจ `versions.json` เพิ่ม: ทุก pin ต้องมี
  `modules/<name>/module.conf` ที่ `version` ตรงกัน และ artifact ที่ build แล้ว
  อยู่จริง (`build/<name>` สำหรับ prog, `build/lib*.so.1` สำหรับ lib) → ไม่งั้น
  `check-compose: FAILED` และ `make verify` ล้ม
- ผลจริง: `check-compose: OK (27 pinned modules match module.conf + build)` +
  `check-deps: OK (33 artifacts, allow-ABI only)`; `make verify` exit 0,
  240 tests
- ยังไม่ได้ build image ใหม่ในรอบนี้ (ต้องใช้การอนุมัติ/เวลา build เต็ม);
  boot gate เดิม (`make m8-boot`, systemd PID 1 + 9 services) ยังเป็นหลักฐาน M8
  ก่อนหน้า


## Desktop image boots the TD session in QEMU (2026-12-15)

- `M8_DESKTOP=1 tools/m8-rootfs.sh` now composes a *desktop* image on the same
  boot-verification base: td-session in the payload, Mesa lavapipe + Vulkan
  loader + ICD JSON, the host kernel's virtio-gpu/virtio-input modules
  (decompressed, dependency-ordered, insmod'd by `tmos-gpu-load.service`),
  `/dev/shm`, and `td-session.service` enabled instead of the headless
  `td-compositor.service`.  `tools/m8-image.sh` turns it into the ext4 image.
- Boot chain observed in QEMU: systemd (PID 1) → `tmos-gpu-load.service` →
  `td-session.service` → `td-compositor --serve --auto` (KMS
  `Virtual-1 1280x800@75`, lavapipe compositing, first page flip, pixel hash) +
  `td-shell --panel` (`panel up (1280x24, exclusive 24)`); nine app servers
  answer their loops.
- `make m8-desktop`: 25 guest checks `[desk] RESULT PASS`, QEMU exits rc=0 in
  ~39 s.  Host QMP injects a virtio-tablet click that opens the shell Overview,
  a virtio-keyboard KEY_G that filters it (`apps: query="g" visible=1`) and
  Return that launches `td-tmgit` (`launch: td-tmgit`) — real
  /dev/input → evdev → wl_seat → shell, not a server-side injector flag.
- `make m8-desktop-negative` (no injection) must and does fail the input checks;
  `make m8-desktop-run` boots the same image to `multi-user.target` on a visible
  gtk display without the check unit/poweroff for manual use.
- Base image regression: `make m8-boot` still `[m8] RESULT PASS` with 48 checks
  and its negative control; QEMU now powers off through sysrq instead of timing
  out.
- Limit: this is virtio-gpu + llvmpipe only.  AMD RX 6600 / Intel N100 and the
  GNOME-still-installed release image remain not run/unchanged.

## Full GNOME-free Fedora image boots TD desktop in QEMU (2026-12-15)

### What was built

- `App/TD/tools/td-full-rootfs.sh` composes a **full Fedora distro root**
  without root: it resolves the M8 desktop profile
  (`config/packages/desktop-profile.txt`) plus the minimal boot set with
  `dnf download --resolve` against an *empty* `--installroot` (so the host
  rpmdb cannot influence the closure), refuses any GNOME/nodejs/pipewire/steam/
  GTK/dconf/X-server package, then extracts 147 RPMs with
  `tools/rpm-extract.py`.
- `tools/rpm-extract.py` is a new cpio(newc) extractor that keeps package
  directories owner-writable.  `cpio -idm` cannot unpack `/usr/lib64` (mode
  0555) as a non-root user; this is what makes a real distro image buildable
  from an ordinary account (Fedora release matches the host kernel).
- The TD payload (18 programs + libtd libs, ~3.3 MiB), its systemd units,
  `td-session.service`, app servers, virtio modules and the desktop check are
  layered on top.  `/usr/lib/tmos/{package,rpm}-manifest.txt` records the 147
  RPMs for auditing (the image has no rpmdb by design).
- `tools/check-desktop-clean.sh` was fixed to match `node`/`nodejs` by whole
  file name: `kmod-static-nodes.service` and
  `tmpfiles.d/static-nodes-permissions.conf` are base files, not nodejs.
  Selftest covers both the false positive and `usr/bin/node`.
- `runtime/config/install/desktop.sh` now enables `td-session.service` when the
  unit is present (full payload) and keeps `td-compositor.service` only as the
  fallback; `tests/test-install-desktop-profile.sh` asserts both.

### Evidence (QEMU, NOT hardware)

- `make td-full-desktop` (alias: `tools/qemu-m8-desktop.sh --full`):
  tree 549 MiB, 147 packages, ext4 1536 MiB, **27/27 guest checks PASS**,
  QEMU exit 0:
  - `[desk] PASS systemd-pid1`, `PASS session-unit`, `PASS drm-card0`
  - `PASS scanout-flip`, `PASS scanout-frame`, `PASS scanout-pixels`
    (`scanout: frame 1280x800 nonblack=30720 hash=107b6f0d7a67a783`)
  - `PASS panel-up` (`td-shell: panel up (1280x24, exclusive 24, ...)`)
  - `PASS evdev-open` (`input: evdev 6/6 device(s)`), `PASS input-motion`,
    `PASS input-button`, `PASS input-key`
  - `PASS overview-open`, `PASS input-search` (`query="g" visible=1`),
    `PASS app-launch` (`launch: td-tmgit`)
  - `PASS package-manifest (147 packages)`, `PASS package-manifest-gnome-free`
  - 9 app services enabled + `svc-tmc-health`
  Logs: `docs/td/evidence/qemu-full-image-2026-12-15.log`,
  `/tmp/opencode/qemu-tdfull/serial.log`.
- `make td-full-negative` (no injected input) fails the input checks as
  designed (`/tmp/opencode/tdfull-neg.log`).
- Base M8 image regression: `make m8-boot --skip-negative` → 48 checks PASS.
- `make verify` → 27 module tests, `check-desktop: selftest OK`,
  `check-compose: OK`, `check-deps: OK`.

### DoD status after this round

- [x] build full image (rootless, Fedora base) + verify — QEMU ext4 image;
      the official USB/installer build still needs sudo (password-protected
      here) and TD payload staging in `build-usb.sh`.
- [x] no GNOME/GDM/dconf/nodejs/GTK/X-server/pipewire/steam in the image —
      enforced on the tree + 147-package manifest.
- [ ] first-boot greeter → login → shell — the session starts without a
      greeter; `td-greeter` exists but is not wired into `td-session`.
- [ ] TM* apps + TMB open — app servers answer their loopback APIs; TMB
      Chromium is not in this image and the app GUIs are not built (M0.5).
- [ ] TMB DRM content (Widevine/EME), TMS DRM/KMS broker — not run.

### Hardware (still NOT RUN)

- AMD RX 6600 is present (`0000:03:00.0`, `1002:73ff`, amdgpu) and its RADV
  Vulkan path passes a headless pixel self-check
  (`docs/td/evidence/amd-radv-render-demo-2026-12-15.log`), but GNOME/gdm/
  Xwayland hold DRM master: `tools/td-hw-gate.sh --dry-run` reports BLOCKED
  (`docs/td/evidence/hardware-blocked-amd-2026-12-15.log`).
- Intel N100 hardware is not on this machine (host CPU: AMD Ryzen 5 7500F).
