# TD Phase M2 — Wayland server

สถานะ: **เสร็จ** (2026-12-14) — DoD ผ่านใน QEMU/llvmpipe (ยังไม่ทดสอบจอจริง)
อ้างอิง: แผนหลักข้อ 4.3 · [README เฟส](README.md) · ต่อจาก [M1](M1-bringup.md)

## เป้าหมาย (Goal)

ทำให้ `td-compositor` เป็น Wayland compositor ที่รับ client ได้ และ **เปิด Chromium (`--ozone-platform=wayland`) ได้** เป็นด่านพิสูจน์ว่า protocol ครบพอสำหรับแอปหลัก (TMB)

## ขอบเขต (In scope)

- `libtd-wayland`: protocol glue (`wayland-scanner`), helper สำหรับ server
- protocols ขั้นต่ำ: `wl_compositor`, `wl_shm`, `wl_seat`, `wl_output`, `xdg-shell`, `linux-dmabuf`, `presentation-time`
- surface/role, buffer import (shm + dmabuf), commit/damage, frame callback
- input dispatch ไป client (keyboard/pointer/touch)
- `xdg-decoration`, `viewporter`, `fractional-scale-v1`, `single-pixel-buffer`, `cursor-shape`
- `xdg-output` (logical output geometry/identity ที่ Chromium ใช้ enumerate จอ)
- `zwp_primary_selection_device_manager_v1` (middle-click paste)
- `xdg_activation_v1` (โอน focus ผ่าน token)
- `zwp_pointer_constraints_v1` (lock/confine pointer) + `zwp_relative_pointer_manager_v1` (relative motion)

## ไม่รวม (Out of scope)

- WM policy เต็ม (M3), UI shell (M4)

## สิ่งที่ต้องมีก่อน (Prerequisites)

- M1 ผ่าน (ขึ้นจอ + input + session)
- มี Chromium ที่ผูก Wayland (TMB ปัจจุบัน) ไว้ทดสอบ

## งาน (Tasks)

- [x] สร้าง `wl_display` + event loop ผูกกับ epoll ของ libtd-core (`td_wl_server_create`/`attach`/`dispatch`/`flush`; เทสต์ client จริงต่อเข้ามา roundtrip สำเร็จ)
- [x] implement `wl_compositor`/`wl_surface`/`wl_region` (`td-wl-core.c`; client จริงสร้าง surface/region + commit สำเร็จ)
- [x] `wl_shm` (buffer pool) (`wl_shm`+`wl_shm_pool`+`wl_buffer`, mmap read-only, buffer refcount; client สร้าง pool/buffer + commit ได้)
- [x] `linux-dmabuf` protocol import (`zwp_linux_dmabuf_v1` v3; `create`/`create_immed` + validation ด้วย `DMA_BUF_IOCTL_SYNC`) — **ยังไม่** import เข้า Vulkan/GPU sampling
- [x] `wl_seat` (keyboard+pointer) + `wl_output` → ส่ง event ให้ client (`td-wl-input.c`; client จริงได้ keymap + รับ key/motion; touch ยังไม่โฆษณา; broadcast เมื่อยังไม่มีหน้าต่าง แล้วเปลี่ยนเป็น focus routing เมื่อมี toplevel ที่ map)
- [x] `xdg-shell` (toplevel/popup) + positioner (`td-wl-xdg.c`; generated จาก `protocols/xdg-shell.xml`; client จริงทำ toplevel configure/ack + commit และ positioner/popup configure สำเร็จ + ping/pong)
- [x] `presentation-time` (`wp_presentation` v1: `feedback` → `presented`/`discarded`; `td_wl_server_presentation_use_scanout` + `td_wl_server_presentation_page_flipped` ทำให้ feedback ที่ค้างจาก commit มี buffer ถูก **defer** แล้วตอบด้วย kernel vblank timestamp/refresh จาก `td_scanout_target`; headless ยังใช้ synthetic 60 Hz) + `frame-callback` (`wl_callback.done` ตอน commit) — ยังไม่ผูก vblank จริง
- [x] `xdg-decoration` (`zxdg_decoration_manager_v1` v1: `get_toplevel_decoration` → `set_mode`/`unset_mode` → `configure`; ตอบ `client_side` เสมอเพราะยังไม่มี server-side decoration) + `viewporter` (`wp_viewporter` v1: `get_viewport` → `set_source`/`set_destination` + validation) — generated จาก `protocols/xdg-decoration-unstable-v1.xml` และ `protocols/viewporter.xml`
- [x] `fractional-scale` (`wp_fractional_scale_manager_v1` v1: `get_fractional_scale` → `preferred_scale`, emulate 1.0x = 120/120) + `single-pixel-buffer` (`wp_single_pixel_buffer_manager_v1` v1: `create_u32_rgba_buffer` → 1×1 solid `wl_buffer`) — generated จาก `protocols/fractional-scale-v1.xml` และ `protocols/single-pixel-buffer-v1.xml`
- [x] `cursor-shape` (`wp_cursor_shape_manager_v1` v1: `get_pointer` → `wp_cursor_shape_device_v1.set_shape` + validation `invalid_shape`; เก็บ shape ล่าสุด ยังไม่มี cursor render จริง) — generated จาก `protocols/cursor-shape-v1.xml` (ต้อง vendor `protocols/tablet-unstable-v2.xml` ด้วยเพราะ interface อ้าง `zwp_tablet_tool_v2`)
- [x] แสดงหน้าต่าง client หลายใบพร้อมกัน + focus routing (`td-wl-window.c`: toplevel ที่ commit buffer กลายเป็น window ใน scene, จัดแบบ cascade, stacking bottom→top, keyboard focus ที่ window บนสุด, pointer motion แบบ enter/leave ตาม window ใต้ cursor, คลิก = raise + focus; ยังไม่ composite พิกเซลจริง)
- [x] GPU compositing core ใน `libtd-render` (`td-vkcomp.c`: transfer-only Vulkan — import dmabuf (`VK_EXT_image_drm_format_modifier`, LINEAR), อัปโหลด shm ผ่าน staging buffer, blit bottom→top ลง output BGRA8 แล้วอ่านกลับ; `td_vkcomp_frame_pixel` คืน `0xRRGGBBAA`)
- [x] compositing ของ window scene ใน `libtd-wayland` (`td-wl-composite.c`: retain buffer ที่ commit, สร้าง layer ต่อ window แล้วเรียก `td_vkcomp_render`, เก็บ frame ไว้ให้อ่าน pixel; `deps` เพิ่ม `libtd-render`; GPU จริง RADV)
- [x] core `wl_subcompositor`/`wl_subsurface` (`td-wl-subsurface.c`: `get_subsurface` + `set_position`/`place_above`/`place_below`/`set_sync`/`set_desync` + validation `bad_surface`/`bad_parent`; เก็บ placement/z-order/sync; **ยังไม่** composite pixel ของ child เข้า parent) — interface มาจาก core protocol ของ libwayland ไม่ต้อง generate XML เพิ่ม
- [x] import dma-buf จาก client เข้า GPU compositor โดยไม่ copy ผ่าน CPU (`test-wayland-composite-dmabuf.c`: client จริงส่ง dma-buf ผ่าน `zwp_linux_dmabuf_v1`, compositor import เป็น `VkImage` แล้ว blit + readback, pixel ตรงกับสีของ client) — ปิด DoD ข้อ "import dmabuf จาก client สำเร็จ"
- [x] core `wl_data_device_manager` (clipboard/selection) (`td-wl-data-device.c`: `create_data_source`/`get_data_device` + `wl_data_source.offer/set_actions` + `wl_data_device.set_selection` (broadcast offer+mime+selection ไปยัง device อื่น) + `wl_data_offer.accept/receive` ที่ forward เป็น `wl_data_source.send` — โอนข้อมูลจริงผ่าน pipe) — interface มาจาก core protocol ของ libwayland
- [x] `td-compositor` โหมด `--serve [--socket NAME]` ที่รับ client จริง (ติดตั้ง global ทั้งหมดที่รองรับ + `wl_data_device_manager`, ผูก loop, SIGINT/SIGTERM shutdown, รายงานจำนวน client) — เดิม main เป็น bring-up dry run เท่านั้น; เทสต์ end-to-end รัน **โปรแกรมจริง** แล้วให้ libwayland-client จริงต่อเข้ามา bind ครบ 19 globals
- [x] `xdg-output` (zxdg_output_manager_v1 v3) (`td-wl-xdg-output.c`: `get_xdg_output` → `zxdg_output_v1` ส่ง logical_position (0,0) + logical_size (1920×1080) + name `TD-1` + description; `done` ส่งเฉพาะ v1/v2 ไม่ส่งใน v3; interface generate จาก `protocols/xdg-output-unstable-v1.xml`) — Chromium ใช้ enumerate จอ
- [x] `zwp_primary_selection_device_manager_v1` (middle-click paste) (`td-wl-primary-selection.c`: `create_source`/`get_device` + source.offer + device.set_selection (broadcast offer+mime+selection ไปยัง device อื่น) + offer.receive ที่ forward เป็น source.send — โอนข้อมูลจริงผ่าน pipe; ไม่มี DnD/action; interface generate จาก `protocols/primary-selection-unstable-v1.xml`)
- [x] `xdg_activation_v1` (`td-wl-activation.c`: `get_activation_token` → `xdg_activation_token_v1` (set_serial/set_app_id/set_surface/commit → `done(token)`); `activate(token, surface)` ตรวจ token แบบใช้ครั้งเดียว แล้ว raise+focus หน้าต่างเป้าหมาย (เส้นทางเดียวกับ click-to-focus); token ที่ไม่รู้จัก/ใช้แล้วถูกเพิกเฉยตามสเปก; interface generate จาก `protocols/xdg-activation-v1.xml`)
- [x] `zwp_pointer_constraints_v1` + `zwp_relative_pointer_manager_v1` (`td-wl-pointer-constraints.c`: `lock_pointer`/`confine_pointer` มีผลทันที (ส่ง `locked`/`confined`), `zwp_locked_pointer_v1`/`zwp_confined_pointer_v1`; `get_relative_pointer` → `zwp_relative_pointer_v1`; ตอน lock อยู่จะ **ระงับ `wl_pointer.motion`** แต่ยังส่ง `relative_motion` (delta จริง), ตอน confine อยู่จะ **clamp พอยน์เตอร์ให้ติดกับ surface** ที่เข้าไป, strip อัตโนมัติเมื่อ surface ตาย; interface generate จาก `protocols/pointer-constraints-unstable-v1.xml` และ `protocols/relative-pointer-unstable-v1.xml`)
- [x] scanout ของ frame ที่ composite แล้ว (`libtd-render/src/td-scanout.c`: `td_scanout_target_open` = enumerate card + เลือก output/mode + dumb buffer 2 ใบ (XRGB8888) + ADDFB2 + SETCRTC; `td_scanout_target_present` = แปลง BGRA8 row→XRGB8888, page flip + `td_kms_wait_flip`; `td-compositor --serve --scanout [--card PATH]` composite ผ่าน `td_vkcomp` ทุก 16 ms เมื่อ commit เปลี่ยน แล้ว flip ขึ้นจอ; `td-wl_server_composited_pixels` เปิด frame ให้ scanout) — fixture/​QEMU เท่านั้น ยังไม่ผ่าน DRM master บนเครื่องจริง
- [x] drag-and-drop (`td-wl-data-device.c`: `wl_data_device.start_drag` เปิด session จริง — เลือก `wl_data_device` ของหน้าต่างใต้ pointer แล้วสร้าง `wl_data_offer` + ส่ง `enter`/`motion`/`leave`/`drop`; source ได้ `target`/`action`/`dnd_drop_performed`/`dnd_finished`/`cancelled`; ปล่อยปุ่ม = drop ถ้ามี target ไม่งั้น cancel; offer ไม่ถูกทำลายฝั่ง server กลาง session เพื่อไม่ให้ id ถูก reuse ก่อน client ปล่อย; drag icon ถูกเก็บแต่ยังไม่ composite) — interface มาจาก core protocol ของ libwayland

