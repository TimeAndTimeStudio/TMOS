# TMOS — สรุปสถานะและงานค้าง (2026-11-23 เช้า)

> ไฟล์นี้เขียนก่อนปิดเครื่อง เพื่อให้กลับมาทำต่อได้ทันที
> ภาพที่ publish ล่าสุด: **build 39**
> sha256: `0c2453f10259b6bb384b929beec9b55bbc8216386c571ab212d948ee38ca6117`
> path: `TMOS-data/output/TMOS/usb/tmos-1.0.0-x86_64.img`

---

## 1) ผลทดสอบที่ผ่านแล้ว

| หัวข้อ | ผล | หลักฐาน |
|---|---|---|
| build 39 (20/20) | PASS | `TMOS-data/log/TMOS/build/20261123-055343-773933/output.log` |
| Live USB Plymouth logo | PASS | `/tmp/opencode/liveframes/f020.png` (orange mark) |
| AMD installer | PASS 17/17 | target audit **30/30** |
| Intel installer (SOF Keep) | PASS 17/17 | target audit **32/32** |
| **VM GPU installer** | **PASS 17/17** | `vm-inst-done.ppm` |
| **VM target audit** | **34/34 PASS** | `verify-target-all.sh` |
| VM target boot + Plymouth logo (bochs) | PASS | `/tmp/opencode/vm39-boot-vga/f020.png` |
| VM GDM login | PASS | `/tmp/opencode/vm39-session/session-desktop.png` |
| Password field hover/click | PASS (dots ไม่ขยับ) | bbox ของจุดคงที่ x=800–1116; พิกเซลที่เพิ่มคือ pointer |
| TMS unit tests (host) | PASS 163/163 | `node --test $(find App/TMS/tests -name '*.test.js')` |
| TMV unit tests (host) | PASS 13/13 | `node --test App/TMV/tests/*.test.js` |

### VM target audit (34/34) ยืนยัน
- initramfs: `virtio-gpu`, `bochs`, `qxl`; ไม่มี `amdgpu`/`i915` firmware
- `tmos-vm-mesa`: `swrast`, `kms_swrast`, `libvulkan_lvp`, `lvp_icd`
- GRUB: `GRUB_BACKGROUND`, `timeout=0`, `console=tty0`, `gfxpayload=keep`
- units: gdm, NetworkManager, auditd, firewalld, getty@tty1, tms-kms-broker, first-boot test
- SELinux enforcing, installer log complete, ไม่มี `tmos-install-error.log`

---

## 2) ปัญหาใหม่: TMC เปิด TMS ไม่ได้ — `WAYLAND_DISPLAY is not set`

### อาการ
เปิดแอปจาก TMC แล้วขึ้น:
```
could not open TMS; exited with code 1
error: wayland_display is not set
the TMS window needs a Wayland session
```

### สาเหตุที่พบ
- `App/TMC/src/index.js` เรียก `launchDesktopCommand(..., { env:process.env })`
  (บรรทัดประมาณ 405)
- TMC server ถูกเปิดเป็น **systemd user unit** `tmos-tmc-server.service`
  ซึ่งมีแค่ `Environment=TMC_PORT=8650`
- ถ้า user manager ไม่มี `WAYLAND_DISPLAY`/`XDG_RUNTIME_DIR` ของ session จริง
  ลูกที่ spawn (TMS UI) จะไม่มี Wayland display

### วิธีแก้ที่ต้องทำ (source)
ไฟล์ `App/TMC/src/index.js`
1. เพิ่ม `desktopEnvironment()`:
   ```js
   import { readdirSync } from 'node:fs';

   function desktopEnvironment() {
     const uid = process.getuid();
     const runtime = process.env.XDG_RUNTIME_DIR || `/run/user/${uid}`;
     const env = {
       ...process.env,
       XDG_RUNTIME_DIR: runtime,
       XDG_SESSION_TYPE: process.env.XDG_SESSION_TYPE || 'wayland',
     };
     if (!env.WAYLAND_DISPLAY) {
       try {
         const sockets = readdirSync(runtime)
           .filter((name) => /^wayland-\d+$/.test(name))
           .sort();
         if (sockets.length) env.WAYLAND_DISPLAY = sockets[0];
       } catch {}
     }
     if (!env.DBUS_SESSION_BUS_ADDRESS && env.WAYLAND_DISPLAY)
       env.DBUS_SESSION_BUS_ADDRESS = `unix:path=${runtime}/bus`;
     return env;
   }
   ```
2. เปลี่ยน `env: process.env` ตอน launch GUI app เป็น `env: desktopEnvironment()`
3. เพิ่ม unit test: สร้าง fake runtime dir มี `wayland-0` แล้วยืนยัน env
4. rebuild TMC + image แล้วทดสอบเปิด TMS จาก TMC อีกครั้ง

---

## 3) ปัญหา: Plymouth แสดงช้า / จอดำช่วงรอ (ตรวจ `/home/timeandtime/Mounts/TMOSaa`)

