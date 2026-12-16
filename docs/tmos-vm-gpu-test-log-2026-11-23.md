# TMOS VM GPU / Plymouth / Installer Test Log — 2026-11-23

สถานะล่าสุด: กำลังเตรียม build 29 (ยังไม่เริ่ม)

## คำสั่ง/เงื่อนไขรอบนี้
1. `VM (virtual GPU)` รองรับ **QEMU/KVM เท่านั้น**
2. ทดสอบ Plymouth boot logo
3. ทดสอบ installer AMD และ Intel ว่าผ่านไหม มี error ใหม่หรือไม่
4. ทดสอบ boot target ด้วย VM GPU
5. ทดสอบระบบอื่น ๆ ที่ทำได้: TMS screen capture, TMV export
6. แก้อาการช่องรหัสผ่าน: เอาเมาส์เล็ง/คลิกแล้วจุดรหัสผ่านขยับเข้ามาชิดกัน
7. บันทึกความคืบหน้าในไฟล์นี้

## สิ่งที่แก้ใน source แล้ว
- [x] เพิ่มตัวเลือก installer `3) VM (virtual GPU)`
- [x] ตรวจ PCI เฉพาะ QEMU: `0x1234` stdvga/bochs, `0x1af4` virtio-gpu, `0x1b36` QXL
      (ตัด VMware `0x15ad` และ VirtualBox `0x80ee` ออก)
- [x] VM target initramfs drivers = `virtio_gpu bochs qxl cirrus`
      (ตัด `vmwgfx` ออก), dracut omit native + non-QEMU hypervisor
- [x] สร้าง `tmos-vm-mesa` (llvmpipe + kmsro) + RPM + payload verifier
- [x] `tmos-amd-mesa` เอา `llvmpipe` ออก (เหลือ radeonsi)
- [x] `tmos-vm-mesa` ตัด `vmwgfx_dri.so` ออกจาก RPM
- [x] live/target Plymouth ใช้ `UseSimpledrm=1` / `UseSimpledrmNoLuks=1`
- [x] Remove SOF (test) เก็บ `alsa-ucm`
- [x] GDM password: ใช้ `Clutter.ActorAlign.CENTER` + single-line แทนการคำนวณ
      `translation_x`, ตัด timer ที่ re-apply Pango ทุก 1 วินาที, CSS ล็อก padding
      และซ่อน peek icon
- [x] preflight + compile ผ่าน

## ขั้นตอนทดสอบ (ตามลำดับที่ขอ)
- [ ] 1. Plymouth boot logo (live + target)
- [ ] 2. Installer AMD: 17/17 + ตรวจ target
- [ ] 3. Installer Intel: 17/17 + ตรวจ target + SOF/UCM
- [ ] 4. Installer/boot VM GPU (QEMU): 17/17 + logo + GDM
- [ ] 5. TMS screen capture
- [ ] 6. TMV export
- [ ] 7. Password field mouse hover/click ไม่ขยับ

## ประมาณการเวลา
- build 29: ~55–65 นาที
- ติดตั้ง 3 เคส + boot captures: ~40–50 นาที
- TMS/TMV + ตรวจละเอียด: ~20–30 นาที
- รวม: ~2–2.5 ชั่วโมง (ถ้าไม่ต้องแก้/rebuild)

## ภาพ/หลักฐาน
- build ล่าสุดที่ publish: build 25 `99358515bc447c1bd3fb8c536a0c47d020409491ed8a12b60fdb7623606b970d`
- build 28 ถูกหยุดก่อนเสร็จเพื่อรวม QEMU-only + password fix
## อัปเดต: build 29 ถูกหยุดก่อน VM Mesa (พบ bug ก่อน build)
- Mesa 26.3 ไม่มีค่า `kmsro` ใน `gallium-drivers`
  → เปลี่ยนเป็น `-Dgallium-drivers=llvmpipe` (kms_swrast/virtio DRI ถูกสร้างอยู่แล้ว)
- เพิ่ม `-Dvulkan-drivers=swrast` (lavapipe) เพื่อให้ TMS มี Vulkan ICD แบบ software
- `tmos-vm-mesa` จึงมี llvmpipe + lavapipe; TMS KMS capture มีโอกาสทำงานบน VM