## ผลส่งมอบ (Deliverables)

- [x] `td-compositor` ที่รับ client ได้จริง (`--serve` โหมด; พิสูจน์ด้วย `test-compositor-serve.c` ที่ exec โปรแกรมจริง + client จริง bind ครบทุก global) — `--serve --scanout` page-flip frame ที่ composite แล้วขึ้น KMS (QEMU/virtio-gpu + lavapipe ผ่าน; เครื่องนี้ GNOME ถือ DRM master)
- [x] ชุด integration test: EGL client (เทียบเท่า `weston-simple-egl`) + TMB Chromium 155 บน QEMU (`--serve --scanout`); `weston-terminal` ยังไม่ทำ

## เกณฑ์ผ่าน (Definition of Done)

- [x] `weston-simple-egl` แสดงและ animate ได้ — ใช้ client เทียบเท่า `tools/qemu-egl-client.c` (EGL Wayland + GLES2 บน Mesa llvmpipe) เพราะเครื่องไม่มีแพ็กเกจ weston: QEMU 30 เฟรม animated + `presented=1` จาก vblank จริง + 3 page flips
- [x] **Chromium (`--ozone-platform=wayland`) เปิดหน้าต่างและแสดงผลได้** — TMB
  Chromium 155 ใน QEMU/virtio-gpu+lavapipe: 1 window, 51 commits,
  42 page flips กับ `td-compositor --serve --scanout` (TMB รันเป็น uid 1000
  ผ่าน `tools/qemu-runas.c`, `--disable-gpu`, software path)
- [x] Chromium รับ input ได้ — `td-compositor --inject-input` ส่ง pointer
  motion/click + key A + Ctrl+W เข้าโฟกัสผ่าน `td_wl_server_seat_*` (ทุกครั้ง
  `motion=1 button=1/1 key=1/1`); หลัง Ctrl+W หน้าต่าง TMB ปิดเอง
  (`window gone after Ctrl+W`) = renderer ประมวลผลคีย์จริง ไม่มี protocol error
- [x] import dmabuf จาก client สำเร็จ (ไม่ต้อง copy ผ่าน CPU) — client จริงส่ง dma-buf ผ่าน `zwp_linux_dmabuf_v1`, compositor import เป็น `VkImage` (LINEAR) แล้ว blit บน GPU; พิสูจน์ด้วย `test-wayland-composite-dmabuf` (ยังใช้ dma-buf จาก udmabuf ไม่ใช่ gbm/EGL ของ GPU client)
- [x] ไม่มี protocol error / FD leak เมื่อ client ปิด — `test-wayland-integration-leak` (3 client จริง + teardown) และ QEMU guest (probe 3 ครั้ง, compositor fd 17→17)

## การทดสอบ/หลักฐาน (Tests & evidence)

- ตรวจ protocol ด้วยการรัน client มาตรฐาน
- unit/fixture: buffer import, seat mapping, xdg-surface lifecycle
- บันทึก Chromium version + flags ที่ใช้ทดสอบ

### หลักฐานที่ทำแล้ว (slice 27 — Chromium รับ input)

- `td-compositor --serve --inject-input`: หลังมีหน้าต่าง map จะส่ง pointer
  motion + click, key A press/release ทุก 700 ms 6 รอบ และรอบสุดท้ายส่ง
  **Ctrl+W** (`td_wl_server_seat_key` 29/17) เข้าโฟกัส; log
  `inject: motion=1 button=1/1 key=1/1 ctrl_w=...` และเมื่อหน้าต่างหายหลัง
  Ctrl+W จะ log `inject: window gone after Ctrl+W (client processed the key)`
- `td-compositor --serve` log ชื่อหน้าต่างเมื่อเปลี่ยน (`window title "...")`)
  และรายงาน client/window/commit ทุก transition
- fixture (host, compositor headless + TMB): injection ส่งถึง 1 keyboard/pointer
  ทุกครั้ง, หลัง Ctrl+W client ตัดการเชื่อมต่อ (window 0), ไม่มี protocol error
- QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m2-input.log`): TMB map 1 window,
  21 commits, 13 flips; inject 6 รอบสำเร็จ; `window gone after Ctrl+W` →
  `chromium gate: PASS (mapped window, commits+flips, Ctrl+W input processed)`
- `make verify` exit 0: 27 modules, **217 tests**, `check-deps: OK (32
  artifacts)`

หมายเหตุ: ยังไม่ทดสอบบนจอจริง (GNOME ถือ DRM master) และ weston-terminal
ยังไม่มีใน guest

### หลักฐานที่ทำแล้ว (slice 26 — TMB Chromium บน QEMU)

- `tools/qemu-m1-guest.sh`: stage TMB closure แบบ minimal (tmb-bin, pak,
  icudtl, snapshots, ANGLE/SwiftShader, fonts, en-US locale, crashpad handler)
  + `copy_deps`, เพิ่ม `/etc/passwd`/`group`/`machine-id`, helper
  `tools/qemu-runas.c` (setuid ไป uid/gid 1000 เพราะ TMB ไม่ยอมรันเป็น root),
  รันกับ `td-compositor --serve --scanout` โดยตั้ง
  `XDG_RUNTIME_DIR=/tmp/tmbrt` + `WAYLAND_DISPLAY=wayland-td-tmb`,
  `--ozone-platform=wayland --no-sandbox --disable-gpu`, profile ที่เขียนได้
  (umask 000) และตรวจ gate จาก log ของ compositor ว่ามี `1 window(s)`
- `td-compositor --serve` status line: รายงาน `client(s), window(s), commit(s)`
  ทุกครั้งที่เปลี่ยน (ใช้เป็นหลักฐานว่า client map หน้าต่างจริง)
- fixture (เครื่องพัฒนา, compositor headless): TMB รันค้างได้ 20s, server เห็น
  **1 window, 58 commits** (ไม่มี protocol error)
- QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m2-tmb-final.log`):
  `1 client(s) connected, 1 window(s), 2 commit(s)` → เมื่อปิด
  `0 client(s) ..., 51 commit(s)` และ `42 page flip(s)`; gate:
  `chromium gate: PASS (mapped window + commits + flips)`
- warning ที่ไม่ทำให้ล้ม: `MESA-EGL ... /dev/dri permission denied` (uid 1000
  ไม่มีสิทธิ์ render node แต่ `--disable-gpu` ใช้ shm), dbus ไม่มี bus,
  xkbcommon ไม่มี `/usr/share/X11/xkb` — หน้าต่างยัง map และ flip ได้
- `make verify` exit 0: 27 modules, **217 tests**, `check-deps: OK (32
  artifacts)` (ไม่มีการเปลี่ยน module ใน slice นี้)
- ยังไม่ทดสอบ: Chromium รับ input, Chromium บนจอจริง (GNOME ถือ DRM master),
  และ weston-terminal

### หลักฐานที่ทำแล้ว (slice 25 — real EGL/Wayland client บนจอ)

- `tools/qemu-egl-client.c` (ใหม่, weston-simple-egl style): เชื่อมต่อ
  `td-compositor --serve`, map xdg_toplevel 320×240, สร้าง EGL Wayland window
  surface (`eglGetPlatformDisplayEXT`/`eglCreatePlatformWindowSurfaceEXT`
  fallback ไป eglGetDisplay/eglCreateWindowSurface), GLES2 clear สีไล่ 30 เฟรม
  ด้วย `eglSwapBuffers` (commit ทุกเฟรม), ขอ `wp_presentation` feedback ก่อน
  swap แรกและต้องได้ `presented`; exit 0 เฉพาะ frames ครบ + presented + ไม่มี
  protocol error; พิมพ์ GL_RENDERER/frames
- `tools/qemu-m1-guest.sh`: build client จาก source ด้วย wayland-scanner
  (xdg-shell + presentation-time) + pkg-config egl/wayland-egl/glesv2, stage
  binary + deps + Mesa `swrast_dri.so`/`libEGL_mesa`/glvnd json/libgallium,
  export `LIBGL_DRIVERS_PATH=/usr/lib64/dri` + `MESA_LOADER_DRIVER_OVERRIDE=llvmpipe`,
  รันกับ compositor `--serve --scanout` แล้วรายงาน rc + flip count
- fixture (เครื่องพัฒนา, compositor headless): `egl-client: GL_RENDERER=llvmpipe
  (LLVM 22.1.8, 256 bits) ... frames=20/20 presented=1 protocol_error=0` rc=0
- QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m2-egl7.log`): `Virtual-1 1280x800@75`
  → `egl-client: frames=30/30 presented=1 protocol_error=0` rc=0,
  `scanout: 3 page flip(s)` — client EGL บนจอ QEMU จริง
- `make verify` exit 0: 27 modules, **217 tests**, `check-deps: OK (32
  artifacts)` (client นี้อยู่นอก module artifacts จึงไม่ถูก link เข้า TD)
- เครื่องจริง (AMD RX 6600): ไม่รันบนจอจริงเพราะ GNOME ถือ DRM master;
  หลักฐานจอจริงยังเป็น QEMU ตามที่บันทึก

หมายเหตุ: Mesa ใน guest พิมพ์ warning `failed to create dri2 screen` /
`ZINK: failed to load libvulkan.so.1` แล้ว fallback ไป llvmpipe สำเร็จ;
Chromium end-to-end ยังเหลือ

### หลักฐานที่ทำแล้ว (slice 24 — integration + FD-leak gate)

- `libtd-wayland/tests/test-wayland-integration-leak.c` (ใหม่): server ติดตั้ง
  global ครบชุด แล้วรัน client จริง 3 ตัวพร้อมกัน —
  target (shm + presentation + DnD drop), source (shm + wl_data_source +
  start_drag), GPU (shm หรือ dma-buf ผ่าน `/dev/udmabuf` + presentation);
  parent ย้าย pointer เข้า target, ทำ drop จริง, pump loop + รายงาน
  `presentation_page_flipped`; ตรวจ client ทุกตัว `wl_display_get_error()==0`
  และ exit 0, drag drop/finished=1, presented ≥2, window/data object = 0
  หลัง client ออก, และ **`/proc/self/fd` 12 → 12**
- แก้บั๊กที่ gate นี้เจอ: `td_wl_dnd_offer_destroyed()` ถูกเรียกตอน
  `wl_client_destroy` แล้วพยายาม post `dnd_finished`/`leave` กลับไปยัง client
  ที่กำลังถูกทำลาย → segfault ใน `wl_resource_post_event`; ตอนนี้ถ้า offer กับ
  source เป็น client เดียวกัน (หรือ device กำลังตาย) จะเคลียร์ state เงียบ ๆ
  ไม่ post event
- `libtd-wayland/probe/td-wayland-probe.c` (ใหม่): client จริงสำหรับ QEMU —
  map xdg toplevel + shm, ขอ presentation feedback, รอ `presented`, ตรวจ
  protocol error และพิมพ์ nsec/refresh/fd
- `tools/module-build.sh`: probe binary ใช้ `test-pkgconfig` (เช่น
  libwayland-client) ได้ โดยไม่ link เข้า library
- `td-compositor/tests` เดิม + `test-scanout` ยังผ่าน; `make verify` exit 0:
  27 modules, **217 tests**, `check-deps: OK (32 artifacts)`
- fixture: `libtd-wayland` 29 PASS ×5 (รวม integration + dnd หลังแก้ crash)
- QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m2-it.log`): `--serve --scanout` →
  probe 3 ครั้งได้ `ok presented nsec=... refresh=13333333` (75 Hz จริง) rc=0
  ทุกครั้ง, compositor fds **17 → 17**, `4 page flip(s)`, `integration gate:
  PASS` — client commit → composite → KMS flip → presented ครบวงจร
- เครื่องจริง (GNOME ถือ DRM master): ยังไม่ทดสอบ scanout; fixture/QEMU
  เป็นหลักฐาน ไม่เคลมฮาร์ดแวร์จริง

หมายเหตุ: weston-simple-egl และ Chromium end-to-end ยังไม่ทำ; integration
gate นี้ครอบ shm/dma-buf/presentation/DnD และ FD leak ใน QEMU แล้ว

### หลักฐานที่ทำแล้ว (slice 23 — presentation-time บน vblank จริง)

- `libtd-render/src/td-kms.{h,c}`: `td_kms_wait_flip_time()` คืน kernel vblank
  timestamp (CLOCK_MONOTONIC ns จาก `drm_event_vblank` tv_sec/tv_usec);
  `td_kms_wait_flip()` เดิมเรียกตัวใหม่ด้วย NULL
- `libtd-render/src/td-scanout.{h,c}`: target เก็บ `last_flip_ns` จาก wait,
  `td_scanout_target_last_flip_ns`/`_refresh_ns`/`_vrefresh` และ pure
  `td_scanout_refresh_ns(vrefresh)` (0 → 60 Hz fallback)
- `libtd-wayland`: `td_wl_server_presentation_use_scanout` เปิดโหมด defer;
  feedback จาก commit ที่มี buffer ถูกย้ายไป `presentation_pending` แทนการยิง
  synthetic ทันที; `td_wl_server_presentation_page_flipped(tv_nsec, refresh, seq)`
  ตอบ `presented` ให้ทุก feedback ที่ค้างด้วยค่า vblank จริงแล้ว destroy
  resource (commit ไม่มี buffer ยัง `discarded` ทันที); getter
  `td_wl_server_presentation_vblank_count`
- `td-compositor/src/main.c`: เมื่อ `--scanout` เปิด target สำเร็จ →
  `presentation_use_scanout`; หลัง page-flip สำเร็จทุกครั้ง →
  `presentation_page_flipped(last_flip_ns, refresh_ns, flip_count)` และพิมพ์
  Hz/refresh ตอนเปิด
- `libtd-wayland/tests/test-wayland-presentation-scanout.c` (ใหม่, client จริง):
  feedback + commit buffer ยัง**ไม่ได้** presented; เรียก `page_flipped`
  (1234 s / 567890123 ns / 16666667 ns / seq 7) → client ได้ `presented` ค่าตรง
  เป๊ะ (รวม flags VSYNC), last_presentation ตรง, vblank count = 1; commit แบบ
  detach → `discarded`; teardown สะอาด
- `libtd-render/tests/test-scanout.c`: เพิ่ม refresh helper (60→16666666,
  75→13333333, 0→16666667) + NULL getters
- fixture: `test-wayland-presentation-scanout` PASS ×5; `libtd-wayland` 28 PASS;
  `libtd-render` 8 PASS; `make verify` exit 0: 27 modules, **216 tests**,
  `check-deps: OK (31 artifacts)`
- QEMU/virtio-gpu + lavapipe (จริงใน guest, `/tmp/qemu-m2-pres.log`):
  `scanout: 1280x800 on Virtual-1 (75 Hz, 13333333 ns refresh)` →
  `first page flip` → `1 page flip(s)` rc=0
- เครื่องจริง (GNOME ถือ DRM master): ยัง exit 3 `no drivable output (rc=-3)`
  — ไม่แย่ง master, ไม่เคลมผลจอจริง

หมายเหตุ: guest ยังไม่มี Wayland client ที่ขอ feedback จึงพิสูจน์เฉพาะฝั่ง
timestamp ต่อ flip (fixture พิสูจน์ defer/presented ด้วย client จริงแยกกัน)

### หลักฐานที่ทำแล้ว (slice 22 — composited frame → KMS page-flip)

- `libtd-render/src/td-scanout.{h,c}`: `td_scanout_target` (ใหม่) —
  `open` เปิด card → `td_drm_enumerate`/`choose_output` → dumb buffer 2 ใบ
  (CREATE_DUMB+MAP_DUMB, XRGB8888) → `td_kms_addfb2` → `td_kms_set_crtc`;
  `present` แปลง BGRA8 (bytes B,G,R,A) เป็น XRGB8888 ทีละ row, เคลียร์ขอบดำ,
  `td_kms_page_flip(EVENT)` + `td_kms_wait_flip` แล้วสลับ front buffer; getters
  width/height/output/flip_count. Pure helpers: `td_scanout_pitch`
  (overflow guard) + `td_scanout_convert_row`
- `libtd-render/probe/td-scanout-probe.c` (ใหม่): `--card PATH --flips N`
  present สีแดง/เขียว/น้ำเงิน N ครั้ง, exit 0 เฉพาะเมื่อ flip สำเร็จจริง
- `libtd-wayland`: `td_wl_server_composited_pixels()` คืน BGRA8 + size/stride
  ของ frame ล่าสุด (สำหรับ scanout)
- `td-compositor/src/main.c`: `--serve --scanout [--card PATH]` — เปิด target
  (ถ้าไม่ระบุ card จะไล่ `/dev/dri/card0..9`), `td_loop_add_timer(16 ms)` →
  composite `td_wl_server_composite(w,h)` เมื่อ `commit_count` เปลี่ยน →
  `td_scanout_target_present`; รายงาน first flip และจำนวน flip ตอน shutdown;
  เปิดไม่ได้ = exit 3 (ไม่ serve แบบครึ่ง ๆ)
- `libtd-render/tests/test-scanout.c`: เพิ่ม pure tests (pitch/overflow,
  BGRA→XRGB สีตรง, NULL guards, open path ที่ไม่มีอยู่จริง, NULL handle getters)
- `td-compositor/tests/test-compositor-serve.c`: เพิ่มเคส exec จริง
  `--serve --scanout --card /nonexistent/...` ต้อง exit 3
- fixture: `test-scanout` PASS, `test-compositor-serve` (3 tests) PASS;
  `libtd-render` 8 PASS, `td-compositor` 3 PASS; `libtd-wayland` 27 PASS ×5
- `make verify`: 27 modules, **215 tests PASS**, `check-deps: OK (31 artifacts)`
- QEMU gate (จริงใน guest, `tools/qemu-m1-guest.sh`): `Virtual-1 1280x800@75`
  → `td-scanout-probe ... flips=3` (rc=0); `td-compositor --serve --scanout`
  → `scanout: first page flip on Virtual-1 1280x800` + `1 page flip(s)` (rc=0)
- เครื่องพัฒนาจริง (AMD RX 6600, GNOME ถือ DRM master):
  `td-compositor --serve --scanout` → `scanout found no drivable output
  (rc=-3); is another display server DRM master?` exit 3 — **ไม่มีการแย่ง
  DRM master** และไม่เคลมว่าขึ้นจอจริง

หมายเหตุ: ยังไม่ restore mode เดิมตอน exit, `wp_presentation` ผูก vblank จริงแล้ว
เมื่อ `--scanout` (headless ยัง synthetic), scanout เป็น CPU copy ลง dumb buffer
(ไม่ได้ flip Vulkan image โดยตรง) และยังไม่มี Chromium end-to-end

### หลักฐานที่ทำแล้ว (slice 21 — drag-and-drop)

- `libtd-wayland/src/td-wl-internal.h`: `struct td_wl_drag` (source/origin/icon/
  target/offer/position/accepted mime/action) + `struct td_wl_data_offer.is_drag`
  + counter fields (`dnd_enters/motions/leaves/drops/finished/cancels/actions`)
  + hooks `td_wl_dnd_motion`/`_button`/`_offer_destroyed`/`_strip_surface`
- `libtd-wayland/src/td-wl-data-device.c`: offer creation refactored into
  `data_offer_create(dev, source, is_drag)` (selection + DnD share it);
  `start_drag` เปิด session ที่ตำแหน่ง pointer ปัจจุบัน; `dnd_enter` หา
  `wl_data_device` ของ client ที่เป็นเจ้าของหน้าต่างใต้ pointer แล้วสร้าง offer
  + ส่ง `data_offer`/mime/`source_actions` + `enter`; `td_wl_dnd_motion` ส่ง
  `motion` และสลับ target (`leave` ตัวเก่า); `td_wl_dnd_button` ตอนปล่อยปุ่มส่ง
  `drop` + `dnd_drop_performed` (มี target) หรือ `cancelled` (ไม่มี);
  `wl_data_offer.finish` → `dnd_finished` + `action`; `accept` → source
  `target`; `set_actions` เจรจา action จาก mask ร่วม (COPY/MOVE/ASK) แล้วส่ง
  `action` ทั้งสองฝั่ง; source/origin/icon ตาย = cancel ก่อน resource ถูก free
- `libtd-wayland/src/td-wl-input.c`: motion path เรียก `td_wl_dnd_motion`;
  button path เรียก `td_wl_dnd_button` ก่อน routing ปกติ (drag กินปุ่ม)
