# TD Phase M1 — Bring-up

สถานะ: **กำลังทำ** — ชั้นซอฟต์แวร์เสร็จ + **ด่าน QEMU (llvmpipe) ผ่านแล้ว (2026-12-11)**
(DRM/KMS enumerate+selection, ADDFB2 + SETCRTC modeset + PAGE_FLIP + vblank wait +
flip state machine, scanout modifier/PRIME/fb + **dumb-buffer fallback**, Vulkan ICD
dlopen + instance + device/queue + VkImage tiling DRM modifier + dmabuf export, evdev
decode/scan + keymap US/Thai Kedmanee + UTF-8, seat state machine + VT ioctls, probes,
compositor bring-up + modeset/page-flip)
ตอนนี้ enumerate เจอ connector จริงและไปถึง `ADDFB2` สำเร็จ **และบน QEMU/virtio-gpu
ขึ้นจอได้จริง** (`Virtual-1 1280x800@75`, `SETCRTC` สำเร็จ + page-flip/vblank ผ่าน;
Vulkan dmabuf export ใช้ import เข้า virtio-gpu ไม่ได้ (ENODEV) จึงตกไปที่ dumb buffer)
เหลือเฉพาะด่านฮาร์ดแวร์จริง: ขึ้นจอ AMD RX 6600 (ต้องเป็น **DRM master** — GNOME ครองจอ
`/dev/dri/card1` อยู่), input จริง (สิทธิ์อ่าน `/dev/input`), TTY switch, Intel N100
(`TakeControl`/`Inhibit`/signals พร้อมแล้ว; ASan/leak ผ่าน)
อ้างอิง: แผนหลักข้อ 4.4 · [README เฟส](README.md) · ต่อจาก [M0](M0-foundations.md)

## เป้าหมาย (Goal)

ให้ TD ขึ้นจอได้จริง 1 จอด้วยเส้นทาง **KMS (ioctl) + Vulkan-rendered dmabuf + page-flip (dlopen ICD)** พร้อมรับ input และจัดการ session ผ่าน logind

## ขอบเขต (In scope)

- `libtd-render`: DRM/KMS (ioctl เอง), enumerate connector/CRTC, mode set
- จัดสรร scanout buffer ด้วย Vulkan `VK_EXT_image_drm_format_modifier` → export dmabuf (`VK_EXT_external_memory_dma_buf`) → `ADDFB2` → page-flip
- Vulkan: **dlopen ICD ตรง** (`libvulkan_radeon`/`libvulkan_intel`/`libvulkan_lvp`) ผ่าน `vk_icdGetInstanceProcAddr`
- วาดฉากทดสอบ (solid color / gradient) + vsync
- `libtd-input`: อ่าน evdev (`/dev/input/event*`), จัดการปุ่ม/ล้อ/เมาส์ (mt protocol)
- `libtd-input`: seat + logind (DRM master acquire/release), TTY switch
- `td-compositor` (main เปล่า): ประกอบทั้งหมดให้ขึ้นจอ

## ไม่รวม (Out of scope)

- Wayland client protocol (M2)
- UI/shell (M4)

## สิ่งที่ต้องมีก่อน (Prerequisites)

- M0 ผ่าน (โครง + libtd-core + libtd-config)
- ICD ของ Mesa อยู่บนเครื่องทดสอบ (tmesa/RADV/ANV/llvmpipe)

## งาน (Tasks)