## ทดสอบเพิ่มเติมที่คิดว่ามีความเสี่ยง
- [ ] AMD Mesa ไม่มี llvmpipe จริง และ target ไม่ดึง Fedora `mesa-dri-drivers` กลับมา
- [ ] VM Mesa: `kms_swrast_dri.so`, `virtio_gpu_dri.so`, `libvulkan_lvp.so`, `lvp_icd`
- [ ] GDM บน VM boot ขึ้นจริง (simpledrm → virtio_gpu/bochs)
- [ ] ช่องรหัสผ่าน: hover/click แล้วจุดไม่ขยับ (วัดตำแหน่งจุดจากภาพก่อน/หลัง)
- [ ] GDM ไม่มีสามจุดตอน boot
- [ ] Plymouth ตอน shutdown ยังแสดง logo
- [ ] live USB: logo ตอน boot (UseSimpledrm)
- [ ] installer TTY: ไม่มี network check/error, ไม่มีสามจุด
- [ ] target units: gdm, NetworkManager, tms-kms-broker, first-boot test
- [ ] TMS screen capture: `tms-kms-client --list` + `--capture` บน VM
- [ ] TMV: server start + export (คาดว่า VA-API ต้องมีฮาร์ดแวร์; บน VM ต้อง error สุภาพ)
- [ ] TMV/TMS unit tests ฝั่ง host
- [ ] audio: SOF/UCM/PipeWire ตาม profile
- [ ] Server: UEFI-only, multi-user, ไม่มี GDM/GNOME, GPU firmware ถอด
- [ ] GRUB background/timeout/console=tty0 ทุก profile
- [ ] TMB: schemeless URL → https, archive 0644

## เครื่องมือทดสอบที่เตรียมไว้
- `verify-target-all.sh <root.img> <amd|intel|vm|server> [efi.img]`
  ตรวจ GRUB/initramfs/firmware/Mesa/units/apps/log ครบ
- `boot-target.py <disk> <outdir> [vga|virtio]` — capture boot frames
- `shutdown-logo.py <disk> <kernel> <initramfs> <uuid> <outdir>` — capture shutdown splash
- `gdm-password-test.py ...` — พิมพ์รหัสผ่าน, ขยับเมาส์/คลิก, วัด bbox ของจุด
- `serial-run.py <disk> <kernel> <initramfs> <uuid> <out> "<cmd>"...` — login ผ่าน serial
  แล้วรันคำสั่ง (ใช้ทดสอบ TMS/TMV เพราะ GNOME target ไม่มี SSH)
- `prepare-target.py <disk.raw> <outdir>` — แตก partition/kernel/initramfs/UUID

## สถานะ build
- build 29 ถูกหยุดเพราะพบ `kmsro` ไม่ใช่ค่าใน Mesa 26.3
- build 30 เริ่ม 00:36 ด้วย `llvmpipe` + `swrast` Vulkan (lavapipe)

## build 30: VM Mesa build ผ่าน แต่ verify manifest ตก
- Mesa 26.3 build สำเร็จ: `llvmpipe`, `kms_swrast_dri.so`, `swrast_dri.so`, lavapipe
- `verify-vm-mesa: manifest does not declare Wayland and X11 platforms`
- แก้: เพิ่ม `"platforms":"wayland,x11"` ใน manifest ของ VM Mesa
- แก้ progress total ของ `verify-usb` packages: 81 → 79 (เพิ่ม advance 4 จุด)
- เริ่ม build 31 ต่อทันที

## build 31: VM Mesa build ผ่าน แต่ verify manifest ตกอีกข้อ
- `verify-vm-mesa: manifest does not declare GLVND EGL`
- แก้: เพิ่ม `"glvnd":"enabled"` ใน manifest
- ตรวจ verifier ซ้ำด้วย payload จำลอง (ใช้ lib Mesa ของ host) → ผ่าน `Verified VM Mesa payload`
- เริ่ม build 32

## build 32: AMD Mesa build ผ่าน แต่ RPM check ยังคาดหวัง swrast
- `build-amd-mesa-rpm: RPM is missing software DRI driver swrast_dri.so`
- แก้: กลับเงื่อนไขเป็น "ต้องไม่มี" swrast/kms_swrast ใน tmos-amd-mesa
- เริ่ม build 33

## หลักฐาน unit tests ฝั่ง host (ก่อน build เสร็จ)
- TMV: `node --test App/TMV/tests/*.test.js` → **13 pass, 0 fail**
- TMS: `node --test $(find App/TMS/tests -name '*.test.js')` (รันจาก repo root)
  → **163 pass, 0 fail**