- `libtd-wayland/src/td-wl-core.c`: surface destroy → `td_wl_dnd_strip_surface`
- public API (`td-wayland.{c,h}`): `td_wl_server_drag_start_count`/
  `_enter_count`/`_motion_count`/`_leave_count`/`_drop_count`/`_finished_count`/
  `_cancel_count`/`_action_count`, `td_wl_server_drag_info` (`td_wl_drag_info`)
- `libtd-wayland/tests/test-wayland-dnd.c` (ใหม่, real integration, 2 client
  จริง): source child เริ่ม drag ด้วย `wl_data_source` ("text/plain",
  "text/uri-list", actions COPY|MOVE); parent ย้าย pointer เข้า target →
  target ได้ `enter` + offer (mime ครบ, `source_actions`=3) + เจรจา action =
  COPY; `motion` ถึง target; ปล่อยปุ่ม → `drop`; target `receive` แล้วอ่าน
  `"dnd-payload"` ที่ source เขียนผ่าน `send` ได้จริง แล้ว `finish` → source ได้
  `dnd_finished` + action COPY; drag ที่สองย้ายออกนอกหน้าต่างแล้วปล่อย → source
  ได้ `cancelled`; ตรวจว่า offer/source/device/window ถูกปล่อยหมดเมื่อ client
  ออก
- `libtd-wayland/module.conf`: degrade-note ระบุ DnD จริง (แทน "no DnD")
- `make verify`: **27 modules, 215 tests PASS**, `check-deps: OK (30 artifacts)`
- `make asan`: **รันไม่ได้บนเครื่องนี้** — ไม่มี ASan runtime (gcc ขาด
  `libasan.so.8`, clang ขาด `libclang_rt.asan`); ไม่ใช่ผลจากโค้ดใหม่

หมายเหตุ: ยังไม่ composite drag icon, ไม่มี DnD ระหว่าง seat/ข้าม output และ
`wl_data_source.target` ส่งเฉพาะตอน target `accept` (ไม่ auto เลือก mime)

### หลักฐานที่ทำแล้ว (slice 20 — pointer-constraints + relative-pointer)

- `libtd-wayland/protocols/pointer-constraints-unstable-v1.xml`,
  `protocols/relative-pointer-unstable-v1.xml` (vendored) → generate
  header/private code ที่ build
- `libtd-wayland/src/td-wl-pointer-constraints.c` (ใหม่):
  `zwp_pointer_constraints_v1` (`lock_pointer`/`confine_pointer`/`destroy`;
  validate ว่าเป็น `wl_surface` + post error `ALREADY_CONSTRAINED`),
  `zwp_locked_pointer_v1` (`set_cursor_position_hint`/`set_region`/`destroy`),
  `zwp_confined_pointer_v1` (`set_region`/`destroy`),
  `zwp_relative_pointer_manager_v1` (`get_relative_pointer` — validate
  `wl_pointer`) และ `zwp_relative_pointer_v1` (`destroy`); lock/confine มีผลทันที
  (ส่ง `locked`/`confined`); helper `td_wl_pointer_constraints_strip` ส่ง
  `unlocked`/`unconfined` เมื่อ wl_surface ตาย
- `libtd-wayland/src/td-wl-input.c`: motion path ส่ง `relative_motion` ทุกครั้ง
  (delta จากตำแหน่งก่อนหน้า, 64-bit time split hi/lo); ถ้า lock อยู่ **ระงับ
  `wl_pointer.motion`**; ถ้า confine อยู่ clamp local coord ให้ติดกับ surface
  ที่เข้าไป (แม้ตำแหน่งดิบออกนอกหน้าต่าง)
- `libtd-wayland/src/td-wl-internal.h`: structs
  `td_wl_locked_pointer`/`td_wl_confined_pointer`/`td_wl_relative_pointer` +
  server lists/counters + `td_wl_server_pointer_locked/confined` และ
  `td_wl_server_emit_relative_motion`
- `libtd-wayland/src/td-wayland.{c,h}` + `td-wl-core.c`: list init, public API
  (`install_pointer_constraints`/`install_relative_pointer`, counts/events,
  `td_wl_server_last_relative_motion`) และเรียก strip ตอน surface destroy
- `libtd-wayland/tests/test-wayland-pointer-constraints.c` (ใหม่, real
  integration, command/response handshake): ไม่มี constraint → ได้ motion;
  lock → client ได้ `locked`, motion ถูกระงับ แต่ relative_motion ยังมา
  (dx/dy = 20/15 px ตรงเป๊ะ); release → motion กลับมา; confine → ยิง motion
  ออกนอกหน้าต่างแล้ว client ได้พิกัด clamp เป็น 64,64; cleanup ครบ
- `td-compositor/src/main.c` + `tests/test-compositor-serve.c`: ติดตั้ง/ตรวจ
  `zwp_pointer_constraints_v1` + `zwp_relative_pointer_manager_v1`
  (ตอนนี้ **19 globals**)
- รัน `libtd-wayland` tests 5 ครั้ง: 21 PASS ทุกครั้ง
- `make verify`: **61 tests PASS**; `make asan`: **61/61 PASS** ไม่มี leak

### หลักฐานที่ทำแล้ว (slice 19 — xdg-activation-v1)

- `libtd-wayland/protocols/xdg-activation-v1.xml` (vendored จาก
  `/usr/share/wayland-protocols/staging/xdg-activation/`) → generate
  header/private code ที่ build
- `libtd-wayland/src/td-wl-activation.c` (ใหม่): `xdg_activation_v1`
  (`get_activation_token`/`activate`/`destroy`) และ `xdg_activation_token_v1`
  (`set_serial`/`set_app_id`/`set_surface`/`commit`/`destroy`); `commit` ออก
  token `td-act-N` + `done(token)`; `activate` ตรวจ token ที่ออกไว้
  (single-use, consume ทิ้ง) แล้ว `td_wl_window_raise` + `td_wl_focus_window`
  เป้าหมาย; token ที่ไม่รู้จัก/ใช้แล้วถูกเพิกเฉย
- `libtd-wayland/src/td-wl-internal.h`: structs
  `td_wl_activation_{token,issued,}` + server lists/counters
  (`activation_tokens`/`issued_tokens`/`activations`, seq/created/done/requests)
- `libtd-wayland/src/td-wayland.{c,h}`: list init + public API
  (`td_wl_server_install_activation`,
  `..._activation_token_count`/`..._activation_token_done_count`/
  `..._activation_request_count`, `td_wl_server_last_activation` +
  `td_wl_activation_info`)
- `libtd-wayland/tests/test-wayland-activation.c` (ใหม่, real integration):
  client จริง map 2 toplevel (ตัวสองอยู่บน+โฟกัส), ขอ token ของ surface แรก,
  `activate` → parent ยืนยันว่าหน้าต่างแรกถูกยกขึ้นบน+โฟกัส, last_activation
  token/app_id ถูกต้อง; ยิง token เดิมซ้ำอีกครั้ง → server เพิกเฉย (ไม่เปลี่ยน
  focus); และ cleanup ครบตอน disconnect
- `td-compositor/src/main.c` + `tests/test-compositor-serve.c`: ติดตั้ง/ตรวจ
  `xdg_activation_v1` (ตอนนี้ **17 globals**)
- รัน `libtd-wayland` tests 5 ครั้ง: 20 PASS ทุกครั้ง
- `make verify`: **60 tests PASS**; `make asan`: **60/60 PASS** ไม่มี leak

### หลักฐานที่ทำแล้ว (slice 18 — zwp_primary_selection_device_manager_v1)

- `libtd-wayland/protocols/primary-selection-unstable-v1.xml` (vendored จาก
  `/usr/share/wayland-protocols/unstable/primary-selection/`) → generate
  header/private code ที่ build
- `libtd-wayland/src/td-wl-primary-selection.c` (ใหม่): manager
  (`create_source`/`get_device`/`destroy`), `zwp_primary_selection_source_v1`
  (`offer`/`destroy`), `zwp_primary_selection_device_v1` (`set_selection` =
  กระจาย offer+mime+`selection` ไปยัง device อื่นบน seat เดียวกัน,
  `destroy`), `zwp_primary_selection_offer_v1` (`receive` forward เป็น
  `source.send` แล้วปิด fd / `destroy`) — ไม่มี DnD/action
- `libtd-wayland/src/td-wl-internal.h`: structs
  `td_wl_primary_{source,offer,device}` + server lists/counters +
  `primary_source`/`have_primary_selection`
- `libtd-wayland/src/td-wayland.{c,h}`: list init + public API
  (`td_wl_server_install_primary_selection`,
  `..._primary_{source,device,offer}_count`, `..._primary_receive_count`,
  `..._primary_set_selection_count`, `td_wl_server_primary_selection` +
  reuse `td_wl_selection_info`)
- `libtd-wayland/tests/test-wayland-primary-selection.c` (ใหม่, real
  integration): client จริงสร้าง source offer "text/plain" +
  "text/plain;charset=utf-8", set_selection ผ่าน device หนึ่ง, device ที่สองได้
  offer+mime+selection, เรียก `receive("text/plain", fd)` แล้วอ่านสตริงที่
  source.send ส่งมา; parent ตรวจ live counts + selection + cleanup
- `td-compositor/src/main.c` + `tests/test-compositor-serve.c`: ติดตั้ง/ตรวจ
  `zwp_primary_selection_device_manager_v1` (ตอนนี้ **16 globals**)
- รัน `libtd-wayland` tests 5 ครั้ง: 19 PASS ทุกครั้ง
- `make verify`: **59 tests PASS**; `make asan`: **59/59 PASS** ไม่มี leak

### หลักฐานที่ทำแล้ว (slice 17 — xdg-output / zxdg_output_manager_v1)

- `libtd-wayland/protocols/xdg-output-unstable-v1.xml` (vendored จาก
  `/usr/share/wayland-protocols/unstable/xdg-output/`) → generate server/client
  header + private code ที่ build
- `libtd-wayland/src/td-wl-xdg-output.c` (ใหม่): `zxdg_output_manager_v1`
  (`destroy`/`get_xdg_output` → validate ว่าเป็น `wl_output`) และ
  `zxdg_output_v1` (`destroy`); ตอนสร้างส่ง `logical_position` (0,0),
  `logical_size` (1920×1080), `name` (`TD-1`), `description`; ส่ง `done`
  เฉพาะเมื่อ version < 3 (deprecated ใน v3)
- `libtd-wayland/src/td-wl-internal.h`: `struct td_wl_xdg_output` + server
  fields (`xdg_output_global`, `xdg_outputs` list, counters, last info) +
  `TD_WL_OUTPUT_WIDTH/HEIGHT/NAME/DESCRIPTION` ที่ใช้ร่วมกับ `wl_output` ใน
  `td-wl-input.c` (กันค่าต่างกัน)
- `libtd-wayland/src/td-wayland.{c,h}`: list init + public API
  (`td_wl_server_install_xdg_output`, `td_wl_server_xdg_output_count`,
  `td_wl_server_xdg_output_created_count`, `td_wl_server_last_xdg_output` +
  `td_wl_output_info`)