### ข้อมูลจากเครื่องที่ mount ไว้
- เป็น **Intel GNOME** (`GPU=intel`, `PROFILE=gnome`)
- `/etc/plymouth/plymouthd.conf`:
  ```
  Theme=tmos
  ShowDelay=0
  DeviceTimeout=8
  UseSimpledrmNoLuks=1
  ```
- `/etc/default/grub` มี:
  - `GRUB_GFXMODE=auto`
  - `GRUB_GFXPAYLOAD_LINUX=keep`
  - `GRUB_TERMINAL_OUTPUT=gfxterm`
  - `GRUB_BACKGROUND="/boot/grub2/tmos-grub.png"`
  - `GRUB_TIMEOUT=0`
- **ไม่มี** `rd.plymouth=1` หรือ `plymouth.enable=1` ใน cmdline
- initramfs มีขนาด **44M** (0600 root — อ่านรายละเอียดไม่ได้ถ้าไม่มี root)

### สาเหตุที่น่าจะเป็น (เรียงตามความเป็นไปได้)
1. **ช่วงหลัง GRUB ส่งต่อ kernel** — kernel เริ่ม simpledrm/efifb และ fbcon
   อาจ clear framebuffer ก่อน `plymouthd` ใน initramfs เริ่มวาด
   → เห็นดำระหว่างโหลด kernel/initramfs (44M)
2. **ไม่มี `rd.plymouth=1 plymouth.enable=1`** ใน target cmdline
   (live media มี แต่ target ไม่มี) ทำให้ Plymouth เริ่มช้ากว่าที่ควร
3. **GRUB background อาจไม่ถูกวาดจริง** บนฮาร์ดแวร์นั้น
   (ใน QEMU เห็นเป็น gray grid ไม่ใช่โลโก้) ทำให้ช่วงโหลด kernel เป็นดำ
4. target ใช้ theme `tmos` แบบ static ไม่ได้ใช้ **BGRT/two-step**
   ที่ออกแบบมาให้โลโก้ firmware ค้างอยู่จน TMOS วาดทับ
   (comment ใน installer พูดถึง BGRT แต่โค้ดเลือก `tmos`)
5. i915 เปลี่ยน mode จาก simpledrm → i915 อาจมีจอดำสั้น ๆ
   แม้ `UseSimpledrmNoLuks=1` จะช่วยให้เริ่มบน simpledrm ก่อน

### สิ่งที่ต้องทำต่อ (Plymouth)
- [ ] เพิ่ม `rd.plymouth=1 plymouth.enable=1` (และ `splash`) ใน
      `GRUB_CMDLINE_LINUX` ของ `tt-install-target`
- [ ] วัดเวลาจริงบนเครื่อง N100 ด้วยการอัดวิดีโอ/ถ่ายภาพตอน boot
      แยกช่วง: firmware POST / GRUB / kernel load / Plymouth / GDM
- [ ] ตรวจว่า GRUB แสดง `tmos-grub.png` จริงบน N100
      ถ้าไม่: ทดลอง PNG แบบ 8-bit/16-bit, `GRUB_GFXMODE=1920x1080x32`,
      หรือใช้ `background_color` สำรอง
- [ ] ทำ theme `tmos-bgrt` (two-step, `UseFirmwareBackground=true`)
      สำหรับ target เพื่อให้โลโก้ OEM/firmware ค้างจน TMOS วาด
      แล้ว fallback เป็น `tmos` ถ้าเครื่องไม่มี BGRT
- [ ] ลด/ตรวจขนาด initramfs 44M และตรวจว่า i915 + firmware อยู่ใน initramfs
      (ตอนนี้ verify ผ่าน แต่ควรวัดเวลาโหลดจริง)
- [ ] ทดลอง `i915.fastboot=1` เฉพาะ target (ปัจจุบัน verify-usb ห้ามใส่)
      หรือหาทางลด modeset gap โดยไม่ทำให้ logo หาย
- [ ] คง `plymouth-quit` retain-splash และ `UseSimpledrmNoLuks=1`

---

## 4) งานค้างที่ยังไม่ได้ทดสอบ/ทำ

- [ ] TMC → TMS: แก้ `desktopEnvironment()` + rebuild + ทดสอบเปิด TMS
- [ ] TMS screen capture แบบ runtime:
      - ต้องมี **active Wayland session** (broker ปฏิเสธถ้าเรียกจาก TTY/root)
      - แผน: login GDM ให้เป็น session ของ user `test` แล้วรัน
        `/opt/tmos/apps/tms/tools/tms-kms-client --list/--capture`
        ในฐานะ user (ไม่ใช้ sudo) เพราะ socket เป็น `root:render 0660`
      - automation ผ่าน serial ยังไม่สำเร็จ (getty/session timing)
- [ ] TMV export แบบ runtime:
      - บน VM ไม่มี VA-API → คาดว่า export จะ error สุภาพ
      - ต้องรัน TMV server + สร้าง project/import/export ผ่าน HTTP API
      - unit tests ผ่านแล้ว 13/13