- หมายเหตุ: ต้องรันจาก repo root เพราะเทสต์อ่าน path `App/TMS/web/js/...`

## GDM password fix (build 33)
- เปลี่ยนจากการใช้ `Clutter.Text.set_x_align` (ไม่แน่ใจว่ามีใน Clutter รุ่นนี้)
  เป็นคำนวณ `translation_x` จาก **entry.width** และเชื่อม `notify::allocation`
  → จุดคงที่กลางช่องแม้ hover/focus เปลี่ยน allocation
- ตัดการ re-apply Pango attributes ตอน focus-in/out และ timer 1 วินาที
- CSS: ล็อก padding ทุก state + ซ่อน peek icon

## build 33: ผ่าน 20/20 และ publish
- Image: `tmos-1.0.0-x86_64.img`
- sha256: `fe3c7758bf9bed360f0e2e027ea576904a2adfd41069dd5a0c92fbee0624e3f1`
- เริ่มทดสอบตามลำดับ

### 1) Live Plymouth boot logo — PASS
- capture 140 frames: `f017`–`f027` มี TMOS orange mark ชัดเจนบนพื้นดำ
- หลักฐาน: `/tmp/opencode/liveframes/f020.png`
- ไม่มีสามจุด; หลังโลโก้เข้าหน้า installer TTY ตามปกติ

### 2) Installer AMD — PASS
- 17/17 steps complete (screenshot `amd33-done.png`)
- target audit: **30 pass, 0 fail**
- AMD Mesa ไม่มี swrast/kms_swrast จริง; amdgpu+dimgrey firmware; GRUB/units ครบ

### 3) Installer Intel (N100, SOF Keep) — PASS
- 17/17 steps complete (`intel33-done.png`)
- target audit: **31 pass, 0 fail**
- i915 + adlp/tgl firmware ใน initramfs; amdgpu ถูกถอด; `alsa ucm2` อยู่
- SOF firmware มีจริงใน `/usr/lib/firmware/intel/sof` (symlink `sof-adl.ri.xz` ฯลฯ)

### 4) Installer VM GPU — FAIL (พบ bug)
- ล้มที่ `Installing the base system 99%` → log: `Intel graphics firmware directory is missing`
- สาเหตุ: เงื่อนไข base-system ยังถือว่า non-AMD = Intel และยังมีบล็อกเก่าที่
  "remove VM GPU drivers / blacklist" ทุก target
- แก้:
  - base check: `amd` / `intel` / `vm` (vm ไม่ต้องมี vendor firmware)
  - boot driver check: vm ไม่บังคับ i915
  - บล็อกลบ VM GPU ทำงานเฉพาะ `install_gpu != vm`
  - `tmos_gpu_remove` ของ vm = amdgpu/radeon/i915/xe/... (ลบ native ออก)
- เริ่ม build 34

## build 34: ผ่าน 20/20 และ publish
- sha256: `8ca1b0385023dcfa314ab01da253e1602fcbdc0154b4de9c5bcf739b67cdef83`
- เริ่มทดสอบซ้ำบนภาพ final: AMD → Intel → VM → Server

### AMD บน build 34 — PASS (30/30)

### Intel บน build 34 — PASS (32/32)
- SOF firmware/`alsa ucm2` ผ่าน; i915 + adlm/tgl firmware ครบ

### AMD target boot capture (QEMU)
- ไม่มี orange logo: QEMU ไม่มี RX 6600; `amdgpu` probe ล้มและ framebuffer เป็น garbage
- เป็นข้อจำกัดของ QEMU ไม่ใช่ target จริง; ต้องทดสอบ logo บน VM/ฮาร์ดแวร์จริง

### VM install (build 34) — FAIL #2
- base system ผ่าน แต่ fail ที่:
  `cp: cannot stat '/run/install/media/repo/gpu-policy/vm/.'`
- แก้: เพิ่ม `runtime/config/gpu-policy/vm/etc/modprobe.d/tmos-gpu-policy.conf`
  (blacklist native GPU + vmwgfx/vboxvideo; คง virtio_gpu/bochs/qxl/cirrus)
- เพิ่ม `verify-usb` + regression test
- เริ่ม build 35 (หลัง build 34 ล้มที่ VM policy)