- `libtd-wayland/tests/test-wayland-xdg-output.c` (ใหม่, real integration):
  client จริง bind `wl_output` + manager v3 → ตรวจ logical 0,0/1920×1080,
  name `TD-1`, description ไม่ว่าง และ **ไม่มี** `done`; manager v2 อีกตัว →
  ได้ `done`; parent ตรวจ live 2 objects + last info + cleanup ตอน disconnect
- `td-compositor/src/main.c` + `tests/test-compositor-serve.c`: ติดตั้ง/ตรวจ
  `zxdg_output_manager_v1` (ตอนนี้ **15 globals**)
- รัน `libtd-wayland` tests 5 ครั้ง: 18 PASS ทุกครั้ง
- `make verify`: **58 tests PASS**; `make asan`: **58/58 PASS** ไม่มี leak

### หลักฐานที่ทำแล้ว (slice 16 — td-compositor `--serve` รับ client จริง)

- `td-compositor/src/main.c`: เพิ่มโหมด `--serve [--socket NAME]` (default
  `$WAYLAND_DISPLAY` หรือ `wayland-td`) — ติดตั้ง global ทั้งหมด
  (`install_globals()`: core, seat, output, xdg, dmabuf, presentation,
  decoration, viewporter, fractional-scale, single-pixel-buffer, cursor-shape,
  data-device; `wl_subcompositor` มาจาก `install_core`), ผูกกับ `td_loop`,
  ติดตั้ง handler SIGINT/SIGTERM เพื่อ shutdown สะอาด, และรายงานจำนวน client
  เมื่อเปลี่ยน; โหมด bring-up เดิมยังอยู่
- `td-compositor/tests/test-compositor-serve.c` (ใหม่, end-to-end): exec
  **โปรแกรม `build/td-compositor --serve` จริง** ใน `XDG_RUNTIME_DIR` ชั่วคราว,
  รอ socket, ต่อด้วย libwayland-client จริง, roundtrip registry แล้วตรวจว่ามี
  global ครบ 14 ตัว, bind `wl_compositor`/`wl_shm` + สร้าง surface/region จริง,
  แล้วส่ง SIGTERM และคาดว่าโปรแกรม exit 0
- `td-compositor/tests` ผ่าน 2 เทสต์; `tools/module-test.sh`/`asan-test.sh`
  export `TD_TEST_MODULE_DIR` เพื่อให้ fixture หา binary ได้
- `td-compositor/module.conf`: `test-pkgconfig = wayland-client` (fixtureのみ)
- รัน `td-compositor` tests 5 ครั้ง: 2 PASS ทุกครั้ง
- `make verify`: **57 tests PASS**; `make asan`: **57/57 PASS** ไม่มี leak

หมายเหตุ: `--serve` รับ client และทำงานครบทุก protocol global แต่ยังไม่
composite/scanout ขึ้นจอจริง และยังไม่มี vblank จริง

### หลักฐานที่ทำแล้ว (slice 15 — core wl_data_device_manager clipboard)

- `libtd-wayland/src/td-wl-data-device.c` (ใหม่): `wl_data_device_manager`
  (`create_data_source`/`get_data_device`/`release`), `wl_data_source`
  (`offer`/`destroy`/`set_actions` + validation `invalid_action_mask`),
  `wl_data_device` (`set_selection` กระจาย `wl_data_offer` + mime + `selection`
  ไปยัง device อื่นบน seat เดียวกัน + validation `used_source`; `start_drag`
  บันทึกแต่ยังไม่เริ่ม DnD; `release`), `wl_data_offer`
  (`accept`/`receive`/`destroy`/`finish`/`set_actions`; `receive` forward เป็น
  `wl_data_source.send` แล้วปิด fd ฝั่ง server)
- `libtd-wayland/src/td-wl-internal.h`: structs `td_wl_data_source`/
  `td_wl_data_offer`/`td_wl_data_device` + lists/counters
- `libtd-wayland/src/td-wayland.{c,h}`: public API
  (`td_wl_server_install_data_device`, `td_wl_server_data_source_count`/
  `_device_count`/`_offer_count`, `td_wl_server_data_receive_count`,
  `td_wl_server_set_selection_count`, `td_wl_server_selection` +
  `td_wl_selection_info`)
- `libtd-wayland/tests/test-wayland-data-device.c` (ใหม่, real integration):
  client จริง offer "text/plain"+"text/html" + set_selection ผ่าน device หนึ่ง;
  device ที่สองได้ `data_offer` + mime ทั้งคู่ + `selection`, เรียก
  `receive("text/plain", fd)` แล้วอ่านสตริงที่ `wl_data_source.send` ส่งมา; parent
  ตรวจ live counts, selection ที่บันทึก, และ object ทั้งหมดถูกปล่อยเมื่อ client
  disconnect
- รัน `libtd-wayland` tests 5 ครั้ง: 17 PASS ทุกครั้ง
- `make verify`: **56 tests PASS**; `make asan`: **56/56 PASS** ไม่มี leak

หมายเหตุ: ทดสอบเฉพาะ selection; DnD ยังไม่เริ่ม session และยังไม่มี
primary-selection (middle-click)

### หลักฐานที่ทำแล้ว (slice 14 — client dma-buf composited on the GPU)

- `libtd-wayland/tests/test-wayland-composite-dmabuf.c` (ใหม่, real integration):
  client จริง bind `wl_compositor` + `zwp_linux_dmabuf_v1` + `xdg_wm_base`, map
  `xdg_toplevel`, commit buffer ที่ storage เป็น dma-buf จริง (memfd → `/dev/udmabuf`
  → ส่งผ่าน `zwp_linux_dmabuf_v1`; 64×64 ARGB8888 stride 256) สีเขียวทึบ; parent
  composite 128×128 ผ่าน `td_vkcomp` (import client dma-buf เป็น `VkImage` ผ่าน
  `VK_EXT_image_drm_format_modifier`, LINEAR) แล้วตรวจว่า pixel `(10,10)`/`(40,40)`
  เป็นสีเขียว, `(120,120)` เป็นดำ; buffer ถูก destroy หลัง composite; skip ถ้าไม่มี
  `/dev/udmabuf` (exit 77) หรือไม่มี ICD (exit 0)
- `test-wayland-composite-dmabuf` รันบน `AMD Radeon RX 6600 (RADV NAVI23)`
  (`software=0`)
- รัน `libtd-wayland` tests 5 ครั้ง: 16 PASS ทุกครั้ง
- `make verify`: **55 tests PASS**; `make asan`: **55/55 PASS** ไม่มี leak

หมายเหตุ: dma-buf มาจาก `/dev/udmabuf` (memfd ที่ CPU มองเห็น) ไม่ใช่ native buffer
ของ GPU client (gbm/EGL); frame ที่ composite ยังอ่านกลับเข้า host memory ไม่ได้
scanout และยังไม่มี display/vblank จริง

### หลักฐานที่ทำแล้ว (slice 13 — core wl_subcompositor / wl_subsurface)

- `libtd-wayland/src/td-wl-internal.h`: `struct td_wl_surface` เพิ่ม role
  `subsurface` + child list `subsurfaces`; `struct td_wl_subsurface` ใหม่
  (child/parent/x/y/sync); `struct td_wl_server` เพิ่ม `subcompositor_global`,
  counters และ last placement; ประกาศ `td_wl_subsurface_strip()`
- `libtd-wayland/src/td-wl-subsurface.c` (ใหม่): implementation table ของ
  `wl_subcompositor` (`get_subsurface`) + `wl_subsurface`
  (`destroy`/`set_position`/`place_above`/`place_below`/`set_sync`/`set_desync`);
  validation `bad_surface` (surface มี role แล้ว / sibling ไม่ถูกต้อง) และ
  `bad_parent` (self/descendant).  Public API: `td_wl_server_install_subcompositor()`,
  `td_wl_server_subsurface_count()`, `td_wl_server_subsurface_position_count()`,
  `td_wl_server_subsurface_place_count()`, `td_wl_server_last_subsurface()`,
  `td_wl_subsurface_strip()`
- `libtd-wayland/src/td-wl-core.c`: `surface_resource_destroy()` เรียก
  `td_wl_subsurface_strip()`; `install_core()` ติดตั้ง subcompositor global ด้วย
- `libtd-wayland/src/td-wayland.{c,h}`: init `srv->subsurfaces` + public API
- `libtd-wayland/tests/test-wayland-subsurface.c` (ใหม่, real integration):
  client จริงสร้าง parent/child surface → `get_subsurface` → `set_position(10,20)`
  → `place_above(parent)` → `set_desync`/`set_sync`; parent ตรวจ counters +
  placement (x/y, sync=1 เพราะ set_sync ทีหลังสุด) และ subsurface หายไปเมื่อ
  client disconnect
- รัน `libtd-wayland` tests 5 ครั้ง: 15 PASS ทุกครั้ง
- `make verify`: **54 tests PASS**; `make asan`: **54/54 PASS** ไม่มี leak
- exports `libtd-wayland`: 92 `td_*` (ใหม่ 6 `td_wl_*subsurface*`), 0 non-td

หมายเหตุ: เก็บ placement/z-order/sync เท่านั้น ยังไม่ composite pixel ของ child
เข้า parent (ยังไม่มี sub-surface rendering path)

### หลักฐานที่ทำแล้ว (slice 12 — compositing the window scene)

- `libtd-wayland/module.conf`: เพิ่ม `libtd-render` ใน `deps` (NEEDED มี
  `libtd-render.so.1`)
- `libtd-wayland/src/td-wl-internal.h`: `struct td_wl_window` เก็บ buffer ที่
  commit ล่าสุด (`buffer`); `struct td_wl_server` เก็บ `td_vkcomp`, frame ล่าสุด,
  counter และ timestamp; ประกาศ `td_wl_buffer_ref()`
- `libtd-wayland/src/td-wl-core.c`: `td_wl_buffer_ref()` (เพิ่ม refcount)
- `libtd-wayland/src/td-wl-window.c`: retain buffer ตอน commit / drop ตอน
  surface destroy (คง shm mmap + dma-buf fd ไว้ให้ compositor)
- `libtd-wayland/src/td-wl-composite.c` (ใหม่): `td_wl_server_composite()` สร้าง
  layer ต่อ window (bottom→top) — SHM จาก pool mmap, DMABUF จาก plane fd, SOLID
  จากสี single-pixel — แล้วเรียก `td_vkcomp_render()`; getters:
  `td_wl_server_composited_pixel()` (`0xRRGGBBAA`),
  `td_wl_server_composite_count()`/`_time_ns()`/`_device()`/`_is_software()`;
  คืน `TD_ERR_NOTFOUND` เมื่อไม่มี ICD
- `libtd-wayland/src/td-wayland.c`: `td_wl_server_destroy()` คืน frame + ทำลาย
  `td_vkcomp`