- [ ] Server profile: ติดตั้ง/ตรวจ UEFI-only, multi-user, ไม่มี GDM/GNOME,
      ตัด GPU firmware, เก็บ rtl_nic
- [ ] ทดสอบซ้ำบน build 40 หลังแก้ TMC + Plymouth
- [ ] อัปเดตภาพ publish + sha256 final

---

## 5) สิ่งที่ต้องทำเมื่อกลับมา (ลำดับ)
1. แก้ `App/TMC/src/index.js` ตามข้อ 2 + test
2. แก้ Plymouth ตามข้อ 3 (เริ่มจาก `rd.plymouth=1`, วัดเวลา, BGRT theme)
3. `bash build/preflight-tests.sh`
4. build 40
5. ทดสอบ: VM GPU install → boot/logo → GDM login → TMS capture → TMV export
6. ติดตั้ง Server + ตรวจ
7. ตรวจ TMC เปิด TMS
8. publish + สรุป sha256

---

## 6) หมายเหตุการทดสอบที่ทำไปแล้ว
- VM install ต้องผ่าน 5 รอบ build กว่าจะครบ:
  - build 34: base firmware check ถือว่า vm=Intel → fail
  - build 35: `gpu-policy/vm` ไม่มี → fail
  - build 36: dracut ไม่มี module `cirrus` → fail
  - build 38: `virtio-gpu.ko` (hyphen) ทำให้ check fail
  - build 39: ผ่านครบ
- first-boot test ของ VM ถูกแก้ให้รองรับ `GPU=vm` แล้วใน build 39
- password field: เปลี่ยนเป็น centering จาก `entry.width` + `notify::allocation`
  และตัด timer re-apply Pango; วัดแล้วจุดไม่ขยับ
---

## 7) TMC เปิดแอปที่รัน server ไม่ได้ทุกตัว — ตรวจทั้งระบบแล้ว

### ตรวจแล้ว
ทุกแอปมี `run-<app>.sh` ที่เช็ก Wayland ก่อนเปิด UI:
```
App/TMC/run-tmc.sh       checks WAYLAND
App/TMF/run-tmf.sh       checks WAYLAND
App/TMG/run-tmg.sh       checks WAYLAND
App/TML/run-tml.sh       checks WAYLAND
App/TMS/run-tms.sh       checks WAYLAND
App/TMSSH/run-tmssh.sh   checks WAYLAND
App/TMT/run-tmt.sh       checks WAYLAND
App/TMV/run-tmv.sh       checks WAYLAND
```
และ desktop Exec ทั้งหมดชี้ไปที่ `run-*.sh`:
```
Exec=/opt/tmos/apps/<app>/run-<app>.sh
```

TMC server unit:
```
Environment=TMC_PORT=8650
ExecStart=/usr/bin/node .../tmc/src/index.js
```
→ **ไม่มี WAYLAND_DISPLAY** และ TMC spawn แอปด้วย `env:process.env`
→ **ทุกแอป** ที่เปิดจาก TMC จึงล้มด้วย `wayland_display is not set`
(ไม่ใช่เฉพาะ TMS)

### แก้แล้วใน source
ไฟล์ `App/TMC/src/index.js`:
- เพิ่ม `desktopEnvironment()`:
  - หา `wayland-N` จาก `XDG_RUNTIME_DIR` (`/run/user/<uid>`)
  - เติม `WAYLAND_DISPLAY`, `XDG_RUNTIME_DIR`, `XDG_SESSION_TYPE=wayland`,
    `DBUS_SESSION_BUS_ADDRESS=unix:path=.../bus`
- เปลี่ยน `launchDesktopCommand(..., { env:process.env })`
  เป็น `{ env:desktopEnvironment() }`
- export `desktopEnvironment`
- เพิ่ม test `tests/test-tmc-launch.cjs`
  → `node --test tests/test-tmc-launch.cjs` = **2 pass, 0 fail**

### ยังต้องทำ
- rebuild TMC bundle + image (build ถัดไป)
- ทดสอบเปิดทุกแอปจาก TMC: TMF, TMG, TML, TMS, TMT, TMSSH, TMV
- ถ้าต้องการ defensive เพิ่ม: ใส่ fallback หา `wayland-N` ใน
  `managed_app_lifecycle.sh` หรือ `run-*.sh` ด้วย (แต่ TMC fix ครอบคลุมแล้ว)

---

## 8) Plymouth ใช้ simpledrm อย่างเดียวได้ไหม / Intel-AMD ใช้อะไร

### ข้อเท็จจริง
- `simpledrm` = framebuffer จาก firmware (EFI GOP) ไม่มี GPU acceleration
- Intel ใช้ **i915** (+ GuC/HuC/DMC firmware)
- AMD ใช้ **amdgpu** (+ dimgrey_cavefish firmware)
- ทั้งคู่ใช้ `simpledrm` เป็น framebuffer ชั่วคราวก่อน native driver พร้อม