## build 35: ผ่าน 20/20 และ publish
- sha256: `1567a37ad8c509fd4ff5342c217a3a26705df5b1819756ff06350ab8f344c088`
- ทดสอบ VM GPU ต่อ

### VM install (build 35) — FAIL #3
- ผ่านถึงขั้น "Building initramfs" 34%
- dracut: `Failed to find module 'cirrus'` → dracut-install exit != 0
  ทำให้ `virtio_gpu` ไม่ถูกใส่; target check: `initramfs is missing the virtio_gpu driver`
- สาเหตุ: Fedora 45 มี `cirrus-qemu.ko` (ชื่อ module `cirrus_qemu`) ไม่มี `cirrus`
- แก้: VM force-drivers = `virtio_gpu bochs qxl` (ไม่บังคับ cirrus)
- เริ่ม build 36

## build 36: ผ่าน 20/20 และ publish
- sha256: `1b714c168a089b42dd0ed7041e3291249bdf6f9c746e68c292f2837fe73f71b9`
- ทดสอบ VM GPU (รอบ 4)

### VM install (build 36) — FAIL #4 (check bug)
- dracut สำเร็จและใส่ `virtio-gpu.ko.xz` แล้ว
- แต่ตัวตรวจ initramfs หา `/virtio_gpu.ko` (underscore) จึง fail
- แก้: แปลง `_` เป็น `[-_]` ใน regex ตรวจ module file
- เริ่ม build 37

### พบเพิ่ม: first-boot test ไม่รู้จัก VM
- `check_installer_settings` ยอมรับแค่ amd/intel
- `check_gpu_media_packages` ไม่รู้จัก tmos-vm-mesa
- `find_selected_render_node` หา vendor amd/intel เท่านั้น
- เพิ่ม vm: render node ใดก็ได้, ตรวจ tmos-vm-mesa, skip VA-API/OpenCL
- รวมเข้ากับ build 38 (หยุด build 37 ก่อน)

### build 38: ล้มที่ gnome-keyring RPM build
- `Error writing archive: Write error` ระหว่าง `cpio` แตก 512 RPM
- guest `/home` เหลือ 107G, host เหลือ 205G → ไม่ใช่ disk เต็มปกติ
- สันนิษฐาน btrfs metadata/ชั่วคราว; ลอง build 39 ด้วย disk 140G

## build 39: ผ่าน 20/20 และ publish
- sha256: `0c2453f10259b6bb384b929beec9b55bbc8216386c571ab212d948ee38ca6117`
- ทดสอบ VM GPU (รอบ 5 — ครบทุก fix)

### 4) Installer VM GPU — PASS
- 17/17 steps complete (`vm-inst-done.ppm` → `vm39-done.png`)
- target audit: **34 pass, 0 fail**
- initramfs มี virtio-gpu/bochs/qxl, ไม่มี amdgpu/i915 firmware
- tmos-vm-mesa: swrast + kms_swrast + lavapipe Vulkan + ICD
- GRUB background/timeout/console ครบ; units ครบ

### 5) VM target boot + Plymouth — PASS (bochs)
- frames `f020`–`f035`: TMOS orange mark บนพื้นดำ (target Plymouth)
- `f040`: GDM greeter ขึ้นจริง (wallpaper + TMOS logo + user chip + Password/Confirm)
- หลักฐาน: `/tmp/opencode/vm39-boot-vga/f020.png`, `f040.png`

---

# แผนรวม + ประมาณการเวลา (อัปเดต 2026-11-23)

> ไฟล์นี้เป็นแผนหลัก
> รายละเอียดเชิงลึก/TMC/Plymouth อยู่ใน
> `docs/tmos-status-and-remaining-2026-11-23.md` (ข้อ 7–14)
> สถานะล่าสุด: **build 39 ผ่าน 20/20**
> sha256: `0c2453f10259b6bb384b929beec9b55bbc8216386c571ab212d948ee38ca6117`

## A. สิ่งที่ทำเสร็จแล้ว
| งาน | สถานะ |
|---|---|
| VM GPU installer + target | PASS 17/17, audit 34/34 |
| VM boot + Plymouth logo + GDM | PASS |
| Password field ไม่ขยับ | PASS |
| AMD installer | PASS 30/30 |
| Intel installer | PASS 32/32 |
| TMS/TMV unit tests | PASS 163/163, 13/13 |
| TMC ทุกแอป Wayland env | แก้ source + test 2/2 แล้ว |
| B: simpledrm-only initramfs | แก้ source + preflight ผ่าน |
| ลบ GRUB background | แก้ source + preflight ผ่าน |
| first-boot test รองรับ VM | แก้แล้ว |
| TMS KMS broker / units | ตรวจแล้ว |