- [x] DRM: enumerate resources, เลือก connector/CRTC, เลือก mode (raw ioctl, ไม่ใช้ libdrm)
- [x] DRM: mode set / page-flip — ADDFB2 builder, `SETCRTC` modeset, `PAGE_FLIP` ioctl, vblank wait, flip state machine + modeinfo มีแล้ว (pure+tests); **ตั้งค่าจริงบนจอ QEMU/virtio-gpu สำเร็จ** (จอจริงยังเหลือ)
- [x] Vulkan: dlopen ICD ตรง (`vk_icdGetInstanceProcAddr`) + เลือก candidate
- [x] Vulkan: instance, enumerate physical device, graphics queue family + memory type, logical device+queue (จริงบน ICD radeon/lvp)
- [x] จัดสรร image: `VkImage` tiling=DRM format modifier, export dmabuf (`vkGetMemoryFdKHR`), PRIME fd→GEM, `td_kms_fb` (จริงบน ICD radeon/lvp)
- [x] `ADDFB2` + `SETCRTC` + `PAGE_FLIP` + vblank wait: ต่อครบในโค้ด/compositor และ **ยืนยันบน QEMU/virtio-gpu แล้ว** (Vulkan dmabuf export import ไม่ได้ ENODEV → native dumb buffer); จอจริงยังเหลือ
- [x] evdev: open/scan devices + decode; ปุ่ม/ล้อ/mt ยังเหลือ
- [x] XKB-free keymap: ตาราง US + **Thai Kedmanee** (ตรงกับ `xkb/symbols/th` "basic") + UTF-8 encoder (pure+tests)
- [~] seat: pure acquire/release/pause/resume state machine + VT ioctl wrappers + **logind glue** (`td_seat_logind_acquire/release/inhibit`: TakeControl→acquire, fd close→release) + **signal pump** (`td_seat_logind_pump`: PrepareForSleep/Lock/Unlock → pause/resume) ทำแล้ว; live arbitration ยังเหลือ
- [~] logind transport: D-Bus **wire codec** + **live Unix-socket transport** (address parse, EXTERNAL auth, message framing, `td-dbus-probe` Hello สำเร็จกับ session/system bus จริง) + **array/dict/variant marshalling** + **Manager queries** (`CanSuspend`/`CanPowerOff`/`ListSessions` ผ่าน system bus จริง) + **`TakeControl`/`Inhibit` พร้อม SCM_RIGHTS fd passing** + **signal subscription** (`AddMatch` + decode `PrepareForSleep`/`Session.Lock`/`Unlock`, AddMatch จริงบน system bus สำเร็จ) ทำแล้ว
- [x] ASan/leak run: `make asan` ผ่านทุก 37 tests (detect_leaks=1) และจับ stack-buffer-overflow จริงใน `test-evdev` แล้วแก้
- [x] probe tool: `td-render-probe` (`--list`/`--icd`/`--vk`/`--scanout`), `td-input-probe` (`--list`/`--read`/`--keymap`)
- [x] ทดสอบ QEMU (llvmpipe) เป็นด่านแรก — `tools/qemu-m1-guest.sh` (บูตเคอร์เนลโฮสต์ + virtio-gpu + lavapipe แบบไม่ต้อง root)

## ผลส่งมอบ (Deliverables)

- `td-compositor` ที่ขึ้นจอวาดฉากทดสอบได้
- probe tool: `td-render-probe`, `td-input-probe`

## เกณฑ์ผ่าน (Definition of Done)

- [ ] ขึ้นจอ วาดภาพ 60 Hz บน **AMD RX 6600**
- [ ] ขึ้นจอ บน **Intel N100**
- [x] ขึ้นจอ บน **QEMU (llvmpipe)** — `Virtual-1 1280x800@75` modeset (`SETCRTC`) + page-flip/vblank ผ่านผ่าน native dumb-buffer path (`tools/qemu-m1-guest.sh`)
- [x] รับ input จากคีย์บอร์ด/เมาส์ได้ — QEMU installed image: `td-compositor --evdev` เปิด `/dev/input` 6/6, QMP ส่ง virtio-tablet click + virtio-keyboard `g`/Enter → compositor → wl_seat → shell เปิด Overview + search + launch (`make m8-desktop` 25 checks, `make td-full-desktop` 27 checks); บนโฮสต์ `/dev/input/*` ยังติดสิทธิ์
- [ ] สลับ TTY ไป-กลับได้ ไม่ค้าง (DRM master คืนถูกต้อง)
- [~] ไม่มี leak (valgrind/ASan บน QEMU) และ FD ปิดครบ — `make asan` บนโฮสต์ 66/66 สะอาด; ยังไม่ได้รัน ASan ใน guest