### สถานะ target ปัจจุบัน
- initramfs มี `simpledrm` + `i915`/`amdgpu` (forced)
- `UseSimpledrmNoLuks=1` → Plymouth เริ่มวาดบน simpledrm ทันที
  แล้วสลับไป native (i915/amdgpu) เมื่อ driver พร้อม
- ช่องดำที่เห็นน่าจะเกิดตอน **native driver probe/สลับ renderer**
  หรือตอน kernel โหลด initramfs 44M ก่อน plymouthd เริ่ม

### ทำ simpledrm-only ได้ไหม
ได้ ถ้าเป้าหมายคือ **โลโก้ช่วง boot**:
- ไม่ force `i915`/`amdgpu` ใน initramfs (ใส่แค่ `simpledrm`)
- ตั้ง `UseSimpledrm=1`
- ให้ `i915`/`amdgpu` โหลดจาก root หลัง switch-root
- Plymouth จะอยู่บน simpledrm ตลอด initramfs → โลโก้ไม่หาย/ไม่กระพริบ
- แต่ตอน GDM เริ่มและ native driver เข้ามา อาจมีจอเปลี่ยน mode สั้น ๆ
  (ย้าย gap ไปที่ handoff แทน)
- ข้อเสีย: ไม่มี hardware acceleration ระหว่าง splash (ไม่จำเป็น)
- desktop ยังต้องใช้ i915/amdgpu ตามปกติ

### ทางเลือกที่ควรทดสอบเทียบ
A. คงเดิม: simpledrm + native ใน initramfs, `UseSimpledrmNoLuks=1`
B. simpledrm-only ใน initramfs, `UseSimpledrm=1`, native โหลดจาก root
C. คง native แต่เพิ่ม `rd.plymouth=1 plymouth.enable=1` และวัด probe time

ควรอัดวิดีโอ boot ของ N100 แล้ววัดช่วงดำแยก:
firmware POST → GRUB → kernel/initramfs → Plymouth → GDM
แล้วเลือก A/B/C จากหลักฐานจริง

### ยังต้องทำ
- [ ] เพิ่ม `rd.plymouth=1 plymouth.enable=1` ใน target cmdline
- [ ] ทดลอง варианты B (simpledrm-only) กับ Intel N100 และ AMD RX6600
- [ ] วัดเวลา/ช่วงดำจริงก่อนตัดสิน
- [ ] อัปเดต theme BGRT/two-step ถ้าต้องการให้โลโก้ firmware ค้าง

---

## 9) เลือกแนวทาง B: simpledrm-only ใน initramfs (AMD/Intel)

### แก้ใน source แล้ว
ไฟล์ `runtime/config/initrd-overlay/usr/libexec/tt-install-target`:
- AMD/Intel: **ไม่ force** `amdgpu`/`i915` ใน initramfs
  - `gpu_initramfs_drivers=()` สำหรับ amd/intel
  - เพิ่ม `amdgpu` หรือ `i915` เข้า `dracut_omit_drivers`
  - initramfs มีเพียง `simpledrm` (built-in)
- `plymouthd.conf` ของ target เปลี่ยนเป็น:
  ```
  UseSimpledrm=1
  ```
  (เดิม `UseSimpledrmNoLuks=1`)
- ลบ check ที่บังคับให้มี GPU firmware ใน initramfs
  (firmware ยังอยู่ใน root ตามปกติ)
- target ยังเก็บ module/firmware ของ GPU ที่เลือกใน **root**
  (`/usr/lib/modules/...`, `/usr/lib/firmware/...`)
- native driver (`i915`/`amdgpu`) จะถูกโหลดโดย udev จาก root
  หลัง switch-root

### ผลที่คาด
- Plymouth วาดบน simpledrm ตลอด initramfs → โลโก้ไม่หาย/ไม่สลับ renderer
- จออาจเปลี่ยน mode ตอน native driver โหลดใน root/GDM
  (gap อาจย้ายไปช่วง GDM แทน)
- ต้องวัดจริงบน N100/RX6600 ด้วยวิดีโอ boot

### ยังต้องทำ
- [ ] build ใหม่ + ติดตั้ง Intel/AMD
- [ ] ตรวจ initramfs ว่าไม่มี `amdgpu.ko`/`i915.ko` และไม่มี GPU firmware
- [ ] ตรวจ root ยังมี native module + firmware
- [ ] วัดช่วงดำ: GRUB → kernel → Plymouth → GDM
- [ ] ถ้า GDM gap ชัด ให้พิจารณาโหลด native driver หลัง
      `plymouth-quit` (systemd ordering) หรือใช้ `i915.fastboot=1`

---

## 10) Server profile: logo กระพริบหนึ่งครั้งก่อนขึ้น TTY

### อาการ
เปิดเครื่อง profile server → เห็น logo TMOS (SERVER) → กระพริบหนึ่งครั้ง → TTY login

### วิเคราะห์ (ยืนยันด้วยภาพแล้ว — แก้แล้วใน build 45)
1. server ไม่มี native GPU driver ใน initramfs อยู่แล้ว
   (`graphics_enabled=off`) จึงใช้ simpledrm อย่างเดียว