## B. งานที่เหลือ + เวลาประมาณ
| # | งาน | เวลา |
|---|---|---|
| 1 | build 40 (รวม TMC + B + no GRUB bg) | 45–60 นาที |
| 2 | ติดตั้ง VM + audit + boot logo/GDM | 15–20 นาที |
| 3 | ทดสอบ TMC เปิดทั้ง 7 แอป | 10 นาที |
| 4 | TMS screen capture runtime | 20–30 นาที |
| 5 | TMV export runtime | 20–30 นาที |
| 6 | ติดตั้ง Server + audit + ดู flicker | 15–20 นาที |
| 7 | แก้ server flicker (ถ้าพบ) | 30–60 นาที |
| 8 | AMD install regression | 12–15 นาที |
| 9 | Intel install regression | 12–15 นาที |
| 10 | วัด Plymouth จริงบน N100/AMD (วิดีโอ) | 20–30 นาที |
| 11 | publish + สรุป sha256 | 10 นาที |

### ประมาณการรวม
- **กรณีราบรื่น (ไม่ต้อง rebuild เพิ่ม): ~3.5–4 ชั่วโมง**
- **ถ้า server flicker/TMS ต้องแก้ + build เพิ่ม 1 รอบ: ~4.5–5 ชั่วโมง**
- ถ้า TMS automation ยังติด (ต้องมี Wayland session): +30–60 นาที

## C. ลำดับที่ต้องทำเมื่อกลับมา
1. build 40
2. VM install → boot bochs/virtio → logo/GDM → password
3. TMC เปิด TMF/TMG/TML/TMS/TMT/TMSSH/TMV
4. TMS `--list` + `--capture` (ต้องเป็น user ใน Wayland session)
5. TMV health → project → import → export (คาดว่า VM error เพราะไม่มี VA-API)
6. Server install → ตรวจ flicker → แก้ถ้าจำเป็น
7. AMD/Intel install regression
8. วัด Plymouth บนฮาร์ดแวร์จริง (A/B/C)
9. publish + รายงาน sha256

## D. หมายเหตุ
- GRUB background ถูกลบแล้วใน source (build 40 จะไม่มี)
- B: initramfs AMD/Intel มี simpledrm อย่างเดียว; native driver อยู่ใน root
- TMC fix ยังไม่ถูก build เข้า image
- เครื่องที่ติดตั้งก่อนหน้าจะยังมี behavior เก่าจนกว่าจะ build/ติดตั้งใหม่

---

## build 40 test results (2026-11-23 08:00–09:00)

- build 40 PASS 20/20: `76c20bcd2656bf88420f47821afc4655a6e5e8accc65266bfa585ba6c800b217`
- VM GPU install PASS 17/17; target audit **34/34**
  - initramfs simpledrm-only for VM? (VM has virtio/bochs/qxl)
  - UseSimpledrm=1, no GRUB background
- VM boot logo PASS: bochs + virtio (orange frames)
- Intel install PASS; B audit **33/33**
  - initramfs no i915/firmware; root i915 + adlp/tgl firmware
  - UseSimpledrm=1, no GRUB background
- Server install PASS; audit **22/22**
  - UEFI shim/BOOTX64 present, multi-user, no GDM/GNOME, rtl_nic kept
- Server boot capture:
  - logo `f027`–`f029` (~0.75s)
  - black `f030`–`f032` (~0.75s)
  - TTY `f033`
  - อาการที่เห็นคือ **logo → ดำ ~0.75s → TTY** (ไม่ใช่ logo กระพริบซ้ำ)
- TMC/TMS/TMV runtime บน target: **blocked**
  - serial shell ค้างหลังเริ่ม TMC server (automation)
  - TMC source test 2/2 ผ่าน
- TMC app archive ถูก repack ด้วย `desktopEnvironment` แล้ว
  → build 41 เพื่อให้ภาพ final มี fix

---

## build 41 — FINAL image (2026-11-23)