- `libtd-wayland/tests/test-wayland-composite.c` (ใหม่, real integration):
  client จริง 2 ตัว (shm แดง/น้ำเงิน) → composite 128×128 → ตรวจสีของแต่ละ
  window, overlap = window บนสุด, background ดำ, คลิก window ล่างแล้ว raise +
  จุดซ้อนทับเปลี่ยนเป็นสีของ window ที่ถูก raise; skip ถ้าไม่มี ICD
- `test-wayland-composite` รันบน `AMD Radeon RX 6600 (RADV NAVI23)`
  (`software=0`)
- รัน `libtd-wayland` tests 5 ครั้ง: 14 PASS ทุกครั้ง
- `make verify`: **53 tests PASS**; `make asan`: **53/53 PASS** ไม่มี leak
- exports `libtd-wayland`: 86 `td_*` (ใหม่ 6 `td_wl_server_composite*`), 0 non-td

หมายเหตุ: target เป็น BGRA8 frame บน host (อ่านกลับด้วย `vkCmdCopyImageToBuffer`)
ยังไม่ใช่ scanout buffer; client ใช้ shm (slice 11 test ครอบ dma-buf import จริง)
และยังไม่มี display/vblank จริง

### หลักฐานที่ทำแล้ว (slice 11 — Vulkan transfer compositor)

- `libtd-render/src/td-vkcomp.h` + `td-vkcomp.c` (ใหม่): compositor แบบ
  transfer-only บน ICD ที่ dlopen (ไม่ link libvulkan)
  - layer: SHM อัปโหลดผ่าน host staging buffer (`vkCmdCopyBufferToImage`);
    DMABUF import เป็น `VkImage` (`VK_EXT_external_memory_dma_buf` +
    `VK_EXT_image_drm_format_modifier`, LINEAR); SOLID เป็นภาพ 1×1 ที่ clear
  - composition: clear output BGRA8 → `vkCmdBlitImage` ทีละ layer
    (bottom→top) → `vkCmdCopyImageToBuffer` ลง host-coherent buffer
  - output เป็น BGRA8 (แบบเดียวกับ wl_shm ARGB8888 / DRM AR24);
    `td_vkcomp_frame_pixel()` คืน `0xRRGGBBAA`
  - public API: `td_vkcomp_create`/`destroy`/`device_name`/`is_software`,
    `td_vkcomp_render`, `td_vkcomp_frame_size`/`pixels`/`pixel`/`free`, และ
    pure `td_vkcomp_clip_rect`/`shm_vk_format`/`drm_vk_format`
- `libtd-render/tests/test-vkcomp.c` (ใหม่): ตรวจ pure helper แล้ว composite
  64×64 จาก 2 shm + 1 solid + real udmabuf
- แก้บั๊กตอน bring-up:
  - fixture udmabuf ต้องใช้ stride 256 เพราะ RADV LINEAR ต้องการ pitch 256;
    เดิม 128 ทำให้ dma-buf เล็กกว่าที่ RADV ต้องการ blit อ่านเกินขอบเขตแล้วทำให้
    command buffer ที่เหลือ (รวม readback copy) ถูกทิ้งทั้งก้อน
  - output image เปลี่ยนเป็น BGRA8 ให้ตรงกับ source เพื่อให้ blit
    เป็น same-format (เดิม RGBA8 ทำให้ format ไม่ตรงกัน)
  - ย้ายจุดตรวจ blue-only จาก (20,20) → (20,10) เพราะ dma-buf layer
    คลุม (0,20)-(32,52)
  - `tests/aux/vk_mock2.c`: แก้ลำดับฟิลด์ memory-properties ให้ตรง Vulkan จริง
    (`types[]` ก่อน `memory_heap_count`)
- `test-vkcomp` รันบน device จริง `AMD Radeon RX 6600 (RADV NAVI23)`
  (`software=0`) ตรวจ pixel ถูกต้อง
- รัน module tests 5 ครั้ง: 8 PASS ทุกครั้ง
- `make verify`: **52 tests PASS**, `check-deps: OK (21 artifacts)`
- `make asan`: **52/52 PASS** ไม่มี leak (เพิ่ม `tools/lsan.supp` +
  `tools/asan-test.sh` เพื่อ suppress allocation ครั้งเดียวของ ICD ที่ dlopen
  ซึ่งเป็นของ driver ไม่ใช่ libtd)
- exports `libtd-render`: 54 `td_*` (ใหม่ 12 `td_vkcomp_*`), 0 non-td

หมายเหตุ: พิสูจน์ pixel บน GPU ด้วย udmabuf สังเคราะห์ ยังไม่ใช่ dma-buf จาก
client จริง และยังไม่มี display/vblank จริง; ขั้นถัดไปคือผูก buffer ที่ commit
เข้ากับ `td_vkcomp` ใน `libtd-wayland`

### หลักฐานที่ทำแล้ว (slice 10 — multi-window scene + focus routing)

- `libtd-wayland/src/td-wl-window.c` (ใหม่): toplevel ที่ commit buffer
  กลายเป็น window ใน scene
  - จัดวางแบบ cascade (offset 32px ต่อใบ, wrap ทุก 8 ใบ), เก็บ app_id/title
    จาก xdg_toplevel, ขนาดจาก buffer ล่าสุด
  - stacking bottom→top; commit ใหม่ raise window ขึ้นบนสุด
  - keyboard focus ตาม window บนสุด (`td_wl_focus_window` ส่ง
    `wl_keyboard.enter`/`leave` ตาม client)
  - pointer motion: หา window บนสุดใต้จุด (`td_wl_window_at_point`) แล้วส่ง
    `wl_pointer.enter`/`leave`/`motion` (พิกัด local ของ window)
  - pointer button: press = raise + focus (click-to-focus) แล้วส่ง button
    เฉพาะ client ของ window นั้น
  - เมื่อยังไม่มี window ที่ map จะคงพฤติกรรม broadcast เดิม (ไม่กระทบ
    fixture ของ seat/output)
- public API เพิ่ม: `td_wl_server_window_count`, `td_wl_server_window_info`,
  `td_wl_server_window_at`, `td_wl_server_seat_pointer_button`,
  `td_wl_server_pointer_enter_count`, `td_wl_server_pointer_leave_count`,
  `td_wl_server_focus_change_count`
- `libtd-wayland/test-wayland-windows` (fixture, client จริง 2 process):
  แต่ละ child map xdg_toplevel + shm buffer แล้วรอบนับ key; parent ตรวจว่า
  - มี 2 window, ขนาด 64×64, cascade offset 32px, app_id ตรง, window บนสุด
    focused
  - `window_at(40,40)` = window บนสุด, จุดเฉพาะของใบล่าง = ใบล่าง
  - key ไปถึง client ของ window ที่ focus เท่านั้น (คืน 1)
  - motion เข้า/ออก window ทำให้ pointer enter/leave นับถูก (2/1) และ focus
    คงเดิม
  - คลิกใบล่าง → raise + focus ใบนั้น (focus change = 3), window_at เปลี่ยน
    ตาม stacking, key ไปที่ client ใหม่
- `make verify`: **51 tests PASS**, `check-deps: OK (21 artifacts)`
- `make asan`: **51/51 PASS**, ไม่มี leak
- exports `libtd-wayland`: 79 `td_*`, 0 non-td; NEEDED ไม่เปลี่ยน
- รัน fixture ซ้ำ 5 ครั้ง: 13 PASS ทุกครั้ง

หมายเหตุ: เป็น scene model + input routing เท่านั้น ยังไม่มีการ composite
พิกเซลลง output (ต้องใช้ GPU sampling/vblank จริงใน slice ถัดไป), ยังไม่มี
popup placement/subsurface และไม่มีการส่ง keyboard leave เมื่อ window ถูกปิด

### หลักฐานที่ทำแล้ว (slice 9 — cursor-shape: wp_cursor_shape_manager_v1)

- `protocols/cursor-shape-v1.xml` (staging) และ `protocols/tablet-unstable-v2.xml`
  (unstable) คัดลอกจาก `wayland-protocols`; tablet ถูก vendor เพราะ generated
  cursor-shape code อ้าง `zwp_tablet_tool_v2_interface`
- `libtd-wayland/src/td-wl-cursor-shape.c` (ใหม่): global
  `wp_cursor_shape_manager_v1` (โฆษณา v1) → `wp_cursor_shape_device_v1`
  - `get_pointer(wl_pointer)` ตรวจว่าเป็น `wl_pointer` จริงแล้วสร้าง device
    (นับจำนวน); `get_tablet_tool_v2` รับไว้ (seat ไม่โฆษณา tablet จึงไม่ถูกเรียกจริง)
  - `set_shape(serial, shape)`: ตรวจ enum ด้วย
    `WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_ENUM_IS_VALID`; ค่าไม่ถูกต้อง →
    `invalid_shape`; ค่าถูกต้อง → เก็บ shape ล่าสุด + นับ
- public API เพิ่ม: `td_wl_server_install_cursor_shape`,
  `td_wl_server_cursor_shape_device_count`,
  `td_wl_server_cursor_shape_count`, `td_wl_server_last_cursor_shape`
- `libtd-wayland/test-wayland-cursor-shape` (fixture, client จริง): bind
  `wl_seat` → `wl_pointer`, ขอ shape device, `set_shape(0, TEXT=9)` สำเร็จ แล้ว
  `set_shape(0, 0)` (ไม่ถูกต้อง) → server ยิง `invalid_shape` ทำให้ connection ลง
  - parent ยืนยัน device ≥ 1, set ≥ 1, last shape = 9
- `make verify`: **50 tests PASS**, `check-deps: OK (21 artifacts)`
- `make asan`: **50/50 PASS**, ไม่มี leak
- exports `libtd-wayland`: 67 `td_*`, 0 non-td (tablet/cursor interfaces ถูกซ่อน);
  NEEDED ไม่เปลี่ยน

หมายเหตุ: เป็นการ validate + เก็บ shape เท่านั้น ยังไม่มีการ render cursor จริง
และไม่มีการตรวจ serial เทียบกับ pointer enter (ยังไม่มี focus routing)

### หลักฐานที่ทำแล้ว (slice 8 — fractional-scale + single-pixel-buffer)

- `protocols/fractional-scale-v1.xml` และ `protocols/single-pixel-buffer-v1.xml`
  คัดลอกจาก `wayland-protocols` (staging); ใช้ tooling codegen เดียวกัน
- `libtd-wayland/src/td-wl-fractional-scale.c` (ใหม่): global
  `wp_fractional_scale_manager_v1` (โฆษณา v1) → `wp_fractional_scale_v1`
  - `get_fractional_scale(wl_surface)` หนึ่งอันต่อ surface; ถ้าซ้ำ →
    `fractional_scale_exists`
  - ส่ง `preferred_scale(120)` (= 1.0x) ตอนสร้าง object (ยังไม่ผูก output จริง)
  - `td_wl_fractional_scale_strip` เรียกตอน surface ถูกทำลาย