2. caption `Image.Text("SERVER", ...)` **ไม่ใช่สาเหตุ** — เรนเดอร์ปกติ
   (ภาพ `server41-vt2/f019.png`); การเดาว่า font หายนั้นผิด
3. สาเหตุจริง: `getty@.service` มี `After=plymouth-quit-wait.service`
   → Plymouth quit (คืน text mode) ก่อน agetty วาด prompt
   → จอดำจนกว่า agetty จะเขียน (วัดได้ 3 เฟรม ~0.6–0.75 s)
4. ตัวแก้ที่ลองแล้ว deadlock: ใส่ `After=getty@tty1` ให้ `plymouth-quit`
   แต่ getty ยังรอ `plymouth-quit-wait` → quit-wait รอ Plymouth ออก
   → Plymouth รอ getty; `multi-user.target` ค้าง (journal ยืนยัน)
5. ตัวแก้สุดท้าย (server profile เท่านั้น):
   - mask `plymouth-quit-wait.service` → `/dev/null`
   - `getty@tty1`: `After=` reset + `TTYReset=no` + `TTYVTDisallocate=no`
   - `plymouth-quit` drop-in `20-...`: `After=getty@tty1`,
     `ExecStartPre=/bin/sleep 1.5`, และ override เป็น
     `plymouth quit` (ไม่ใช้ `--retain-splash` ซึ่งค้าง VT ใน graphics mode)
6. อีกบั๊กที่พบระหว่างทดสอบ: `/var/lib/tmos` เป็น `0700` ทำให้ user `test`
   traverse ไม่ได้ → `tmsystem.service` fail ด้วย
   `EACCES: mkdir '/var/lib/tmos/tmsystem'` ทุก 3 วินาที
   → เปลี่ยนเป็น `0755` (โฟลเดอร์แอปยังเป็น `0700` เจ้าของ user)

### ผลตรวจ (build 45, ติดตั้งจริงใน QEMU)
```
f068–f138  logo (SERVER)
f139       black 1 เฟรม (~59 ms) — เป็น VT mode switch เฟรมเดียว
f140       "TMOS (Time Mini OS) 1.0.0 / test login:"
PASS: logo -> login prompt with no visible black gap (max 1 sample)
```
- ไม่มีช่วงดำหลายเฟรมเหมือนก่อนแก้
- tmsystem: ไม่มี EACCES / Failed with result ใน 55 วินาทีแรก
- build 45 ผ่าน 20/20, sha256 `897a9fe1ee5218f2c277cdfca8f4b38fde42ab3138e73720b832e57d90cb5d0b`

### อัปเดต B (เพิ่มล่าสุด)
- target cmdline เพิ่ม `rd.plymouth=1 plymouth.enable=1`
- preflight ผ่าน `exit=0`
- test `the installed system keeps simpledrm in initramfs and native DRM in root` ผ่าน
- verifier `/tmp/opencode/verify-target-all.sh` ปรับให้ตรวจ:
  - initramfs ต้อง **ไม่มี** amdgpu/i915 + firmware
  - root ต้องมี native module + firmware
  - plymouthd.conf ต้องเป็น `UseSimpledrm=1`

### สถานะ build
- ยังไม่เริ่ม build ใหม่ (รอเปิดเครื่องรอบถัดไป)
- สิ่งที่ต้อง rebuild รวม: TMC desktopEnvironment + B + server flicker (ถ้าแก้)

---

## 11) สรุปอัปเดตล่าสุด (เพิ่มตามคำสั่ง)

### 11.1 TMC เปิดแอปที่รัน server ไม่ได้ — ทุกตัว
- ตรวจแล้ว: `run-tmc.sh`, `run-tmf.sh`, `run-tmg.sh`, `run-tml.sh`,
  `run-tms.sh`, `run-tmt.sh`, `run-tmssh.sh`, `run-tmv.sh`
  ทุกตัวเช็ก `WAYLAND_DISPLAY`
- TMC server unit มีแค่ `Environment=TMC_PORT=8650`
  → spawn ทุกแอปด้วย `env:process.env` ที่ไม่มี Wayland
- แก้ `App/TMC/src/index.js`:
  - `desktopEnvironment()` หา `wayland-N` จาก `XDG_RUNTIME_DIR`
  - เติม `WAYLAND_DISPLAY`, `XDG_RUNTIME_DIR`, `XDG_SESSION_TYPE=wayland`,
    `DBUS_SESSION_BUS_ADDRESS`
  - ใช้ env นี้ใน `launchDesktopCommand`
  - export ฟังก์ชัน + test
- หลักฐาน: `node --test tests/test-tmc-launch.cjs` → **2 pass, 0 fail**
- ยังต้อง rebuild TMC + image และทดสอบเปิดทั้ง 7 แอปจาก TMC