- PASS 20/20
- sha256: `5e51cf03772645954a76e8a95eb75a47a7a55cf435f2f02fd04b32fc5b5888dd`
- ตรวจจาก image โดยตรง:
  - TMC archive `repo/apps/tmc-1.0.0.tar.gz` มี `desktopEnvironment` (3 จุด)
  - installer initramfs script: `GRUB_BACKGROUND` = 0 ครั้ง
  - `UseSimpledrm=1` = 1 ครั้ง
  - `amd|intel) gpu_initramfs_drivers=()` = B simpledrm-only

### ยังไม่ได้ทำ/ยืนยัน
- TMC/TMS/TMV runtime บน target (serial automation ค้าง)
- Server flicker: มีหลักฐาน logo → ดำ ~0.75s → TTY แต่ยังไม่แก้
- วัด Plymouth จริงบน N100/AMD

---

## Runtime tests via boot-time systemd oneshot (build 41 VM target)

### TMC opening server-backed apps
หลักฐานจาก `/root/tmc-runtime.log` (ดึงจาก image):
```
LAUNCH TMF.desktop   tmf   200 {"ok":true,...}
LAUNCH TMG.desktop   tmg   200 {"ok":true,...}
LAUNCH TML.desktop   tml   200 {"ok":true,...}
LAUNCH TMS.desktop   tms   200 {"ok":true,...}
LAUNCH TMSSH.desktop tmssh 200 {"ok":true,...}
LAUNCH TMT.desktop   tmt   200 {"ok":true,...}
LAUNCH TMV.desktop   tmv   422 {"error":"exited with code 1: error: no accessible AMD or Intel VA-API render node was found"}
```
- **6/7 เปิดได้** ผ่าน TMC (Wayland env fix ทำงาน)
- TMV ต้องมี AMD/Intel VA-API; บน VM (llvmpipe) จึงปฏิเสธอย่างชัดเจน
- TMC server ถูกเริ่มด้วย `env -u WAYLAND_DISPLAY` เพื่อพิสูจน์ว่า `desktopEnvironment()` เติมให้

### TMS KMS
```
/sys/class/drm/card1-Virtual-1/status=connected
{"backend":"drm-kms","displays":[]}
```
- VM มี DRM card/virtio-gpu แต่ broker ไม่มี display ที่ capture ได้
- เป็นข้อจำกัดของ virtual GPU; ต้องทดสอบบน AMD RX6600 / Intel N100 จริง

### TMV server/export
```
health {"ok":true,...}
project {"id":...}
import {... "id":..., "hasVideo":true ...}
save {"saved":true,...}
export {"jobId":"job_..."}
status {"status":"failed","error":"[VAAPI ...] Failed to initialise VAAPI connection ... /dev/dri/renderD128 ..."}
```
- server/health/project/import/save ทำงาน
- export ล้มเพราะไม่มี VA-API hardware (คาดไว้บน VM)
- บน AMD/Intel จริงต้องทดสอบซ้ำ

### ไฟล์/สคริปต์ที่ใช้
- `/opt/tmos-rt/run.sh` (boot oneshot)
- `/opt/tmos-rt/launch.mjs` (TMC API launches)
- `/opt/tmos-rt/tmv-run.sh`, `/opt/tmos-rt/tmv-test.mjs`
- unit: `/etc/systemd/system/tmos-rt.service`

---

## Server profile Plymouth → getty flicker (fixed)

### Symptom
Installed Server profile: logo (~2.4 s) → fully black (~0.6–0.75 s) → `test login:`.

### Root cause
- `getty@.service` is `After=plymouth-quit-wait.service`; Plymouth quits (restores
  text mode) **before** agetty paints, so the VT is blank until agetty writes.
- Early hypothesis (missing font / `Image.Text("SERVER")`) was wrong: the caption
  renders correctly (`server41-vt2/f019.png`).
- A naive `After=getty@tty1` on `plymouth-quit` deadlocked boot: getty still
  waited for `plymouth-quit-wait`, which waits for Plymouth to exit, which now
  waited for getty. `multi-user.target` stayed held back forever.

### Fix (server profile only)
- Mask `plymouth-quit-wait.service` (`/etc/systemd/system/... -> /dev/null`).
- `getty@tty1.service.d/10-tmos-vt.conf`:
  ```
  [Unit]
  After=
  After=systemd-user-sessions.service getty-pre.target rc-local.service

  [Service]
  TTYReset=no
  TTYVTDisallocate=no
  ```