- `libtd-wayland/src/td-wl-single-pixel.c` (ใหม่): global
  `wp_single_pixel_buffer_manager_v1` (v1)
  - `create_u32_rgba_buffer(r,g,b,a)` → `wl_buffer` 1×1 ชนิด
    `TD_WL_BUFFER_SOLID` (เก็บ RGBA แบบ pre-multiplied); ตอน commit จะบันทึกสี
    ผ่าน `td_wl_solid_remember`
- `td-wl-core.c`: `td_wl_buffer_kind` เพิ่ม `SOLID`; commit ของ solid buffer
  ถูกบันทึก; surface destroy เรียก `td_wl_fractional_scale_strip`
- public API เพิ่ม: `td_wl_server_install_fractional_scale`,
  `td_wl_server_fractional_scale_count`, `td_wl_server_last_fractional_scale`;
  `td_wl_server_install_single_pixel_buffer`,
  `td_wl_server_single_pixel_buffer_count`,
  `td_wl_server_last_single_pixel_buffer` (+ `td_wl_solid_buffer_info`)
- `libtd-wayland/test-wayland-fractional-scale` (fixture, client จริง): get
  fractional scale; parent ยืนยัน count ≥ 1, last scale = 120
- `libtd-wayland/test-wayland-single-pixel` (fixture, client จริง): สร้าง
  buffer RGBA(0x11223344,0x55667788,0x99aabbcc,0xddeeff00), attach + commit,
  ได้ `wl_buffer.release`; parent ยืนยัน count ≥ 1 และ last color = ค่าดังกล่าว,
  1×1
- `make verify`: **49 tests PASS**, `check-deps: OK (21 artifacts)`
- `make asan`: **49/49 PASS**, ไม่มี leak
- exports `libtd-wayland`: 63 `td_*`, 0 non-td; NEEDED ไม่เปลี่ยน

หมายเหตุ: scale ที่ส่งเป็นค่าคงที่ 1.0x (ยังไม่มี per-output scale จริง) และ
solid buffer ยังไม่ถูก sample/composite

### หลักฐานที่ทำแล้ว (slice 7 — xdg-decoration + viewporter)

- `protocols/xdg-decoration-unstable-v1.xml` และ `protocols/viewporter.xml`
  คัดลอกจาก `wayland-protocols`; ใช้ tooling codegen เดียวกัน
- `libtd-wayland/src/td-wl-decoration.c` (ใหม่): global
  `zxdg_decoration_manager_v1` (โฆษณา v1) → `zxdg_toplevel_decoration_v1`
  - `get_toplevel_decoration(xdg_toplevel)` ผูกกับ `xdg_surface` (มีได้อันเดียว
    ต่อ toplevel; ถ้าซ้ำ → `already_constructed`)
  - `set_mode`/`unset_mode` → ส่ง `configure(client_side)` เสมอ (ยังไม่มี
    server-side decoration); mode ผิด → `invalid_mode`; toplevel หาย → `orphaned`
  - เมื่อ `xdg_surface` ถูกทำลาย decoration จะถูก orphan (client destroy เองได้)
- `libtd-wayland/src/td-wl-viewporter.c` (ใหม่): global `wp_viewporter` (v1) →
  `wp_viewport`
  - `get_viewport(wl_surface)` หนึ่งอันต่อ surface; ถ้าซ้ำ → `viewport_exists`
  - `set_source(x,y,w,h)` (wl_fixed): ทั้งหมด -1.0 = unset, ค่าลบ/ศูนย์ผิด →
    `bad_value`; `set_destination(w,h)`: -1,-1 = unset, ค่าศูนย์/ลบผิด →`bad_value`
  - เก็บ crop/scale ล่าสุดไว้ให้ compositor/เทสต์อ่าน; `td_wl_viewport_strip`
    เรียกตอน surface ถูกทำลาย
- public API เพิ่ม: `td_wl_server_install_decoration`,
  `td_wl_server_decoration_{count,configure_count}`,
  `td_wl_server_last_decoration_mode`; `td_wl_server_install_viewporter`,
  `td_wl_server_viewport_count`, `td_wl_server_last_viewport`
  (+ `td_wl_viewport_info`)
- `libtd-wayland/test-wayland-decoration` (fixture, client จริง): สร้าง toplevel
  แล้ว bind decoration; `set_mode(client_side)` → `configure(client_side)`,
  `set_mode(server_side)` → fallback `configure(client_side)`,
  `unset_mode` → `configure(client_side)`; parent ยืนยัน decoration ≥ 1,
  configure ≥ 3, mode ล่าสุด = 1 (client_side)
- `libtd-wayland/test-wayland-viewporter` (fixture, client จริง): get viewport,
  `set_source`(8,8,16,16) + `set_destination`(64,64) แล้ว unset ทั้งคู่; parent
  ยืนยัน viewport ≥ 1 และ state ล่าสุดเป็น unset (source = -256, dest = -1)
- `make verify`: **47 tests PASS**, `check-deps: OK (21 artifacts)`
- `make asan`: **47/47 PASS**, ไม่มี leak
- exports `libtd-wayland`: 55 `td_*`, 0 non-td; NEEDED ไม่เปลี่ยน

หมายเหตุ: ตอบ `client_side` เสมอเพราะยังไม่มี server-side decoration จริง —
viewporter เพียง validate + เก็บ state ยังไม่ apply การ crop/scale ตอน composite

### หลักฐานที่ทำแล้ว (slice 6 — presentation-time: wp_presentation)

- `protocols/presentation-time.xml` คัดลอกจาก `wayland-protocols` stable; ใช้
  tooling codegen เดียวกัน
- `libtd-wayland/src/td-wl-presentation.c` (ใหม่): global `wp_presentation`
  (โฆษณา v1) → `wp_presentation_feedback`
  - `feedback(surface)` สร้าง feedback object ผูกกับ `wl_surface` และนับจำนวน
  - `wl_surface.commit` ครั้งถัดไป: ถ้ามี buffer → ส่ง `presented`
    (`tv_sec_hi/lo`, `tv_nsec`, `refresh`, `seq_hi/lo`, `flags=VSYNC`) ด้วย
    `CLOCK_MONOTONIC` + refresh 60 Hz (16666667 ns); ถ้าไม่มี buffer → `discarded`
  - `wl_surface` ถูกทำลายก่อน present → feedback ที่ค้างอยู่ได้ `discarded`
  - feedback interface ไม่มี request จึง destroy ฝั่ง client เป็น local
- `td-wl-core.c`: init `presentation_feedbacks` ตอนสร้าง surface, เรียก
  `td_wl_presentation_on_commit` หลัง commit, และ
  `td_wl_presentation_on_destroy` ตอน surface destroy
- public API เพิ่ม: `td_wl_server_install_presentation`,
  `td_wl_server_presentation_{feedback,presented,discarded}_count`,
  `td_wl_server_last_presentation` (+ `td_wl_presentation_info`)
- `libtd-wayland/test-wayland-presentation` (fixture, client จริง):
  - feedback + attach shm buffer + commit → ได้ `presented` (sec>0, nsec<1e9,
    refresh>0, seq>0, flags=VSYNC)
  - commit ที่ไม่มี buffer → `discarded`
  - สร้าง feedback แล้ว destroy surface ทันที → `discarded`
  - parent ยืนยัน feedback ≥ 3, presented ≥ 1, discarded ≥ 2 และ
    `last_presentation` = refresh 16666667 ns, seq ≥ 1, flags 1
- `make verify`: **45 tests PASS**, `check-deps: OK (21 artifacts)`
- `make asan`: **45/45 PASS**, ไม่มี leak
- exports `libtd-wayland`: 47 `td_*`, 0 non-td; NEEDED ไม่เปลี่ยน

หมายเหตุ: timestamp/refresh เป็น **synthetic** (software pacing 60 Hz) ไม่ได้วัด
จาก vblank จริง — การวัดจริงต้องรอ KMS/page-flip path

### หลักฐานที่ทำแล้ว (slice 5 — linux-dmabuf: zwp_linux_dmabuf_v1)

- `protocols/linux-dmabuf-v1.xml` คัดลอกจาก `wayland-protocols` stable; ใช้
  tooling codegen เดียวกับ xdg-shell (generate ตอน build/test)
- `libtd-wayland/src/td-wl-dmabuf.c` (ใหม่): global `zwp_linux_dmabuf_v1`
  (โฆษณา v3) → `zwp_linux_buffer_params_v1`
  - `add(fd, plane, offset, stride, modifier)` เก็บ fd (libwayland ส่ง
    ownership ให้ handler), ตรวจ plane index/plane set
  - `create` → `created(wl_buffer)` (server-allocated id), `create_immed` →
    wl_buffer ตาม id ที่ client กำหนด
  - validation: format ARGB8888/XRGB8888, จำนวน plane, `stride >= width*4`,
    `offset + stride*height <= size` (lseek) และ probe ว่า fd เป็น dma-buf จริง
    ด้วย `DMA_BUF_IOCTL_SYNC`; ถ้าไม่ใช่ → `failed` (non-fatal)
  - ตอน bind ส่ง format/modifier (LINEAR=0): v3 ใช้ `modifier`, v1/v2 ใช้
    `format`
- `td-wl-core.c`: `td_wl_buffer` รองรับ kind SHM/DMABUF + planes;
  `td_wl_buffer_unref` ปิด fd ของทุก plane; dmabuf ที่ commit ถูกบันทึกผ่าน
  `td_wl_dmabuf_remember`
- public API เพิ่ม: `td_wl_server_install_dmabuf`,
  `td_wl_server_dmabuf_{buffer,failed}_count`, `td_wl_server_last_dmabuf`
  (พร้อม `td_wl_dmabuf_info`/`td_wl_dmabuf_plane`)
- `libtd-wayland/test-wayland-dmabuf` (fixture, client จริง + dma-buf จริงผ่าน
  `/dev/udmabuf`):
  - child สร้าง dma-buf จริงจาก memfd → `UDMABUF_CREATE` แล้วส่ง fd ผ่าน
    Wayland socket (SCM_RIGHTS) ให้ server
  - bind `zwp_linux_dmabuf_v1` v3, ตรวจว่าได้รับ modifier ของ ARGB8888
  - `create` → `created` → attach + commit สำเร็จ
  - plain memfd (ไม่ใช่ dma-buf) → ได้ `failed` (non-fatal)
  - `create_immed` → attach + commit สำเร็จ
  - parent ยืนยัน `dmabuf_buffers >= 2`, `dmabuf_failed >= 1`, และ
    `last_dmabuf` = ARGB8888 64×64, 1 plane, stride 256, offset 0,
    modifier 0, `is_dma_buf == 1`
- `make verify`: **44 tests PASS**, `check-deps: OK (21 artifacts)`
- `make asan`: **44/44 PASS**, ไม่มี leak
- exports `libtd-wayland`: 40 `td_*`, 0 non-td; NEEDED ไม่เปลี่ยน

หมายเหตุ: นี่คือ **protocol-level import + validation** (fd ผ่าน socket + probe
dma-buf จริง) แต่ยังไม่ได้ sample buffer บน GPU/Vulkan และยังไม่มี compositing