### 11.2 Plymouth B: simpledrm-only ใน initramfs (AMD/Intel)
แก้ `runtime/config/initrd-overlay/usr/libexec/tt-install-target`:
- `amd|intel) gpu_initramfs_drivers=()` → ไม่ force native driver
- `dracut_omit_drivers+=" amdgpu"` (AMD) / `+=" i915"` (Intel)
- `plymouthd.conf`: `UseSimpledrm=1`
- ลบ check ที่บังคับ GPU firmware ใน initramfs
- root ยังมี native module + firmware (โหลดโดย udev หลัง switch-root)
- cmdline target เพิ่ม `rd.plymouth=1 plymouth.enable=1`
- test ใหม่:
  `the installed system keeps simpledrm in initramfs and native DRM in root`
- `bash build/preflight-tests.sh` → **exit=0**

#### Intel / AMD ใช้อะไร
| Vendor | Native driver | Firmware | ช่วง Plymouth |
|---|---|---|---|
| Intel N100 | `i915` | GuC/HuC/DMC (adlp/tgl) | `simpledrm` ก่อน |
| AMD RX 6600 | `amdgpu` | dimgrey_cavefish (navi23) | `simpledrm` ก่อน |
| VM (QEMU) | `virtio_gpu`/`bochs`/`qxl` | ไม่มี | `simpledrm` + VM DRM |

- B ทำให้ splash อยู่บน simpledrm ตลอด initramfs
- native driver โหลดจาก root → อาจมี mode change/GAP ตอน GDM
  ต้องวัดด้วยวิดีโอ boot จริง

### 11.3 Server profile: logo กระพริบหนึ่งครั้งก่อน TTY
- server ไม่มี native GPU driver ใน initramfs อยู่แล้ว (`graphics_enabled=off`)
  → ใช้ simpledrm อย่างเดียว
- สาเหตุที่เป็นไปได้:
  1. `tmos-server.script` ใช้ `Image.Text("SERVER",...)`
     แต่ใน live installer caption `INSTALLER` ไม่แสดง
     → font/text ใน initramfs อาจล้มเหลว ทำให้ redraw
  2. `plymouth quit --retain-splash` แล้ว getty เริ่ม
     → VT mode change (KD_GRAPHICS → KD_TEXT) กระพริบ
  3. `getty@.service` ใช้ `--noclear`, `TTYVTDisallocate=yes`
- ยังไม่ได้แก้; แผนทดสอบ:
  - [ ] capture วิดีโอ/QEMU หาจังหวะ flicker (start vs quit)
  - [ ] ลองลบ `Image.Text` เหลือ logo
  - [ ] ลอง `plymouth quit` vs `--retain-splash`
  - [ ] จัดลำดับ `getty@tty1` หลัง `plymouth-quit`
  - [ ] ถ้าต้องการ caption: เพิ่ม font + fontconfig เข้า initramfs

### 11.4 สถานะ build
- ยังไม่เริ่ม build ใหม่
- งานที่ต้อง rebuild รวม:
  - TMC `desktopEnvironment`
  - B (simpledrm-only target initramfs)
  - server flicker (ถ้าแก้)
- ภาพ publish ล่าสุด: build 39
  `0c2453f10259b6bb384b929beec9b55bbc8216386c571ab212d948ee38ca6117`

---

## 12) ให้ target ใช้ระบบ boot Plymouth แบบ live USB ได้ไหม (ยังไม่ทำ)

### คำตอบสั้น
**ได้ในระดับ "ช่วง boot splash"** แต่ **ไม่ได้เหมือน live 100%**
เพราะ target ต้องโหลด native GPU driver และเปิด GDM ต่อ
ขณะที่ live USB อยู่บน simpledrm/TTY อย่างเดียว

### สิ่งที่เหมือน live แล้วหลังแนวทาง B
- initramfs ใช้ **simpledrm only** (AMD/Intel ไม่มี native driver/firmware)
- `UseSimpledrm=1`
- `ShowDelay=0`, ไม่มี spinner/animation
- theme เป็น static logo
- `rd.plymouth=1 plymouth.enable=1`
- GRUB `timeout=0`, `console=tty0`, `gfxpayload=keep`

### สิ่งที่ยังต่างจาก live
| จุด | Live USB | Target (B) |
|---|---|---|
| หลัง initramfs | อยู่บน simpledrm → TTY installer | native i915/amdgpu โหลดจาก root → GDM |
| Theme | `tmos-installer` + caption INSTALLER | `tmos` (logo อย่างเดียว) |
| GRUB background | ไม่มี/คนละแบบ | `tmos-grub.png` |
| ปลายทาง | installer TTY | GDM/GNOME |
| initramfs | `--hostonly --sloppy` + drivers ที่ระบุ | `--hostonly` + simpledrm |

### แผนที่จะทำ (ยังไม่ลงมือ)
- [ ] ใช้ theme/สไตล์เดียวกับ live (static logo, ไม่มี caption text)
      เพื่อลดความต่างและปัญหาฟอนต์ใน initramfs
- [ ] ตรวจว่า Plymouth เริ่มก่อน native driver ทุกครั้ง
      (`rd.plymouth=1`, `UseSimpledrm=1`)