- `plymouth-quit.service.d/20-tmos-server-text.conf`:
  ```
  [Unit]
  After=getty@tty1.service

  [Service]
  ExecStartPre=/bin/sleep 1.5
  ExecStart=
  ExecStart=-/usr/bin/plymouth quit
  ```
  `20-...` sorts after `10-tmos-retain-splash.conf` and overrides the
  workstation `--retain-splash`: for a text console the VT must return to text
  mode, otherwise the retained splash keeps the console in graphics mode and
  the login prompt never appears (observed on build 44's fresh install).
- Also fixed `/var/lib/tmos` mode `0700 -> 0755`: the test user could not traverse
  it, so `tmsystem.service` failed every 3 s with
  `EACCES: permission denied, mkdir '/var/lib/tmos/tmsystem'` (seen in the
  installed server journal).

### Variants tested on the installed disk (frame captures)
| variant | result |
|---|---|
| stock | logo f019–030, black f031–033, prompt f034 (~0.6 s gap) |
| After=getty, TTYReset=no, plain quit, unmasked | boot deadlock (3+ min, splash stays) |
| + mask quit-wait | logo, 3 black frames, prompt (~0.6 s) |
| + `ExecStartPre=/bin/sleep 1.5` | logo, **1 black frame (~60 ms)**, prompt |
| TTYReset=yes + retain + sleep | console corrupted (`^[[25;80R`) — rejected |

Final frame evidence with 60 ms sampling (`server43b-frames-fast`):
```
f046 SHOW (logo)
f133 SHOW (logo)
f134 BLACK (single transition sample, 59 ms)
f135 SHOW (login prompt)
f160: TMOS (Time Mini OS) 1.0.0 / Kernel ... / test login:
```

The only remaining black is the single VT mode-switch refresh (~60 ms), i.e. one
frame at 60 Hz; there is no multi-frame black gap.

### Final release verification (build 45)
- Image sha256 `897a9fe1ee5218f2c277cdfca8f4b38fde42ab3138e73720b832e57d90cb5d0b`, 20/20 build steps PASS.
- Fresh Server install from that image (installer 15/15), installed root contains:
  - getty drop-in `TTYReset=no`, `TTYVTDisallocate=no`, `After=` reset
  - `20-tmos-server-text.conf`: `After=getty@tty1`, `ExecStartPre=/bin/sleep 1.5`,
    plain `plymouth quit` (overrides `--retain-splash`)
  - `plymouth-quit-wait.service -> /dev/null`
  - `/var/lib/tmos` mode `0755`
- 60 ms frame capture on the installed root:
  ```
  f068–f138 logo
  f139 black (single ~59 ms sample)
  f140 login prompt
  PASS: logo -> login prompt with no visible black gap (max 1 sample)
  ```
- tmsystem: no `EACCES`, no failed service in a 55 s diagnostic boot.

---

## Build 45 runtime re-validation (VM) + RX 6600

### VM target from build 45
- TMC launches by desktop ID: TMF/TMG/TML/TMS/TMT/TMSSH return 200; TMV returns 422
  (`no accessible AMD or Intel VA-API render node`).
- Running processes: TMF, TMG, TML, TMT, TMSSH (server + UI).
- TMS server exits: `TMS failed to start: No accessible supported VA-API render node was found.`
- TMS KMS broker: `{"backend":"drm-kms","displays":[]}` (virtio-gpu).
- TMV: health/project/import/save PASS; export fails with libva/VAAPI error.
- Conclusion: TMS and TMV are GPU-encode apps; a VM without AMD/Intel VA-API
  cannot run them. Five of seven apps work in the VM.

### Real RX 6600 encode (TMOS stack)
- Extracted `tmos-amd-mesa` 26.2.6 from `output/TMOS/packages/tmos-amd-mesa.rpm`.
- Ran the TMOS ffmpeg from the build-45 root via its own loader with
  `LIBVA_DRIVER_NAME=radeonsi` on `/dev/dri/renderD128`:
  ```
  VAAPI driver: Mesa Gallium driver 26.2.6 for AMD Radeon RX 6600
                (radeonsi, navi23, ACO, DRM 3.64)
  VAProfileH264High / VAEntrypointEncSlice
  30 frames encoded; Exiting with exit code 0
  ```
- TMV server export against the same stack: `status=done`,
  `1920x1080@60 h264 High + AAC, 2.0 s, 159982 bytes`.