## การทดสอบ/หลักฐาน (Tests & evidence)

- บันทึก GPU/driver/render node จริงต่อเครื่อง (ห้ามยึด card1/renderD128 จากเครื่องเดิม)
- unit test: modifier negotiation, ADDFB2, evdev parsing (fixture)
- hardware test แยกจาก fixture อย่างชัดเจน

### ด่าน QEMU (llvmpipe) — ผ่าน (2026-12-11)

`tools/qemu-m1-guest.sh` บูตเคอร์เนลของโฮสต์ใน QEMU (`q35`, `virtio-gpu-pci`,
`-display none`) ด้วย initramfs ขนาดเล็กที่ประกอบขึ้นเอง **โดยไม่ต้อง root**
(คัดลอก bash + dynamic loader/libs, โมดูล `virtio_dma_buf`+`virtio-gpu`, lavapipe ICD
และไบนารี TD) แล้วรัน bring-up เป็น PID 1

หลักฐาน (เสมือนจริง — guest ไม่มีการ์ดจริง ใช้ virtio-gpu + Mesa llvmpipe):

```
[m1] insmod virtio_dma_buf ok
[m1] insmod virtio-gpu ok
[m1] /dev/dri: card0 renderD128
/dev/dri/card0: 1 connector(s), 1 crtc(s)
  output Virtual-1 id=41 crtc=40 1280x800@75
ICD candidates: OK libvulkan_lvp.so
  libvulkan_lvp.so  scanout image OK: fourcc=0x34325241 stride=7680 fd=11
td-compositor 0.1.0 bring-up
drm: /dev/dri/card0 output Virtual-1 1280x800@75 -> modeset+pageflip path available
vulkan: libvulkan_lvp.so instance OK, 1 physical device(s)
  device OK (graphics family 0)
input: 4 device(s), 4 openable
scanout: PRIME import into DRM failed (No such device)
scanout: native KMS dumb-buffer path
scanout: dumb fb=47 for Virtual-1 1280x800@75; setting mode
scanout: page-flip completed (user_data=1)
```

**root cause:** lavapipe สร้าง scanout image + export dmabuf ได้ (`fd=11`) แต่ PRIME
import เข้า virtio-gpu ล้มด้วย `ENODEV` — llvmpipe เป็น software device ที่ไม่ได้ผูก
กับ DRM device จริง จึงเพิ่ม **fallback native KMS dumb buffer** ใน `libtd-render`
(`td_kms_dumb_create`/`_map`/`_destroy` — `CREATE_DUMB`/`MAP_DUMB`/`DESTROY_DUMB`)
ให้ `td-compositor` เติม gradient ลง dumb buffer 2 บัฟเฟอร์ → `ADDFB2` → `SETCRTC`
→ page-flip ไปอีกบัฟเฟอร์ (ตรงกับความเสี่ยง "llvmpipe ไม่รองรับ modifier" ที่คาดว่าจะ
ใช้ fallback dumb buffer)

ข้อจำกัด: นี่คือ modeset + page-flip/vblank บน GPU **เสมือน** — ยังไม่ใช่หลักฐานว่า
พิกเซลบนจอจริงถูกต้อง หรือ 60 Hz บนจอจริง

### บั๊ก enumeration/PRIME ที่บล็อก "ขึ้นจอ" — แก้แล้ว (2026-12-11)

บนเครื่องทดสอบจริง (AMD RX 6600 / amdgpu `1002:73FF`, จอต่อ **DP-1** และ **HDMI-A-1**)
`td-render-probe` และ `td-compositor` เดิมรายงาน **0 connector** และ "no drivable
connected output" ทั้งที่ `/sys/class/drm/card1-DP-1/status` = connected เจอ 3 บั๊กจริง:

1. **`td_drm_enumerate` GETCONNECTOR ครั้งที่สองล้มด้วย EFAULT** — `GETCONNECTOR`
   รอบแรกคืน `count_encoders`/`count_props` (เช่น 1) แต่ pointer ของ list เป็น NULL
   แล้วเราใช้ struct เดิมยิงรอบสองเพื่อดึง mode → เคอร์เนลพยายาม copy encoder/property
   list ไป NULL → `EFAULT` → connector ทุกตัวถูกข้าม (`libtd-render/src/td-drm.c`)
   แก้: ยิงรอบสองด้วย request ใหม่ที่ขอเฉพาะ mode
2. **ค่าสถานะ connection สลับกัน** — `td-drm.h` นิยาม `DISCONNECTED=1, CONNECTED=2`
   แต่ DRM UAPI จริงคือ `CONNECTED=1, DISCONNECTED=2` → connector ที่ต่อจริงถูกมองว่า
   "หลุด" แก้ให้ตรง UAPI + เพิ่ม assertion ใน `test-drm.c`
3. **`struct drm_prime_handle` เรียงฟิลด์ผิด** — เรานิยาม `{fd, handle, flags}` แต่ UAPI
   คือ `{handle, flags, fd}` → `PRIME_FD_TO_HANDLE` อ่าน fd ผิดออฟเซต → PRIME import
   ล้มเสมอ (สแกนเอาต์เป็นไปไม่ได้) แก้ลำดับ + `_Static_assert(fd @ offset 8)`

บวกกับเติมชื่อ connector (`DP-1`, `HDMI-A-1`) จาก type+type_id (เดิมว่าง)

หลักฐาน (ฮาร์ดแวร์จริง, ยังไม่ modeset):

```
$ td-render-probe --list
/dev/dri/card1: 4 connector(s), 5 crtc(s)
  output DP-1 id=462 crtc=436 1920x1080@60

$ td-render-probe --scanout
  libvulkan_radeon.so  scanout image OK: fourcc=0x34325241 stride=7680 fd=3

$ td-compositor            # bring-up (ไม่ master จึงไม่ทับจอผู้ใช้)
drm: /dev/dri/card1 output DP-1 1920x1080@60 -> modeset+pageflip path available
scanout: fb=508 for DP-1 1920x1080@60; setting mode
scanout: SETCRTC failed (no display driven)   # ← รอปล่อย DRM master
```

`SETCRTC` ล้มเพราะ GNOME (`gnome-shell` PID ถือ `/dev/dri/card1`) เป็น DRM master อยู่ —
นี่คือจุดที่ต้องมีจอว่าง/ผู้ใช้ปล่อยจอจริง ๆ (ไม่บังคับชิง master ตามกฎข้อ 7)

ข้อจำกัดที่เหลือ (ต้องมีผู้ใช้/ฮาร์ดแวร์):
- modeset + page-flip 60 Hz บนจอจริง (ต้องได้ DRM master — ตอนนี้ GNOME ครองอยู่)
- input จากคีย์บอร์ด/เมาส์ (`/dev/input/event*` เป็นของ root; ผู้ใช้ยังเปิดไม่ได้)
- Intel N100 (เครื่องคนละเครื่อง)

หมายเหตุ: ด่าน QEMU/llvmpipe ด้านบนผ่านแล้ว (ดูหัวข้อ "ด่าน QEMU (llvmpipe)" ข้างต้น)

## ความเสี่ยง (Risks)

| ความเสี่ยง | บรรเทา |
|---|---|
| llvmpipe ไม่รองรับ modifier/extension ที่ต้องใช้ | เริ่ม linear buffer ก่อน, fallback dumb buffer (**ทำแล้ว** — QEMU/virtio-gpu PRIME import ล้ม `ENODEV` → dumb-buffer modeset + page-flip ผ่าน) |
| dlopen ICD แล้ว dispatch/instance ผิด | single-GPU target, ทดสอบทีละ ICD |
| logind/DRM master ชนกับ GDM ที่ยังอยู่ | ระหว่างพัฒนาใช้ TTY แยก; cutover ที่ M8 |