- [ ] วัด handoff: simpledrm → native (root) → GDM
      ว่ามี gap กี่วินาที/กี่เฟรม
- [ ] ถ้า gap ชัด: ทดลอง **หน่วงการโหลด native driver**
      (modprobe blacklist ใน initramfs/root + systemd service
      โหลดหลัง `plymouth-quit`) แล้วให้ GDM เป็นคนเปิด native
      — เสี่ยง: GDM อาจเริ่มช้า/จอว่าง更长
- [ ] ทดลอง `plymouth-quit --retain-splash` + GDM
      เทียบกับการ quit ปกติ
- [ ] ถ้าต้องการให้เหมือน live จริง ๆ ในช่วงสั้น ๆ:
      ใช้ simpledrm-only + theme เดียวกัน + ไม่มี GRUB background
      (แต่ target ยังต้องโหลด native เพื่อ desktop)
- [ ] สรุปผลเป็นตาราง A/B/C แล้วเลือก config สุดท้าย

### ข้อจำกัดที่ต้องยอมรับ
- Target **ต้อง** ใช้ i915/amdgpu สำหรับ GNOME (hardware acceleration/VA-API)
- จึงไม่สามารถใช้ simpledrm อย่างเดียวตลอด boot เหมือน live ได้
- ทำได้ดีที่สุดคือ: splash นิ่งบน simpledrm จนถึง handoff
  แล้วลด/ซ่อน gap ตอน native driver + GDM

---

## 13) GRUB background ใส่มาทำไม

### เหตุผลที่เพิ่ม
- ก่อนหน้านี้ target แสดง **จอดำช่วง GRUB โหลด kernel/initramfs**
  (initramfs 44M) ก่อน Plymouth ขึ้น
- จึงใส่ `GRUB_BACKGROUND="/boot/grub2/tmos-grub.png"` +
  `GRUB_TERMINAL_OUTPUT=gfxterm` + `GRUB_TIMEOUT=0`
  เพื่อให้เห็นโลโก้ TMOS แทนจอดำระหว่างรอ
- เป็นการตอบโจทย์ "target บูตเห็นจอดำก่อนส่งต่อไป Plymouth"
  ไม่ใช่ requirement ของ Plymouth เอง

### ข้อควรระวัง
- ใน QEMU ภาพที่ได้เป็น **gray grid** ไม่ใช่โลโก้
  → อาจเป็นปัญหา GRUB/PNG/mode บนบางฮาร์ดแวร์
- live USB ไม่มี GRUB background (ใช้ Plymouth logo อย่างเดียว)
- GRUB background อาจทำให้มี mode switch เพิ่มก่อน kernel

### แนวทางตัดสินใจ (ยังไม่ทำ)
- [ ] ทดสอบบน N100/AMD จริงว่า `tmos-grub.png` แสดงจริง
- [ ] ถ้าแสดงจริงและช่วยลดจอดำ → เก็บไว้
- [ ] ถ้าไม่แสดง/เป็นเทา/กระพริบ → **เอาออก**
      แล้วปล่อย GRUB เป็นดำตามปกติ (แบบ live)
- [ ] วัดช่วงดำ GRUB→kernel→Plymouth ทั้งมี/ไม่มี background
- [ ] ถ้าเอาออก: ลบ `GRUB_BACKGROUND` และ `background_image`
      (GRUB_TIMEOUT=0 / gfxterm คงไว้ได้)

---

## 14) ลบ GRUB background ออกแล้ว (ตามคำสั่ง)

### ไฟล์ที่แก้
- `runtime/config/initrd-overlay/usr/libexec/tt-install-target`
  - ลบ `GRUB_BACKGROUND="/boot/grub2/tmos-grub.png"` ออกจาก `/etc/default/grub`
  - ลบบล็อกที่เติม `GRUB_BACKGROUND` กลับหลัง branding
- `runtime/config/install/gnome.sh`
  - ลบบล็อกที่เติม `GRUB_BACKGROUND` (ยังคง `sed` ลบของเดิม)
- `build/verify-usb.sh`
  - เปลี่ยนเป็น **ห้ามมี** `GRUB_BACKGROUND` ใน installer
- `tests/test-plymouth-handoff.cjs`
  - เปลี่ยนเทสต์เป็น `assert.doesNotMatch(installer, /GRUB_BACKGROUND/)`
- `/tmp/opencode/verify-target-all.sh`
  - ตรวจว่า target ไม่มี `GRUB_BACKGROUND` และ `grub.cfg` ไม่มี `background_image`

### ผล
- GRUB จะเป็นพื้นดำตามปกติ (แบบ live USB)
- Plymouth ยังเป็นตัวแสดง logo หลัก
- `GRUB_TIMEOUT=0`, `gfxterm`, `gfxpayload=keep` คงไว้
- `preflight` ผ่าน `exit=0`

### ยังต้องทำ
- [ ] rebuild image (build 40) เพื่อให้ target ใหม่ไม่มี background
- [ ] วัดช่วงดำ GRUB → kernel → Plymouth อีกครั้งว่าแย่ลงหรือดีขึ้น
- [ ] ถ้าจอดำยาวเกิน ย้อนกลับไปใช้ background เฉพาะเมื่อทดสอบแล้วว่าขึ้นจริง