### หลักฐานที่ทำแล้ว (slice 4 — xdg-shell: wm_base/surface/toplevel/popup/positioner)

- โครง `protocols/xdg-shell.xml` (คัดลอกจาก `wayland-protocols` stable) +
  tooling: `td_gen_protocols`/`td_protocol_cfiles` ใน `tools/td-module.sh` เรียก
  `wayland-scanner` สร้าง `*-server-protocol.h`, `*-client-protocol.h`,
  `*-protocol.c` ตอน build/test (ไม่ commit โค้ด generated)
- `libtd-wayland/src/td-wl-xdg.c` (ใหม่): globals `xdg_wm_base` (v6) →
  `xdg_positioner`, `xdg_surface` → `xdg_toplevel`/`xdg_popup`
  - `xdg_surface` initial `wl_surface.commit` (ยังไม่ attach buffer) → ส่ง
    toplevel/popup configure ตามด้วย `xdg_surface.configure(serial)`; บังคับ
    `XDG_SURFACE_ERROR_NOT_CONSTRUCTED` (ไม่มี role) และ
    `XDG_SURFACE_ERROR_UNCONFIGURED_BUFFER` (attach buffer ก่อน configure)
  - `ack_configure` ตรวจ serial (`XDG_SURFACE_ERROR_INVALID_SERIAL`)
  - `set_title`/`set_app_id`/min-max size เก็บ; `get_popup` ต้องมี positioner
    ที่ถูกต้อง (`XDG_WM_BASE_ERROR_INVALID_POSITIONER`)
  - `td_wl_server_xdg_ping` ส่ง `xdg_wm_base.ping` ให้ทุก client
- hook ใน `td-wl-core.c`: `surface commit` เรียก `td_wl_xdg_on_commit`;
  `surface destroy` เรียก `td_wl_xdg_strip_role`
- public API เพิ่ม: `td_wl_server_install_xdg`,
  `td_wl_server_xdg_{configure,ack,toplevel,popup,pong}_count`,
  `td_wl_server_xdg_ping`
- `libtd-wayland/test-wayland-xdg` (fixture, client จริง): bind `xdg_wm_base`,
  สร้าง toplevel (title/app_id/min/max) → commit → รับ toplevel + surface
  configure → ack → attach shm buffer + commit → รับ `wl_buffer.release`;
  สร้าง positioner (size/anchor/gravity) + popup → รับ popup + surface
  configure → ack; ตอบ `ping` ด้วย `pong`; parent ยืนยัน configure ≥ 2,
  ack ≥ 2, toplevel ≥ 1, popup ≥ 1, pong ≥ 1
- `make verify`: **43 tests PASS**, `check-deps: OK (21 artifacts)`
- `make asan`: **43/43 PASS**, ไม่มี leak
- exports `libtd-wayland`: 33 `td_*`, 0 non-td (xdg interfaces เป็น hidden);
  NEEDED ไม่เปลี่ยน

### หลักฐานที่ทำแล้ว (slice 3 — input: wl_seat/wl_output)

- `libtd-wayland/src/td-wl-input.c` (ใหม่):
  - `wl_seat` (v5) → `wl_keyboard` + `wl_pointer` (+ `wl_touch` ปฏิเสธด้วย
    `WL_SEAT_ERROR_MISSING_CAPABILITY` เพราะยังไม่โฆษณา touch); bind ส่ง
    `wl_seat.capabilities` (keyboard|pointer) และ `time`→`name` (v2+)
  - `get_keyboard`: สร้าง keyboard + ส่ง `wl_keyboard.keymap` เป็น **XKB_V1 จริง**
    (keymap string ผ่าน fd ที่สร้างครั้งเดียวด้วย `mkstemp`+`unlink`, เก็บไว้ตลอดอายุ
    server) และ `repeat_info` (v4+)
  - `get_pointer`: สร้าง pointer (เป็น event sink; `set_cursor`/`release` รองรับ)
  - `wl_output` (v4): ส่ง `geometry` + `mode` (1920×1080@60,
    CURRENT|PREFERRED) + `scale`/`done` (v2+) + `name` (v4+)
  - input injection API ให้ compositor/libtd-input เรียก:
    `td_wl_server_seat_key` (broadcast `wl_keyboard.key`),
    `td_wl_server_seat_pointer_motion` (`wl_pointer.motion` + `frame` v5+)
  - public API เพิ่ม: `td_wl_server_install_seat`, `td_wl_server_install_output`,
    `td_wl_server_keyboard_count`, `td_wl_server_pointer_count`,
    `td_wl_server_seat_key`, `td_wl_server_seat_pointer_motion`,
    `td_wl_server_key_count`, `td_wl_server_pointer_event_count`,
    `td_wl_server_last_input`
- `libtd-wayland/test-wayland-input` (fixture, client จริง): bind `wl_seat`+
  `wl_output`; ตรวจ capabilities มี keyboard|pointer, ได้ keymap (format XKB_V1,
  อ่าน fd ได้ >0 byte), อ่าน mode 1920×1080 (CURRENT), แล้วรับ key press
  (KEY_A) และ pointer motion ที่ parent inject; ตรวจว่า server เห็น
  keyboard/pointer, ตัวนับ event, `last_input` ตรง, และ object ถูก unlink เมื่อ
  client ปิด
- `make verify`: **42 tests PASS**, `check-deps: OK (21 artifacts)`
- `make asan` (`detect_leaks=1`): **42/42 tests PASS**, ไม่มี leak
- exports `libtd-wayland`: 24 `td_*`, 0 non-td; NEEDED ไม่เปลี่ยน
  (`libtd-core`, `libwayland-server`, `libm`, `libc`)

### หลักฐานที่ทำแล้ว (slice 2 — core protocol: compositor/surface/region/shm)

- `libtd-wayland/src/td-wl-core.c` (ใหม่): globals `wl_compositor` (v4) →
  `wl_surface`/`wl_region`, และ `wl_shm` (v1) → `wl_shm_pool`/`wl_buffer`
  - `wl_shm_pool.create_buffer` ตรวจ geometry/format และ post `WL_SHM_ERROR_*`
  - pool mmap แบบ `PROT_READ`; pool/buffer ใช้ refcount (buffer อยู่รอดหลัง pool ถูก destroy)
  - `wl_surface.commit`: บันทึก width/height/stride/format, ส่ง `wl_buffer.release`,
    และยิง `wl_callback.done` ถ้ามี frame request
- public API เพิ่ม: `td_wl_server_install_core`, `td_wl_server_commit_count`,
  `td_wl_server_buffer_count`, `td_wl_server_last_commit`
- `libtd-wayland/test-wayland-shm` (fixture, client จริง): bind compositor+shm,
  สร้าง surface + region (`add`/`destroy`), สร้าง shm pool จากไฟล์ + buffer
  (64×64, ARGB8888, stride 256), `attach`+`damage`+`commit`, ได้
  `wl_buffer.release`; server รายงาน commit ≥ 1 และ geometry ตรง
- `make verify`: **41 tests PASS**, `check-deps: OK (21 artifacts)`

### หลักฐานที่ทำแล้ว (slice 1 — server core)

fixture (รันซ้ำได้, `make test` / `make asan`):

- `libtd-wayland/test-wayland-server`: ตั้ง `XDG_RUNTIME_DIR` เป็น temp dir,
  สร้าง `wl_display` + `td_wl_server_add_socket("wayland-td-test")`, ผูกเข้ากับ
  `td_loop` ของ libtd-core, แล้ว **fork client จริง (`libwayland-client`)**
  ต่อเข้ามา + `wl_display_roundtrip()` สำเร็จ โดยที่ parent pump
  `td_loop_run_once()` รับ/ส่ง event เอง; ตรวจว่า server เห็น client ≥ 1,
  detach แล้ว dispatch/flush ตรง ๆ ได้, และ `destroy` ลบ socket file
- `make verify` exit 0: 18 modules, **40 tests**, `check-deps: OK (21 artifacts)`
- `make asan` (ASan + `detect_leaks=1`): **40/40 tests PASS**

หมายเหตุ: นี่คือผล **build/fixture** (client จริงในโปรเซสเดียวกัน) ไม่ใช่การ
รันบนจอจริง

### pkg-config / ABI

- `module.conf` เพิ่ม key `pkgconfig` (system lib ของโมดูล) และ `test-pkgconfig`
  (สำหรับเทสต์เท่านั้น) — resolve ผ่าน `pkg-config`
- `libtd-wayland` ใช้ `pkgconfig = wayland-server`, `test-pkgconfig = wayland-client`
- `check-deps.sh` allow-list เดิมมี `libwayland-server`/`libwayland-client` แล้ว
  (แผนข้อ 4.3); เพิ่ม `libffi` เพราะเป็น dependency ของ libwayland บน Fedora

### Wayland protocol codegen (`protocols/`)

- โมดูลที่ต้องใช้ protocol นอก core (เช่น xdg-shell, linux-dmabuf) วางไฟล์ XML
  ไว้ที่ `modules/<module>/protocols/*.xml`
- ตอน build/test tooling (`td_gen_protocols` ใน `tools/td-module.sh`) จะเรียก
  `wayland-scanner` สร้าง `*-server-protocol.h` / `*-client-protocol.h` /
  `*-protocol.c` ลงไดเรกทอรีชั่วคราว (ของ `build/` สำหรับโมดูล, ของเทมป์สำหรับ
  เทสต์) — ไม่ commit โค้ด generated และไม่ง้อ system header ของ protocol นั้น
- requirements: มี `wayland-scanner` บน PATH (มาจากแพ็กเกจ wayland)
- `libtd-wayland` จึงมี `protocols/xdg-shell.xml`,
  `protocols/linux-dmabuf-v1.xml`, `protocols/presentation-time.xml`,
  `protocols/xdg-decoration-unstable-v1.xml`, `protocols/viewporter.xml`,
  `protocols/fractional-scale-v1.xml`, `protocols/single-pixel-buffer-v1.xml`,
  `protocols/cursor-shape-v1.xml` และ `protocols/tablet-unstable-v2.xml`
  (ตัวหลัง vendor เพราะ cursor-shape อ้าง `zwp_tablet_tool_v2_interface`)
- บาง protocol อ้าง interface ข้ามไฟล์ (เช่น cursor-shape อ้าง tablet) — ต้อง
  vendor ไฟล์ที่อ้างด้วย มิฉะนั้น linker จะหา `zwp_tablet_tool_v2_interface`
  ไม่เจอ

## ความเสี่ยง (Risks)

| ความเสี่ยง | บรรเทา |
|---|---|
| Chromium ต้อง protocol ที่ยังไม่ได้ทำ | ทำครบตามรายการข้อ 4.3, เพิ่มเมื่อเจอ |
| dmabuf modifier จาก client ไม่ตรง | fallback copy เฉพาะกรณีจำเป็น (ไม่ใช่ทางหลัก) |