---

## 15) Final build 45 — runtime re-validation + RX 6600 hardware

### Image
- build 45: 20/20 PASS
- sha256 `897a9fe1ee5218f2c277cdfca8f4b38fde42ab3138e73720b832e57d90cb5d0b`
- Server profile: install 15/15, logo → login (เหลือ 1 เฟรม ~59 ms)

### VM target (build 45) — TMC/TMS/TMV
```
LAUNCH TMF.desktop   200
LAUNCH TMG.desktop   200
LAUNCH TML.desktop   200
LAUNCH TMS.desktop   200  (แต่ process ตาย)
LAUNCH TMT.desktop   200
LAUNCH TMSSH.desktop 200
LAUNCH TMV.desktop   422  no accessible AMD or Intel VA-API
```
- process ที่รันจริง: TMF, TMG, TML, TMT, TMSSH (มี UI + server)
- TMS server ตายเพราะ:
  `TMS failed to start: No accessible supported VA-API render node was found.`
- TMS KMS: `{"backend":"drm-kms","displays":[]}` (virtio-gpu)
- TMV: health/project/import/save PASS; export `status=failed` (VAAPI)
- สรุป: บน VM ไม่มี VA-API → TMS/TMV เปิดไม่ได้ตามดีไซน์; 5/7 ใช้งานได้

### Real RX 6600 (host GPU, `1002:73ff` navi23)
ใช้ TMOS userspace + `tmos-amd-mesa` 26.2.6 จาก release RPM ผ่าน render node:
```
libva: VA-API version 1.24.0
libva: va_openDriver() returns 0
VAAPI driver: Mesa Gallium driver 26.2.6 for AMD Radeon RX 6600
              (radeonsi, navi23, ACO, DRM 3.64)
Using VAAPI profile VAProfileH264High (7)
Using VAAPI entrypoint VAEntrypointEncSlice (6)
30 frames encoded; Exiting with exit code 0
```
- TMV server (TMOS `server.js` + TMOS ffmpeg + radeonsi):
  health/project/import/save PASS
  export `status=done`, error=null
  output: 1920×1080 @60, h264 High + AAC, 2.0 s, 159,982 bytes
- หลักฐาน: `/tmp/opencode/rx6600-vaapi-test.log`,
  `/tmp/opencode/tmvdata45/projects/.../exports/job_*.mp4`

### ยังติด (ต้องมี session/จอจริง)
- **TMS KMS capture**: ต้องมี active local Wayland session + DRM master บนการ์ด
  เป้าหมาย; เครื่องนี้อยู่ที่ TTY (`XDG_SESSION_TYPE=tty`) จึงยังรันไม่ได้
- **Plymouth บนจอจริง**: ต้องบูต TMOS บน N100/RX 6600 พร้อมจอ แล้วอัด/วัด
  ช่วง logo → login (คาดว่าเท่ากับ QEMU: 1 เฟรม)
- คำสั่งเมื่อบูต TMOS บนฮาร์ดแวร์แล้ว:
  ```
  /opt/tmos/apps/tms/tools/tms-kms-client --list
  /opt/tmos/apps/tms/tools/tms-kms-client --capture <id>
  # TMV: เปิด TMV → import → export แล้วดู job status
  ```

---

## 4) อัปเดต 2026-11-23 รอบ 2 — GDM / sudo / Super+A / timezone

### แก้แล้ว
- GDM password: คง glyph สี่เหลี่ยม `■` + 6 px tracking ผ่าน CSS
  + `x-align: center`; ไม่มี fade ตอนเปิด
- GDM reset/รหัสผิด: ไม่กลับไป user list (auto-select บัญชีเดียว)
- sudo/polkit: glyph `■`, ซ่อน peek icon, padding สมมาตร → จุดอยู่กลาง
- Super+A: clock tile กดไม่ได้/ไม่ hover; กดซ้ำปิดได้จริง
- Power: เปิด ModalDialog แยก (Cancel/Restart/Power Off) ไม่ทำให้
  Control Center เปลี่ยนขนาด/ตำแหน่ง
- Timezone: `Asia/Bangkok`, `/etc/timezone`, dconf lock, polkit block
- แก้ bug `replace_once()` ใน GDM builder (realloc ก่อน memmove
  ทำให้ loginDialog.js เสียและ GDM crash)

### หลักฐาน VM
- `docs/evidence/2026-11-23-vm/round2/04-eight.png` (GDM 8 ตัว)
- `.../72-wrong-after.png` (รหัสผิดแล้วยังอยู่ช่องรหัส)
- `.../90-power-modal.png` (power modal)
- `.../94-polkit-eight.png` (polkit 8 ตัวกลางช่อง)

### ค้าง
- build image รอบใหม่ + verify
- ทดสอบ N100 จริง (TMS KMS capture / Plymouth capture)
