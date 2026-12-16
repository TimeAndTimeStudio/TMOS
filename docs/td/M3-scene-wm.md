# TD Phase M3 — Scene graph & Window Manager

สถานะ: กำลังทำ (slice 24 — per-window workspace visibility; slice 23 — scene graph + damage + workspace (รวม transition slide) + texture/วาดจริง + window-management policy (รวม grid tile + reserved-edge work area) + frame clock + window decoration (geometry+render) + window/desktop composition (รวม panel/overlay band) + monitor layout + cursor (state+shape+theme+auto-hide) + alt-tab switcher (model+popup) + workspace transition + pointer/keyboard grab + layer-shell + td-compositor render-demo)
อ้างอิง: แผนหลักข้อ 4.1 · [README เฟส](README.md) · ต่อจาก [M2](M2-wayland-server.md)

## เป้าหมาย (Goal)

มีระบบ compositing + จัดการหน้าต่างที่สมบูรณ์พอให้ผู้ใช้ทำงานได้ (หลายจอ หลายหน้าต่าง) ก่อนสร้าง UI shell

## ขอบเขต (In scope)

- `libtd-widget`: ชั้น scene graph + render (texture, transform, layer) บน `libtd-render`
- damage tracking + partial redraw, จังหวะ frame (vsync)
- layer: background / bottom / normal / top / overlay / lock
- window decoration (client-side decoration ที่ TD วาด), เงา/ขอบตามธีม apps (ไม่มีเงา)
- workspace + สลับ workspace, alt-tab, snap, maximize, tile เบื้องต้น
- multi-monitor: วางตำแหน่ง, scale, hotplug
- cursor rendering

## ไม่รวม (Out of scope)

- panel/overview/Control Center (M4)
- blur ของ Overview (M4 — แต่เตรียม hook ไว้)

## สิ่งที่ต้องมีก่อน (Prerequisites)

- M2 ผ่าน (client แสดงได้)

## งาน (Tasks)

- [x] scene graph (layer, ordering, hit testing, node state) — `libtd-widget/src/td-scene.c`, 6 layers (background/bottom/normal/top/overlay/lock), raise/lower/layer-change keep render order
- [x] texture upload (จาก shm) + การวาดจริงเป็นพิกเซลบน `libtd-render` — `td-texture.c` (CPU upload ของ wl_shm pixels) + `td-scene-render.c` (`td_scene_build_layers`/`td_scene_render` ผ่าน `td_vkcomp`); ยังไม่มี dmabuf import ในเส้นนี้ (dmabuf ทำใน `libtd-wayland` แล้ว)
- [x] damage region + bounding-box damage tracking (`td_scene_take_damage`; `NOTFOUND` เมื่อไม่มีอะไรเปลี่ยน = ไม่ redraw ซ้ำเปล่า)
- [x] frame scheduling + vblank — `td-frame.c` frame clock (interval จาก hz, should_draw/present, skip idle frame, ไม่มี catch-up burst) + **ผูกกับ vblank จริงแล้ว** ใน `td-compositor --serve --scanout`: interval จาก refresh ของ KMS mode (75 Hz = 13333333 ns), present ด้วย kernel vblank timestamp, timer วิ่งที่ refresh floor, นับ skipped ตอนจอ idle; latency measurement ยังไม่ทำ
- [~] layer-shell protocol (ให้ shell วาง panel ได้) — `libtd-wayland/src/td-wl-layer-shell.c` (`zwlr_layer_shell_v1` v4: layer surface สำหรับ panel/wallpaper/overlay, configure จาก anchor+margin, ack/map, `layer_at` hit test) + ต่อเข้า `td-compositor --serve`; WM มี reserved-edge work area (`td_wm_set_reserve`) ให้ผู้เรียกจองพื้นที่ panel ได้แล้ว และ desktop renderer รองรับ panel/overlay band (`td_desktop_render_panels`) สำหรับ composite layer surface แต่ยังไม่ผูก exclusive zone ↔ WM อัตโนมัติ และยังไม่ผูก layer surface เข้ากับ renderer จริงใน `td-compositor`
- [~] จัดวางหน้าต่าง: focus, stack, ย้าย/ย่อ/ขยาย — `td-wm.c` (maximize/restore, snap L/R/T, move/resize clamp กับ work area, reserved-edge work area สำหรับ panel, minimize, MRU focus + alt-tab); decoration geometry (`td-decor.c`) + วาด decoration (`td-decor-render.c`) + ประกอบเป็นหน้าต่าง/desktop จริง (`td-desktop-render.c`: `td_window_build_layers` = decoration+content, `td_desktop_render` = หน้าต่างที่ตกแต่ง+focus+cursor, พิสูจน์พิกเซลบน GPU จริง RADV) + `td-compositor --render-demo` ประกอบ desktop จริง (2 หน้าต่าง + top panel + cursor + switcher) บน GPU และ self-check พิกเซล; ยังไม่ผูกเข้า `td-compositor --serve`/event loop
- [x] workspace model (`td-workspace.c`: fixed set of workspaces, assign/unassign nodes, switch drives visibility + damage; switch-to-active = no-op); transition/animation ผ่าน `td-transition.c` (slide/fade clock) + วาดจริงระหว่างสลับผ่าน `td_desktop_render_shifted` (shift ทุก layer ตาม `td_transition_slide_offsets`)
- [x] alt-tab UI เบื้องต้น — MRU focus stack (`td_wm_focus_next`) + accessor อ่านอย่างเดียว (`td_wm_stack_count`/`_stack_at`) + โมเดล switcher (`td_switcher.c`: snapshot MRU, next/prev, commit) + วาด popup จริง (`td-switcher-render.c`: panel + thumbnail (texture/สี) + ไฮไลต์รายการที่เลือก, พิสูจน์พิกเซลบน GPU จริง RADV); ยังไม่ผูกเข้ากับคีย์จริงใน `td-compositor`
- [~] snap/maximize, tile, pointer/keyboard grab — snap/maximize + grid tiling (`td_wm_tile`: จัดหน้าต่างเป็นตาราง row-major ใน work area) ใน `td-wm.c` แล้ว; pointer grab (`td-grab.c`: move/resize drag, delta จากจุดกด, clamp ผ่าน WM) และ **ผูกกับ seat จริงแล้ว** (`td_wl_server_pointer_grab/ungrab`: motion/button ไป client ของ grab surface เป็น local coords, ไม่ enter/leave/raise/เปลี่ยน focus, serial เก่าปฏิเสธ, surface ตาย=l้าง) + keyboard grab (`td-keygrab.c`: route ตาม serial) และ **keyboard grab ผูกกับ seat จริงแล้ว** ใน `libtd-wayland` (`td_wl_server_keyboard_grab/ungrab`: route key ไป client ของ grab surface, serial เก่าถูกปฏิเสธ, surface ตาย = grab ถูกล้าง)
- [~] multi-monitor + hotplug — `td-monitor.c` (set ของ monitor: id, geometry, scale; add/update/remove, `at`, `to_local`); **Wayland หลาย output แล้ว**: `td_wl_server_add_output(name,x,y,w,h,refresh)` / `_remove_output(id)` / `_output_count/_output_info/_output_at` สร้าง/ถอด `wl_output` global จริง (client ได้ global_remove), xdg-output อ่าน logical position/size/name ต่อ output; primary output ผูก KMS mode ผ่าน `set_output_geometry`; ยังไม่ผูก DRM hotplug event หรือ scale เข้ากับการวาด
- [~] cursor — **วาดใน composite จริงแล้ว**: `td_wl_server_set_cursor/_hide_cursor` เพิ่ม SOLID layer 8px บนสุดของ `td_wl_server_composite`; `td-compositor --serve --scanout` อัปเดตตำแหน่งจาก pointer ล่าสุดและ composite ใหม่เมื่อเลื่อน (`cursor: composited 8px at x,y`); **sprite จาก `wp_cursor_shape` แล้ว** — `td_wl_cursor_sprite_set_shape` แปลง shape เป็น mask 16×16 (arrow/text/crosshair/pointer/wait/cell) แล้ว composite เป็น SOLID runs; ยังไม่มีไฟล์ธีม/hotspot ต่อ shape; `td-cursor.c` (state: position/hotspot/visibility/texture ref, `td_cursor_rect` = position − hotspot) + วาดบนสุดผ่าน `td_scene_render_with_cursor`/`td_cursor_to_layer` (พิสูจน์พิกเซลบน GPU จริง RADV) + cursor shape (`td_cursor_set_shape`, 13 shape ตามชื่อ wp_cursor_shape_v1) + theme แมป shape→glyph (`td-cursor-theme.c`: `td_cursor_theme_set/lookup/apply_theme`) + auto-hide/hide-on-typing (`td_cursor_set_hide_delay`/`td_cursor_activity`/`td_cursor_tick`); ยังไม่ผูก cursor-shape/auto-hide กับ client หรือคีย์จริง

## ผลส่งมอบ (Deliverables)

- `td-compositor` + `libtd-widget` ที่ใช้เป็น desktop ได้จริง
- WM fixtures

## เกณฑ์ผ่าน (Definition of Done)

- [ ] หลายหน้าต่างพร้อมกัน ทำงานลื่น ไม่มี tearing
- [ ] หลายจอ + hotplug ทำงาน
- [ ] alt-tab/snap/maximize/workspace ทำงาน
- [x] input latency ยอมรับได้ (บันทึกค่า) — QEMU/virtio-gpu + llvmpipe: `input->present` n=6, avg **37.9 ms**, max **66.6 ms** (วัดจาก seat input timestamp → vblank ของ frame ที่ flip จริง); ยังไม่วัดบน AMD/Intel
- [ ] ไม่มี leak/damage ค้าง (frame ไม่ redraw ซ้ำเปล่า)

## การทดสอบ/หลักฐาน (Tests & evidence)

- fixture: layer ordering, damage calc, workspace state
- hardware: latency/frame pacing บน AMD/Intel/QEMU

### หลักฐานที่ทำแล้ว (slice 34 — interactive WM)

- `libtd-widget` (`td-wm-input`): policy สำหรับ scene ของ compositor (window
  list ตรง ๆ ไม่ใช่ td_scene): top-most hit test, click-to-focus/raise,
  ลาก title bar = move, Alt หรือลากมุมขวาล่าง = resize, clamp ใน work area
  (เหลือ title bar 32 px), min size 80×48 (ปรับได้), reset/update/remove
- `libtd-wayland`: `td_wl_server_window_move()` (ย้ายตำแหน่ง),
  `td_wl_server_window_raise()` (ยกขึ้นบนสุด + focus), และ
  `td_wl_server_window_request_size()` ที่ส่ง `xdg_toplevel.configure(w,h)` +
  `xdg_surface.configure` จริง; นับ/เก็บค่า configure ล่าสุดให้ตรวจได้
- `td-compositor --serve`: สร้าง WM state, อัปเดต work area ตาม exclusive
  zone ของ panel (log `wm: work area ...` เมื่อเปลี่ยน), และ `--inject-input`
  รอบที่ 2/3 ทำ drag move และ Alt-resize ผ่าน policy จริง → log
  `wm: press/move/resize/release`; ขนาดใหม่ไปถึง client ผ่าน configure
- เทสต์: `libtd-widget/test-wm-input` (hit/raise/move/clamp/resize/min/reset),
  `libtd-wayland/test-wayland-windows` เพิ่ม move/raise/focus/request_size
  (configure count + last size + client ไม่สนใจขนาดจึงคง 64×64) →
  `libtd-widget` 39 PASS, `libtd-wayland` 39 PASS,
  `make verify` exit 0: 27 modules, **233 tests**, `check-deps: OK (32 artifacts)`
- QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-wm2.log`):
  `wm: work area 1280x776 at 0,24`, `wm: move window 1 -> 90,74`,
  `wm: resize window 1 -> 1140x726 (configure serial=19)`,
  `chromium gate: PASS (... interactive WM move/resize/focus)`,
  `latency PASS`, `integration PASS (fds stable)`, `hotplug gate PASS`

หมายเหตุ: resize ต้องรอ client commit buffer ขนาดใหม่ (window w/h จึงอัปเดต
เมื่อ client ทำตาม configure) และยังไม่มี input จาก evdev ในโหมด serve —
QEMU ใช้ scripted input ชุดเดียวกับ gate; การย้าย/ย่อขยายบนฮาร์ดแวร์จริงยัง
ไม่ได้ทดสอบ

### หลักฐานที่ทำแล้ว (slice 33 — DRM hotplug detection)

- `libtd-render` (`td-drm`): `td_drm_output_snapshot` + `td_drm_snapshot()`
  (ทุก connector ที่ connected + มี mode + CRTC; connector ที่ยังไม่ผูก CRTC
  จะได้ CRTC แรกที่ยังว่าง), `td_drm_diff()` (REMOVED/CHANGED ตามลำดับเดิม
  แล้วต่อด้วย ADDED; `cap` เล็กอ่าน total ได้), `td_drm_poll(fd,…)` enumerate
  บน fd เดิมแล้ว snapshot
- แก้บั๊ก `td_drm_enumerate()`: GETRESOURCES ครั้งที่สองต้องเคลียร์
  `count_fbs`/`fb_id_ptr` ไม่งั้น kernel พยายาม copy fb ids ลง NULL และคืน
  error ทันทีที่โปรเซสสร้าง framebuffer แล้ว (เจอจริงตอน hotplug poll บน fd
  เดียวกับ scanout)
- `libtd-wayland`: `td_wl_server_sync_outputs(srv, entries, count)` —
  entries[0] = primary ที่ประกาศไว้แล้ว, entries 1.. สร้าง/แทน/ลบผ่าน
  multi-output API และวางเรียงซ้าย→ขวา; idempotent (name+size+refresh+x
  ต้องตรงทั้งหมด) จึง poll 1 Hz ได้โดยไม่ churn global
- `td-compositor --serve --scanout`: poll connector ทุก 1 s บน fd ของ scanout
  target (`td_scanout_target_fd`), diff กับ snapshot เดิม, log
  `hotplug: initial N output(s), N advertised` / `hotplug: added|removed|changed`
  / `hotplug: applied N change(s)`
- fixture: `libtd-render/test-drm` เพิ่ม snapshot/diff (connected-only,
  preferred mode, CRTC แรกที่ว่าง, ตัด cap, รวม swap set), `libtd-wayland/
  test-wayland-output-sync` (เพิ่ม/เปลี่ยน/ถอดจอ ผ่าน API จริง + idempotent +
  bad args) → `libtd-render` 8 PASS, `libtd-wayland` 39 PASS,
  `make verify` exit 0: 27 modules, **232 tests**, `check-deps: OK (32 artifacts)`
- QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-hotplug5.log`):
  `hotplug: initial 1 output(s), 1 advertised`, `hotplug gate: PASS`;
  `chromium gate PASS`, `latency PASS`, `integration PASS (fds stable)`

หมายเหตุ: QEMU มีจอเดียวจึงยืนยันแค่ initial poll + gate; การเพิ่ม/ถอด/เปลี่ยน
mode จริงยืนยันด้วย fixture (pure diff + sync API) ส่วน hotplug บนฮาร์ดแวร์
AMD/Intel ยังไม่ได้ทดสอบ และยังไม่มีการรับ uevent (poll 1 Hz เท่านั้น)

### หลักฐานที่ทำแล้ว (slice 32 — multi-output + hotplug API)

- `libtd-wayland`: `struct td_wl_output` ต่อ output (id/name/x,y/w,h/refresh +
  wl_global); `td_wl_server_install_output` สร้าง primary (TD-1);
  `td_wl_server_add_output()` เพิ่ม global ที่ตำแหน่ง logical ใดก็ได้;
  `td_wl_server_remove_output(id)` ทำ `wl_global_destroy` (client ได้
  `global_remove`); `td_wl_server_output_count/_info/_at` สำหรับ layout routing;
  `set_output_geometry` อัปเดต primary mode
- `td-wl-input.c` bind_output ใช้ geometry/name/description ของ output นั้น;
  `td-wl-xdg-output.c` อ่าน logical position/size/name จาก output resource
  (ไม่ใช้ค่าคงที่ 1920×1080 แล้ว)
- `td-compositor --serve`: log `outputs: N output(s)` ก่อนประกาศ mode
- `libtd-wayland/tests/test-wayland-multi-output.c` (ใหม่, client จริง):
  TD-1 1920×1080 ที่ (0,0) + TD-2 1280×800 ที่ (1920,0) → client เห็น name/
  mode/refresh/logical position/size ถูกทั้งคู่; `output_at` route ถูก;
  parent ถอด TD-2 → client ได้ `global_remove` และออกได้; invalid add /
  remove ที่ไม่มี = error
- fixture: `libtd-wayland` **37 PASS ×5**;
  `make verify` exit 0: 27 modules, **225 tests**, `check-deps: OK (32 artifacts)`
- QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-multiout.log`):
  `outputs: 1 output(s)` + `output: advertising 1280x800@75Hz` (จอเดียวตามจริง)
  และ gate อื่นผ่านทั้งหมด (`egl`, `chromium Ctrl+W`, `latency`, `integration
  fds stable, layer top=24`)

หมายเหตุ: ยังไม่มี DRM hotplug detection (ต้อง poll/uevent) — การเพิ่ม/ถอดจอ
ทำผ่าน API นี้ (ใช้ทดสอบได้); QEMU gate มีจอเดียวจึงยืนยันเฉพาะ single-output path
และ fixture ยืนยัน multi-output/hotplug logic

### หลักฐานที่ทำแล้ว (slice 31 — input-to-present latency)

- `libtd-wayland`: timestamp ทุก seat input (`td_wl_server_seat_key/
  pointer_motion/button` → `CLOCK_MONOTONIC` เก็บใน `last_input_ns`),
  API `td_wl_server_last_input_time_ns()` + pure
  `td_wl_input_latency_us(present_ns, input_ns)` (0 เมื่อ args ผิด/เวลาเก่า)
- `td-compositor --serve --scanout`: input ใหม่ถือเป็น damage (บังคับ frame
  ถัดไป), หลัง flip วัด `vblank - input` แล้ว log
  `latency: input->present X.XX ms`; ตอนปิดสรุป
  `latency: samples=N avg=… max=…`
- `libtd-wayland/tests/test-wayland-input-latency.c` (ใหม่): pure rounding
  (1000/123/0/older/invalid), และ inject key/pointer จริงแล้ว timestamp อยู่
  ระหว่างก่อน/หลัง call, pointer อัปเดตเวลา, 7.5 ms → 7500 µs
- fixture: `libtd-wayland` **36 PASS ×10 รอบติดกัน**;
  `make verify` exit 0: 27 modules, **224 tests**, `check-deps: OK (32 artifacts)`
- QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-latency2.log`):
  6 ตัวอย่าง — 66.63, 36.02, 27.41, 32.13, 36.86, 28.26 ms →
  `latency: samples=6 avg=37.88 ms max=66.63 ms`;
  `latency gate: PASS`, `chromium gate PASS (Ctrl+W)`, `cursor shape 1 (sprite)`,
  `integration gate PASS (fds stable, layer top=24)`

หมายเหตุ: ค่าที่ได้เป็น QEMU/llvmpipe (software) และรวมเวลา render ของ client;
ยังไม่ได้ตั้งเกณฑ์ผ่านตัวเลขหรือวัดบนฮาร์ดแวร์จริง

### หลักฐานที่ทำแล้ว (slice 30 — cursor sprite จาก wp_cursor_shape)

- `libtd-wayland`: `td_wl_cursor_sprite_set_shape(shape)` สร้าง mask 16×16
  ต่อ shape (DEFAULT arrow, TEXT I-beam, CROSSHAIR, POINTER hand, WAIT/PROGRESS
  hourglass, CELL block, อื่น ๆ = arrow); `td-wl-cursor-shape.c` เรียกเมื่อ
  client `set_shape`; `td_wl_server_composite` วาด mask เป็น SOLID runs
  (ไม่ต้อง alpha blending) แทนสี่เหลี่ยมเมื่อ sprite พร้อม; SOLID fallback ยังอยู่
- `td-compositor --serve --scanout`: shape change ถือเป็น damage (flip ใหม่) และ
  log `cursor: shape N (sprite)`; เทสต์เดิมยังใช้ solid cursor ได้
- `libtd-wayland/tests/test-wayland-cursor-sprite.c` (ใหม่, client จริง):
  client ตั้ง TEXT → pixel bar/serif ขาว, มุม arrow ยังเป็น background; เปลี่ยน
  เป็น DEFAULT → สามเหลี่ยม arrow ขาว, ตำแหน่ง bar เป็น background; ข้ามถ้าไม่มี ICD
- fixture: `libtd-wayland` **35 PASS ×10 รอบติดกัน**;
  `make verify` exit 0: 27 modules, **223 tests**, `check-deps: OK (32 artifacts)`
- QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-sprite.log`):
  `cursor: composited 8px at 525,390` + `cursor: shape 1 (sprite)` (Chromium
  ตั้ง shape ผ่าน `wp_cursor_shape`); `egl gate PASS`,
  `chromium gate PASS (Ctrl+W)`, `frame: presented=10 skipped=1394`,
  `integration gate PASS (fds stable, layer exclusive top=24)`

หมายเหตุ: hotspot คงที่ (0,0) และยังไม่มี主題ไฟล์/ขนาด/spinner animation

### หลักฐานที่ทำแล้ว (slice 29 — frame clock บน vblank จริง)

- `td-compositor/src/main.c`: สร้าง `td_frame_clock` จาก
  `td_scanout_target_refresh_ns()` (fallback 16666667), `start()` ก่อน loop;
  timer ใช้ `refresh_ns/1e6` ms (75 Hz → 13 ms); ทุก tick เรียก
  `td_frame_clock_should_draw(now, damage)` — damage = commit เปลี่ยน หรือ
  cursor ขยับ; `present()` ด้วย `td_scanout_target_last_flip_ns()` (kernel
  vblank) แทนเวลาปัจจุบัน; log `frame: clock … ns (vblank-paced)` และตอนปิด
  `frame: presented=… skipped=… interval=… ns`
- `libtd-widget/tests/test-frame.c`: เพิ่มเคสใช้ `td_scanout_refresh_ns(75)`
  = 13333333 เป็น interval + vblank timestamps: ครบ deadline มี damage → draw,
  present แล้ว deadline เลื่อน 1 refresh, vblank ถัดไปไม่มี damage → skip
- fixture: `libtd-widget` 36 PASS (test-frame ผ่าน), `td-compositor` 3 PASS
- QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-frame.log`):
  `frame: clock 13333333 ns (vblank-paced)`; TMB run ปิดที่
  `frame: presented=9 skipped=1393 interval=13333333 ns` (จอ idle ข้ามเฟรมจริง
  ไม่ redraw ซ้ำ) และ gate อื่นยังผ่าน (`egl`, `chromium Ctrl+W`, `layer
  exclusive top=24`, `integration fds stable`)
- `make verify` exit 0: 27 modules, **222 tests**, `check-deps: OK (32
  artifacts)`

หมายเหตุ: ยังไม่ได้วัด input latency (DoD) และ tick ยังนับ skipped จาก idle
ของจอ ไม่ได้ผูกกับ frame-callback ของ client

### หลักฐานที่ทำแล้ว (slice 28 — pointer grab บน seat จริง)

- `libtd-wayland/src/td-wayland.h` + `td-wl-input.c`:
  `td_wl_server_pointer_grab(surface, serial)` /
  `td_wl_server_pointer_ungrab(serial)`; ขณะ grab อยู่ motion ถูกส่งให้ pointer
  ของ client เจ้าของ surface เป็นพิกัด local และ **ไม่ส่ง enter/leave**;
  button ส่งให้เจ้าของและ **ไม่ raise/เปลี่ยน keyboard focus**; serial ผิด =
  `TD_ERR_INVALID` และ grab อยู่ต่อ; surface ถูกทำลาย → strip
  (`td-wl-core.c`); counters `_motion_count/_button_count/_end_count`
- `libtd-wayland/tests/test-wayland-pointer-grab.c` (ใหม่, 2 client จริง +
  command pipe): A ถูก grab → motion (8,8) local, button press/release 2 ครั้ง
  ถึง A, focus ไม่เปลี่ยน; ungrab(999) ปฏิเสธแล้วยัง active; motion ที่สองยังถึง
  A; ungrab(5) → motion ไป B ตามหน้าต่างใต้ pointer; B ได้ 0 button; ทั้งคู่
  ไม่มี protocol error
- fixture: `libtd-wayland` **34 PASS ×10 รอบติดกัน**
- `make verify` exit 0: 27 modules, **222 tests**, `check-deps: OK (32
  artifacts)`
- QEMU regression (`/tmp/qemu-m3-pgrab.log`): `egl gate PASS`,
  `chromium gate PASS (Ctrl+W)`, `layer exclusive top=24`,
  `integration gate PASS (fds stable, layer exclusive top=24)`, cursor 8px
  composited — ไม่มี regression

หมายเหตุ: ยังไม่มี shell/M4 มาเริ่ม grab และยังไม่ได้ผูก pointer grab เข้ากับ
การลากหน้าต่างจริง (WM move/resize)

### หลักฐานที่ทำแล้ว (slice 27 — layer surfaces เป็น panel + exclusive zone)

- `libtd-wayland/src/td-wl-layer-shell.c` + internal: layer surface retain buffer
  ที่ commit (ref/unref ตอน detach/destroy) และคำนวณ geometry; `td_wl_layer_on_commit`
  map/detach; `td_wl_server_layer_exclusive()` รวม exclusive zone ต่อขอบ —
  ถ้า anchor มี TOP/BOTTOM จะนับเฉพาะแนวตั้ง (panel TOP|LEFT|RIGHT จองแค่ top)
- `libtd-wayland/src/td-wl-composite.c`: refactor `layer_from_buffer()` ใช้ร่วม
  window/layer; composite เรียง band จริง — BACKGROUND/BOTTOM → หน้าต่าง →
  TOP/OVERLAY → cursor; panel จึงทับหน้าต่างและถูก cursor ทับ
- `td-compositor --serve`: log `layer: N surface(s), exclusive top/…` เมื่อ
  layer ถูกสร้าง/map/ปิด
- `libtd-wayland/probe/td-wayland-probe.c`: `--panel` สร้าง TOP layer
  anchored TOP|LEFT|RIGHT, สูง 24, exclusive 24
- `libtd-wayland/tests/test-wayland-layer-composite.c` (ใหม่, client จริง):
  หน้าต่างน้ำเงิน + panel แดงสูง 32/exclusive 12 → panel ทับส่วนบนของหน้าต่าง
  (pixel แดง), ใต้ panel เห็นหน้าต่างน้ำเงิน, นอกนั้นดำ; exclusive top=12,
  ขอบอื่น 0; หลัง client ออก panel/exclusive หาย (top=0); ข้ามเมื่อไม่มี ICD
- fixture: `libtd-wayland` 33 PASS ×5; `make verify` exit 0: 27 modules,
  **221 tests**, `check-deps: OK (32 artifacts)`
- QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-layer2.log`): panel probe rc=0,
  `layer: 1 surface(s), exclusive top=24 bottom=0 left=0 right=0`,
  `integration gate: PASS (fds stable, layer exclusive top=24)`;
  `egl`, `chromium (Ctrl+W)`, cursor 8px at 525,390 ยังผ่าน

หมายเหตุ: ยังไม่ผูก exclusive zone เข้ากับ WM work area ใน compositor/shell
(ต้องรอ shell M4) และ layer surface ไม่รับ input/คีย์บอร์ด interactivity จริง

### หลักฐานที่ทำแล้ว (slice 26 — cursor ใน composite จริง)

- `libtd-wayland`: `td_wl_server_set_cursor(srv,x,y,size,rgba)` /
  `_hide_cursor` / `_cursor_info` เก็บ state; `td_wl_server_composite()` เพิ่ม
  layer SOLID สี RGBA ที่ตำแหน่ง cursor ไว้บนสุดของ scene (หลังหน้าต่างทั้งหมด)
- `td-compositor --serve --scanout`: อ่าน pointer ล่าสุดจาก
  `td_wl_server_last_input` → ตั้ง cursor 8px สีขาว; ถ้า pointer ขยับจะ
  composite/flip ใหม่แม้ commit ไม่เปลี่ยน และ log `cursor: composited ...`
  ครั้งแรก
- `libtd-wayland/tests/test-wayland-cursor-composite.c` (ใหม่, client จริง):
  composite 128×128, เปิด cursor (10,10) 8px ขาว → pixel (10,10)/(12,12)/(17,17)
  ขาว, (18,18) และ background ไม่เปลี่ยน; hide แล้ว pixel กลับเป็นของเดิม;
  invalid (`size 0`, srv NULL) ถูกปฏิเสธ (ข้ามเมื่อไม่มี ICD)
- fixture: `libtd-wayland` **32 PASS ×20 รอบติดกัน** (หลังแก้ flake ของ
  integration dnd point และ keygrab focus/raise index)
- QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-cursor.log`):
  `cursor: composited 8px at 525,390` + `output: advertising 1280x800@75Hz`
  + `egl gate PASS`, `chromium gate PASS (… Ctrl+W)`, `integration gate PASS`
- `make verify` exit 0: 27 modules, **220 tests**, `check-deps: OK (32
  artifacts)`

หมายเหตุ: cursor ยังเป็นสี่เหลี่ยมทึบ (ไม่มี sprite/ธีม/wp_cursor_shape glyph)
และยังไม่ผูก auto-hide เข้ากับ compositor

### หลักฐานที่ทำแล้ว (slice 25 — output geometry จาก KMS จริง)

- `libtd-wayland`: `td_wl_server_set_output_geometry(srv, w, h, refresh_mhz)`
  (validate >0, refresh 0 → 60,000 mHz) เก็บใน `srv->output_width/height/
  output_refresh_mhz`; `bind_output()` ใช้ค่าจริงใน `wl_output.mode` และ
  `zxdg_output_v1.logical_size`/last output info ใช้ค่าเดียวกัน (เดิมฝัง
  1920x1080)
- `td-compositor --serve --scanout`: หลังเปิด target สำเร็จ เรียก setter ด้วย
  ความละเอียด/Hz ของโหมด KMS ก่อนเข้า loop (ก่อน client bind) และ log
  `output: advertising 1280x800@75Hz`
- `libtd-wayland/tests/test-wayland-output-geometry.c` (ใหม่, client จริง):
  bind `wl_output` v4 + `zxdg_output_manager_v1` v3 → mode 1280×800@75000,
  name `TD-1`, logical_size 1280×800; invalid (`w=0`, `h<0`, srv NULL) ถูก
  ปฏิเสธและค่าเดิมไม่เปลี่ยน; last_xdg_output ตรง
- fixture: `libtd-wayland` 31 PASS ×15 รอบติดกัน (รวม keygrab/output-geometry)
- QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-geo.log`):
  `output: advertising 1280x800@75Hz` + `egl gate PASS`, `chromium gate PASS
  (… Ctrl+W input processed)`, `integration gate PASS` — ไม่มี regression
- `make verify` exit 0: 27 modules, **219 tests**, `check-deps: OK (32
  artifacts)`

หมายเหตุ: ยังเป็น output เดียว; หลายจอ/scale/hotplug ยังไม่ผูกกับ renderer/DRM

### หลักฐานที่ทำแล้ว (slice 24 — keyboard grab บน seat จริง)

- `libtd-wayland/src/td-wayland.h`: `td_wl_server_window_surface_resource`
  (คืน wl_surface resource ของหน้าต่าง index) +
  `td_wl_server_keyboard_grab(surface, serial)` /
  `td_wl_server_keyboard_ungrab(serial)` + getters
  (`_grab_active/_grab_serial/_grab_key_count/_grab_end_count`)
- `libtd-wayland/src/td-wl-input.c`: `td_wl_server_seat_key` ส่ง key ไปยัง
  keyboard ของ client ที่เป็นเจ้าของ grab surface ก่อน routing ตาม focus;
  ungrab serial ไม่ตรง = `TD_ERR_INVALID` และ grab ยังอยู่; grab surface ถูก
  ทำลาย → `td-wl-core.c` เรียก `td_wl_keyboard_grab_strip_surface` ล้าง grab
- `libtd-wayland/tests/test-wayland-keygrab.c` (ใหม่, 2 client จริง + 1 client
  สำหรับ strip): owner map ก่อน focus, grab owner(serial 7) → key ไป owner
  (2 ครั้ง), ungrab(999) ถูกปฏิเสธแล้วยัง active, ungrab(7) → key กลับไป focus
  (1 ครั้ง); children นับ key จาก wl_keyboard จริงและตรวจ protocol error;
  phase 2: grab surface ถูก kill → grab ถูกล้าง
- แก้ flake 2 จุด: (1) ใช้ command pipe ให้ child เริ่มนับหลัง parent inject
  เสร็จ (2) map order ของสอง fork ไม่แน่นอน จึงคลิก focus window ให้เป็น
  keyboard focus ก่อน grab; หลังแก้รัน `libtd-wayland` **15 รอบติดกันผ่าน**
  (31 PASS/รอบ รวม output-geometry)
- `make verify` exit 0: 27 modules, **218 tests**, `check-deps: OK (32
  artifacts)`

หมายเหตุ: ยังไม่มี shell/menu มาเรียก grab นี้ และยังไม่ผูก pointer grab
เข้ากับ seat

### หลักฐานที่ทำแล้ว (slice 23 — td-compositor render-demo)

ผูก widget render stack เข้ากับ `td-compositor` จริง: เพิ่มโหมด `--render-demo`
ที่สร้าง desktop ตัวอย่างแล้ว composite บน GPU พร้อม self-check พิกเซล — พิสูจน์ว่า
โปรแกรม (ไม่ใช่แค่ test harness) ขับ renderer ได้ครบวงจร

- `td-compositor/src/main.c`: `render_demo()` — สร้าง headless `td_vkcomp`,
  scene 2 หน้าต่าง (texture แดง/น้ำเงิน + decoration), `td_wm` (work area + gap 8
  + reserve ขอบบน 20 สำหรับ panel), cursor ขาว, top panel SOLID และ alt-tab
  switcher; เรียก `td_desktop_render_panels` + `td_switcher_render`
- self-check: frame 320x200, panel `0x1E1E28FF`, content แดง `0xFF0000FF`,
  content น้ำเงิน `0x0000FFFF`, cursor `0xFFFFFFFF`; switcher panel คำนวณจาก
  `td_switcher_panel_rect`; พิมพ์ `render-demo: OK` (exit 0) หรือ `FAIL` (exit 1)
- ถ้าไม่มี Vulkan ICD → พิมพ์ `skipped` แล้ว exit 0 (ไม่ล้มบนเครื่องไม่มี GPU)
- `td-compositor/tests/test-compositor-render-demo.c` (ใหม่): exec
  `td-compositor --render-demo` ผ่าน pipe, ตรวจ exit 0 + `render-demo: OK`,
  และถือ `skipped` เป็น skip
- `td-compositor/module.conf`: degrade-note อัปเดต (20 globals + render-demo)
- รัน `td-compositor` tests 3 ครั้ง: 3 PASS ทุกครั้ง (serve 20 globals + demo)
- `make verify`: exit 0, 18 modules, **76 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **76/76 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก widget stack เข้ากับ `--serve`/event loop หรือ client surface
จริง (ยังไม่มีจอ), และ render-demo เป็น one-shot ไม่มี frame pacing

### หลักฐานที่ทำแล้ว (slice 22 — panel/overlay compositing)

ให้ desktop renderer composite layer surface (panel/wallpaper/overlay) รอบหน้าต่างได้
ตาม band เดียวกับลำดับ layer ของ scene — ปิดช่อง "ยังไม่ composite layer เข้า desktop"

- `libtd-widget/src/td-desktop-render.c` + API ใน `td-widget-render.h`:
  `td_panel_band` (`BACKGROUND`/`BOTTOM`/`TOP`/`OVERLAY`),
  `td_widget_panel` (texture SHM หรือสีทึบ + rect + band),
  `td_desktop_render_panels(scene, wm, st, colors, cursor, panels, count, vk,
  w, h, out)` — วาด BACKGROUND/BOTTOM ก่อนหน้าต่าง, หน้าต่าง, แล้ว TOP/OVERLAY,
  cursor บนสุด; texture ครอปไม่สเกล
- refactor เป็น `desktop_render_impl` ภายใน; `td_desktop_render`/`_shifted` และ
  `_panels` ใช้ร่วมกัน (shift ใช้กับ desktop slide เท่านั้น)
- `libtd-widget/tests/test-scene-render.c`: เพิ่มบน GPU จริง (RADV) — background
  เขียวใต้หน้าต่าง (หน้าต่างทับ), top แดงทับ background, overlay น้ำเงินทับ content
  ของหน้าต่าง, cursor ทับ top panel, texture panel (magenta) แสดง, panels=NULL
  เท่ากับ desktop ธรรมดา, และ argument validation (NULL + count>0, count ติดลบ)
- รัน `libtd-widget` tests 5 ครั้ง: 14 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **75 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **75/75 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก `td_wl_layer_info` ↔ `td_widget_panel` อัตโนมัติใน
`td-compositor` และไม่มีการสเกล/ครอปตาม anchor (ผู้เรียกคำนวณ rect เอง)

### หลักฐานที่ทำแล้ว (slice 21 — reserved-edge work area)

ให้ WM จองพื้นที่ขอบจอ (เช่น panel บน/ล่าง) แล้ว maximize/snap/tile และการ
clamp move/resize หลบพื้นที่นั้น — ตอบช่อง "exclusive zone ยังไม่ตัด work area"

- `libtd-widget/src/td-wm.c` + API ใน `td-widget.h`:
  `td_wm_edge` (`TOP`/`BOTTOM`/`LEFT`/`RIGHT`/`COUNT`),
  `td_wm_set_reserve(wm, edge, size)`/`td_wm_reserve(wm, edge)` — size ≥ 0,
  0 = ไม่จอง
- `wm_inner` inset ด้วย gap ทุกด้าน **บวก** reserve ของด้านที่ตรงกัน (ซ้าย/บนเลื่อน
  จุดเริ่ม, ขวา/ล่างลดขนาด); clamp ให้เหลืออย่างน้อย 1px เสมอเมื่อ reserve ใหญ่กว่าจอ
- `libtd-widget/tests/test-wm.c`: เพิ่ม — reserve บน 40 + ซ้าย 50 → maximize ได้
  (50,40,750,560), snap ขวาครึ่งของพื้นที่ภายใน (425,40,375,560), move แล้ว clamp
  อยู่ในพื้นที่จอง, zero reserve คืนพื้นที่, reserve ใหญ่เกินจอไม่ทำให้กล่อง degenerate,
  และ argument validation
- รัน `libtd-widget` tests 5 ครั้ง: 14 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **75 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **75/75 PASS** ไม่มี leak

หมายเหตุ: ผู้เรียกต้อง map exclusive zone ของ layer surface → `td_wm_set_reserve`
เอง (ยังไม่ผูกอัตโนมัติใน `td-compositor`) และยังไม่มี logic คืนพื้นที่เมื่อ panel หาย

### หลักฐานที่ทำแล้ว (slice 20 — transition-aware desktop slide rendering)

ผูก workspace transition เข้ากับการวาด: render desktop โดยเลื่อนทุก layer ตาม offset
แนวนอน (ใช้ค่าเดียวกับ `td_transition_slide_offsets`)

- `libtd-widget/src/td-desktop-render.c` + API ใน `td-widget-render.h`:
  `td_desktop_render_shifted(scene, wm, st, colors, cursor, shift_x, vk, w, h,
  out)` — shift ทุก layer (รวม decoration, content, cursor) ตามแกน x; ส่วนที่
  เลื่อนหลุดจอถูก clip โดย vkcomp; `td_desktop_render` เรียกด้วย shift 0
- `libtd-widget/tests/test-scene-render.c`: เพิ่ม — render shift +5 บน GPU จริง
  (RADV) แล้วตรวจว่า border ของหน้าต่างเลื่อนจาก x=11 ไป x=16 (พิกเซลเดิมกลายเป็น
  พื้นหลัง, พิกเซลใหม่เป็น border) และ cursor เลื่อนจาก x=5 ไป x=10, plus argument
  validation
- รัน `libtd-widget` tests 5 ครั้ง: 14 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **75 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **75/75 PASS** ไม่มี leak

หมายเหตุ: fade ยังทำบนเส้น texture/SOLID นี้ไม่ได้ (ไม่มี per-layer alpha นอก SOLID)
จึงรองรับเฉพาะ slide; ยังไม่ผูกเข้ากับ `td-compositor` จริง

### หลักฐานที่ทำแล้ว (slice 19 — cursor auto-hide)

เพิ่ม hide-on-typing: cursor ซ่อนหลังไม่มีการเคลื่อนไหวตามเวลาที่กำหนด แล้วโผล่
อีกครั้งเมื่อมี activity

- `libtd-widget/src/td-cursor.c` + API ใน `td-widget.h`:
  `td_cursor_set_hide_delay`/`td_cursor_hide_delay` (0 = ปิด + ล้างการซ่อน),
  `td_cursor_activity(cursor, now_ns)` (โชว์ + arm deadline ใหม่),
  `td_cursor_tick(cursor, now_ns)` (ซ่อนเมื่อเลย deadline ที่ arm ไว้),
  `td_cursor_is_hidden`
- `visible` (ผู้เรียกควบคุม เช่น fullscreen) กับ `hidden_by_timeout` แยกกัน;
  `td_cursor_is_visible`/`td_cursor_rect`/`td_cursor_to_layer` ใช้ค่าที่มีผลรวม
  (visible && !hidden_by_timeout)
- ใช้ injected time base (ns) เหมือน `td-frame`/`td-transition` จึงทดสอบได้โดยไม่ต้องมีจอ
- `libtd-widget/tests/test-cursor.c`: เพิ่ม — ยังไม่มี activity แล้ว tick ไม่ซ่อน,
  activity arm deadline, tick ก่อน deadline ไม่ซ่อน/เลยแล้วซ่อน (rect = `NOTFOUND`,
  visible=0), activity ใหม่โผล่อีกครั้ง, ปิด delay ล้างการซ่อน, `set_visible(0)`
  ยังซ่อนเสมอ, และ argument validation
- รัน `libtd-widget` tests 5 ครั้ง: 14 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **75 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **75/75 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูกกับคีย์/pointer จริงใน `td-compositor` (ผู้เรียกต้องเรียก
`activity`/`tick` เอง) และไม่ใช่ hardware cursor plane

### หลักฐานที่ทำแล้ว (slice 18 — cursor shapes + theme)

เพิ่ม logical cursor shape และ theme ที่แมป shape → glyph (texture + hotspot)
ให้ compositor สลับรูป cursor ได้ตามบริบท

- `libtd-widget/src/td-cursor.c`: เพิ่ม `shape` field + `td_cursor_set_shape`/
  `td_cursor_shape_of` (validate ผ่าน `td_cursor_shape_valid`)
- `libtd-widget/src/td-cursor-theme.c` (ใหม่) + API ใน `td-widget.h`:
  `td_cursor_shape` (13 ค่า ตรงชื่อ wp_cursor_shape_v1: default/text/pointer/
  grab/grabbing/move/ew-resize/ns-resize/nwse-resize/nesw-resize/crosshair/wait/
  not-allowed), `td_cursor_shape_name`, `td_cursor_theme_create`/`_destroy`,
  `td_cursor_theme_set`/`_lookup`/`_count`, `td_cursor_apply_theme`
- theme เก็บ glyph ต่อ shape (texture ไม่ถูก own); `lookup` ไม่เขียน field เมื่อ
  ไม่มี entry (`NOTFOUND`); `apply_theme` ตั้ง texture+hotspot ตาม shape ของ
  cursor, คืน `NOTFOUND` ถ้า shape นั้นไม่มี glyph
- `libtd-widget/tests/test-cursor.c`: เพิ่ม shape name/valid, set/get shape,
  theme set/lookup/count/clear, apply_theme (ตั้ง texture+hotspot, rect ขยับตาม
  hotspot ใหม่), shape ที่ไม่มี glyph = `NOTFOUND` และไม่ทับ texture เดิม, และ
  argument validation ครบ
- รัน `libtd-widget` tests 5 ครั้ง: 14 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **75 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **75/75 PASS** ไม่มี leak

หมายเหตุ: ไม่มี hide-on-typing, ยังไม่ผูก cursor-shape กับ client จริง (wl_pointer
set_cursor / cursor-shape manager) และยังไม่มีธีมจากดิสก์

### หลักฐานที่ทำแล้ว (slice 17 — grid tiling)

เพิ่มการจัดหน้าต่างแบบ tile เบื้องต้น (อยู่ในขอบเขต M3): จัดหน้าต่างที่ manage
ทั้งหมด (ที่ไม่ minimize) เป็นตาราง row-major ใน work area

- `libtd-widget/src/td-wm.c` + API ใน `td-widget.h`: `td_wm_tile(wm, columns,
  &placed)` — rows = ceil(n/columns), ช่องสุดท้ายของคอลัมน์/แถวขยายเต็มพื้นที่ที่
  เหลือ, เคารพ gap, ตั้ง visible=1 และล้าง snap/maximize state, ข้ามหน้าต่างที่
  minimize; คืนจำนวนที่จัดผ่าน `placed`
- ใช้ `wm_inner`/`win_unsnap` เดิม (สอดคล้อง move/resize/maximize)
- `libtd-widget/tests/test-wm.c`: เพิ่ม 2 คอลัมน์/3 หน้าต่าง = 2x2 grid (แถวสุดท้าย
  เต็มส่วนที่เหลือ), tile ล้าง maximize, 1 คอลัมน์ = แถวเต็มกว้าง, หน้าต่างที่
  minimize ไม่เข้าร่วมและไม่ถูกแตะ, gap 10 → inner (10,10,780,580), empty = 0,
  และ argument validation
- รัน `libtd-widget` tests 5 ครั้ง: 14 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **75 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **75/75 PASS** ไม่มี leak

หมายเหตุ: tile เป็น uniform grid (ไม่มี master/stack layout), ไม่มีการ reflow เมื่อ
หน้าต่างเปิด/ปิดอัตโนมัติ (ผู้เรียกต้องเรียก `td_wm_tile` เอง), และหน้าต่างที่
minimize ถูกมองข้าม

### หลักฐานที่ทำแล้ว (slice 16 — alt-tab switcher popup rendering)

วาด popup ของ alt-tab switcher จริงเป็นพิกเซล — panel กลางจอ + thumbnail ต่อ
หน้าต่าง (texture ครอป หรือสีทึบถ้าไม่มี texture) + กรอบไฮไลต์รายการที่เลือก

- `libtd-widget/src/td-switcher-render.c` (ใหม่) + API ใน `td-widget-render.h`:
  `td_switcher_style` + `td_switcher_default_style`/`td_switcher_style_valid`,
  `td_switcher_panel_rect` (panel กลางจอสำหรับ count รายการ),
  `td_switcher_build_layers` (panel + thumbnail + ไฮไลต์), `td_switcher_render`
- extract payload-emit ที่ใช้ร่วมกันไป `td-render-internal.h`
  (`td_render_emit_payload`/`td_render_emit_solid`) แล้วให้ `td-scene-render.c`,
  `td-desktop-render.c`, `td-switcher-render.c` ใช้ร่วมกัน
- ไฮไลต์ = กรอบ 4 ด้านรอบ item ที่เลือก (วาดทับ thumbnail); switcher ที่ไม่ active
  วาด 0 layer → `td_switcher_render` = `NOTFOUND`
- `libtd-widget/tests/test-switcher-render.c` (ใหม่): pure — style validation,
  panel rect (ตำแหน่งกึ่งกลาง/ขนาด), layer count (=7: panel + 2 item + ไฮไลต์ 4),
  kind ของแต่ละ layer (SHM/SOLID), inactive = 0; GPU จริง (RADV) — พิกเซล panel,
  thumbnail แดง, fill สีเขียวของ item ที่ไม่มี texture, กรอบไฮไลต์บน item ที่เลือก
  (และไม่ไฮไลต์ item อื่น), นอก panel โปร่งใส, arg validation, cancel = `NOTFOUND`
- รัน `libtd-widget` tests 5 ครั้ง: 14 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **75 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **75/75 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูกเข้า `td-compositor`/คีย์จริง, ไม่มีข้อความชื่อหน้าต่าง, และ
thumbnail ใช้การครอป (ไม่มีสเกล)

### หลักฐานที่ทำแล้ว (slice 15 — window + desktop composition)

ประกอบ decoration เข้ากับ content จริงเป็นหน้าต่าง และประกอบทั้ง desktop
(หน้าต่างที่ตกแต่งแล้ว + cursor) เป็นพิกเซลเดียว

- `libtd-widget/src/td-desktop-render.c` (ใหม่) + API ใน `td-widget-render.h`:
  - `td_window_build_layers` — หนึ่งหน้าต่าง = decoration (border/title/ปุ่ม) +
    content ใน content rect (ครอปกับขนาด texture, ไม่สเกล); node geometry =
    frame ด้านนอก
  - `td_desktop_render` — เดิน scene ตาม render order, ตกแต่งเฉพาะ node ที่ WM
    manage (หน้าต่างที่ focus = title สี active), node อื่นวาดแบบเดิม แล้ววาง
    cursor บนสุด; `wm`/`st`/`colors` = NULL ได้ (วาดธรรมดา)
- content เป็นได้ทั้ง texture (SHM) และสีทึบ (SOLID); หน้าต่างที่ไม่มี texture/
  สี วาดแค่ decoration
- `libtd-widget/tests/test-scene-render.c`: เพิ่ม
  - pure: `td_window_build_layers` = decoration + content (9 layer สำหรับสี),
    ไม่มี payload = 8 (decoration อย่างเดียว), content rect ตรงกับ
    `td_decor_content_rect`, และ argument validation
  - GPU จริง (RADV): desktop 2 หน้าต่าง — ตรวจพิกเซล border/content สี (แดง/น้ำเงิน),
    title active (0x2D5A88) vs inactive (0x4A4A4A), cursor ทับบนสุด, พื้นหลัง,
    ไม่มี cursor ก็ยังวาด, `wm=NULL` วาดธรรมดา (ไม่มี border), และ arg validation
    + scene เปล่า = `NOTFOUND`
- รัน `libtd-widget` tests 5 ครั้ง: 13 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **74 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **74/74 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูกเข้า `td-compositor` (frame ยังเป็น host-side BGRA8 ไม่มี
scanout/vblank จริง), ยังไม่มี text/ไอคอนบนปุ่ม, ไม่มีเงา, และยังไม่รวม layer
surface เข้า desktop

### หลักฐานที่ทำแล้ว (slice 14 — window decoration rendering)

ต่อจาก slice 6 (geometry): วาด decoration จริงเป็นพิกเซล — border (บน/ซ้าย/ขวา/ล่าง),
title bar (สี active/inactive) และปุ่ม 3 ปุ่ม เป็น SOLID layer แล้ว composite บน GPU

- `libtd-widget/src/td-decor-render.c` (ใหม่) + API ใน `td-widget-render.h`:
  `td_decor_colors` + `td_decor_default_colors`/`td_decor_colors_valid`,
  `td_decor_build_layers` (border 4 ด้าน + title inset + ปุ่ม, paint order),
  `td_decor_render` (composite เฉพาะ decoration ลง frame ใหม่; พื้นที่ content
  โปร่งใส)
- rect ไม่ทับกัน: top strip ระหว่างมุม, left/right เต็มสูง, bottom เต็มกว้าง,
  title inset ด้วย `border`; ปุ่มวาดทับ title
- `border`/`title_height`/`button` = 0 จัดการถูก (ไม่ใช่ rect ศูนย์)
- `libtd-widget/tests/test-decor.c`: เพิ่ม default colors + validation,
  build_layers count (=8), rect ของ top/title/ปุ่ม, active vs inactive color,
  `max` cap, undecorated = 0 layer, และ argument validation
- ต่อ `libtd-widget/tests/test-scene-render.c`: render บน GPU จริง (RADV) —
  ตรวจพิกเซล border/title active/inactive/ปุ่ม และ content โปร่งใส + arg validation
- รัน `libtd-widget` tests 5 ครั้ง: 13 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **74 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **74/74 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก decoration เข้ากับ scene รวม (combine กับ content texture)
หรือหน้าต่างใน `td-compositor`, และยังไม่มี text/ไอคอนบนปุ่ม

### หลักฐานที่ทำแล้ว (slice 13 — wlr-layer-shell protocol)

ให้ shell วาง panel/wallpaper/overlay ได้ — เพิ่ม `zwlr_layer_shell_v1` (v4) เข้า
`libtd-wayland` พร้อมผูกเข้า `td-compositor --serve`

- `libtd-wayland/src/td-wl-layer-shell.c` (ใหม่) + protocol XML
  `protocols/wlr-layer-shell-unstable-v1.xml` + API ใน `td-wayland.h`:
  `td_wl_server_install_layer_shell`,
  `td_wl_server_layer_surface_count`/`_created_count`/`_configure_count`/
  `_ack_count`/`_mapped_count`/`_closed_count`, `td_wl_server_last_layer`,
  `td_wl_server_layer_at`, และ `td_wl_layer_info`
- role ของ layer surface เก็บใน `td_wl_surface.layer` (กัน role ซ้อนกับ xdg);
  `td_wl_layer_on_commit` ยิง configure แรก (resolve ขนาดจาก anchor+margin,
  width/height 0 = ยืดเต็มแกนที่ anchor) แล้ว map geometry เมื่อ commit buffer;
  `td_wl_layer_strip` ยิง `closed` แล้วปล่อย state
- ตรวจ anchor bitfield / keyboard-interactivity / layer / ack serial ผิด = protocol error
- `layer_at` เลือก surface บนสุดจาก overlay→background ในตำแหน่งที่ระบุ
- ต่อเข้า `install_globals` ของ `td-compositor` → `--serve` ตอนนี้ **20 globals**
- `libtd-wayland/tests/test-wayland-layer-shell.c` (ใหม่): client จริงผูก
  `zwlr_layer_shell_v1`, สร้าง top panel (anchor T|L|R, exclusive 32, ns
  "td-panel"), commit เปล่า → ได้ configure 1920x32, ack, map buffer; parent
  ตรวจ counter ทั้งหมด + `last_layer` + `layer_at` (hit/ไม่ hit) + teardown
  (`closed` ไม่ถูกยิงตอน destroy ปกติ, surface count กลับ 0) + arg validation
- อัปเดต `test-compositor-serve` ให้คาด `zwlr_layer_shell_v1` (ยืนยัน 20 globals)
- รัน `libtd-wayland` tests: 22 PASS; `td-compositor` tests: 2 PASS
- `make verify`: exit 0, 18 modules, **74 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **74/74 PASS** ไม่มี leak

หมายเหตุ: exclusive zone ยังไม่ตัด work area ของหน้าต่างจริง, layer surface ยังไม่
ถูก composite เข้า scene GPU (ดูได้ผ่าน `layer_at` เท่านั้น), และยังไม่มี
get_popup placement

### หลักฐานที่ทำแล้ว (slice 12 — keyboard grab)

ต่อจาก slice 11 (pointer grab): เพิ่ม keyboard grab — ระหว่าง grab ปุ่มถูก route ไปยัง
หน้าต่างเจ้าของ grab แทนหน้าต่างที่ focus (เมนู/โมดัล) และผูกกับ serial ของ Wayland

- `libtd-widget/src/td-keygrab.c` (ใหม่) + API ใน `td-widget.h`:
  `td_keygrab_create/destroy`, `td_keygrab_begin` (owner + serial),
  `td_keygrab_end` (ปล่อยเมื่อ serial ตรง; serial เก่า/ผิด = `TD_ERR_INVALID`
  ไม่ทิ้ง grab ปัจจุบัน), `td_keygrab_active`, `td_keygrab_owner`,
  `td_keygrab_serial`, `td_keygrab_route` (คืน owner เมื่อ active ไม่เช่นนั้นคืน
  หน้าต่างที่ focus)
- `libtd-widget/tests/test-keygrab.c` (ใหม่): begin/route, end ด้วย serial ตรง,
  stale serial ถูกเมิน, re-grab เขียนทับ owner/serial, ไม่มี grab = route ผ่าน,
  และ argument validation
- รัน `libtd-widget` tests 5 ครั้ง: 13 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **73 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **73/73 PASS** ไม่มี leak

หมายเหตุ: เป็น state ล้วน — ยังไม่ผูกกับ `wl_seat`/คีย์จริงใน `td-compositor`

### หลักฐานที่ทำแล้ว (slice 11 — interactive pointer grab)

ต่อจาก slice 4 (WM) / slice 6 (decoration): เพิ่ม pointer grab สำหรับลาก/รีไซส์ —
ระหว่าง grab ตัวชี้ขับหน้าต่างที่ถูก grab (title drag = move, border drag = resize)
แทนหน้าต่างใต้ตัวชี้ และใช้ delta จากจุดกด (ไม่สะสมจากครั้งก่อน)

- `libtd-widget/src/td-grab.c` (ใหม่) + API ใน `td-widget.h`:
  `td_grab_kind` (`NONE`/`MOVE`/`RESIZE`), `td_grab_create/destroy`,
  `td_grab_begin` (ต้องเป็นหน้าต่างที่ manage แล้ว), `td_grab_motion`
  (move/resize จาก delta), `td_grab_end`, `td_grab_active`, `td_grab_kind_of`,
  `td_grab_node`
- การวางตำแหน่งยังผ่าน `td_wm_move`/`td_wm_resize` จึงได้ clamp กับ work area
  และการล้าง snap/maximize อัตโนมัติ; resize clamp ขั้นต่ำ 1px
- `libtd-widget/tests/test-grab.c` (ใหม่): begin/end, move ตาม delta, motion
  เทียบจากจุดกด (ไม่สะสม), clamp ที่ขอบ work area (ทั้ง move และ resize),
  หน้าต่างที่ยังไม่ manage = `TD_ERR_NOTFOUND`, และ argument validation
- รัน `libtd-widget` tests 5 ครั้ง: 12 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **72 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **72/72 PASS** ไม่มี leak

หมายเหตุ: เป็น pointer grab ล้วน — ยังไม่มี keyboard grab, ยังไม่ผูก hit test ของ
decoration (title/edge) เข้ากับ `td_grab_begin` และยังไม่ผูกกับ event pointer จริง

### หลักฐานที่ทำแล้ว (slice 10 — workspace transition)

ต่อจาก slice 2 (workspace model): เพิ่ม transition/animation ระหว่างสลับ workspace —
pure animation clock บน injected time base ให้ progress 0..1000 แล้ว compositor
แปลงเป็น slide offset หรือ cross-fade alpha

- `libtd-widget/src/td-transition.c` (ใหม่) + API ใน `td-widget.h`:
  `td_transition_kind` (`NONE`/`FADE`/`SLIDE_LEFT`/`SLIDE_RIGHT`),
  `td_transition_create/destroy`, `td_transition_start` (duration 0 = instant),
  `td_transition_stop`, `td_transition_kind_of`, `td_transition_active`,
  `td_transition_progress` (permille 0..1000; จบแล้วล้างตัวเองหลังรายงาน 1000),
  `td_transition_slide_offsets` (pure: offset ของ outgoing/incoming),
  `td_transition_fade_alphas` (pure: alpha 0..255 ของ outgoing/incoming)
- `SLIDE_LEFT` = incoming เข้าจากขวา outgoing ออกซ้าย; `SLIDE_RIGHT` = กระจก;
  `FADE`/`NONE` = offset 0; permille ถูก clamp ที่ 1000
- `libtd-widget/tests/test-transition.c` (ใหม่): progress 0/ครึ่ง/999/1000 +
  self-clear, stop กลางทาง, duration 0 = instant, slide offsets (ซ้าย/ขวา/fade/
  clamp/NULL), fade alphas (0/กลาง/1000/clamp) และ argument validation
- รัน `libtd-widget` tests 5 ครั้ง: 11 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **71 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **71/71 PASS** ไม่มี leak

หมายเหตุ: เป็นคล็อก/animation model ล้วน — ยังไม่ผูกเข้ากับการวาด scene จริงหรือ
การสลับ workspace ใน `td-compositor`

### หลักฐานที่ทำแล้ว (slice 9 — alt-tab switcher)

ต่อจาก slice 4 (MRU focus stack): เพิ่มโมเดล switcher ของ alt-tab — snapshot ลำดับ
MRU ตอนเริ่ม แล้วเดินหน้า/ถอยหลัง เลือก และ focus หน้าต่างที่เลือกตอน commit

- `libtd-widget/src/td-switcher.c` (ใหม่) + API ใน `td-widget.h`:
  `td_switcher_create`/`destroy`, `td_switcher_begin`/`next`/`prev`,
  `td_switcher_count`/`_at`, `td_switcher_selection`/`_selected`,
  `td_switcher_is_active`, `td_switcher_commit`, `td_switcher_cancel`
- เพิ่ม accessor แบบอ่านอย่างเดียวของ MRU stack: `td_wm_stack_count`/
  `td_wm_stack_at` (index 0 = ล่าสุด) สำหรับ snapshot (ไม่ทำลายลำดับเหมือน
  `td_wm_focus_next`)
- `begin` snapshot MRU; selection เริ่มที่หน้าต่างที่ focus ก่อนหน้า (ตัวที่สอง
  ใน MRU) เพื่อให้กดครั้งเดียวสลับกลับ; `next`/`prev` วน; `commit` เรียก
  `td_wm_focus` ให้ตัวที่เลือกแล้วจบ session; `cancel` จบโดยไม่เปลี่ยน focus
- `libtd-widget/tests/test-switcher.c` (ใหม่): stack accessor, begin/commit,
  next wrap, prev, snapshot หลายหน้าต่าง, 1 หน้าต่าง, cancel ไม่เปลี่ยน focus,
  และ argument validation
- รัน `libtd-widget` tests 5 ครั้ง: 10 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **70 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **70/70 PASS** ไม่มี leak

หมายเหตุ: เป็นโมเดลล้วน — ยังไม่วาด popup switcher และยังไม่ผูกกับคีย์/คีย์ผสม
(`Alt+Tab`) ใน `td-compositor`

### หลักฐานที่ทำแล้ว (slice 8 — cursor)

ต่อจาก slice 3/7: เพิ่ม cursor ของ pointer — state (position/hotspot/visibility/
texture) + วาดบนสุดของ scene ผ่าน vkcomp (ต่อยอด `td_scene_render`)

- `libtd-widget/src/td-cursor.c` (ใหม่) + API ใน `td-widget.h`:
  `td_cursor_create/destroy`, `td_cursor_set_texture`/`_texture` (texture ไม่ถูก
  own), `td_cursor_set_position`/`_position`, `td_cursor_set_visible`/
  `_is_visible`, `td_cursor_rect` (position − hotspot, ขนาดตาม texture;
  `TD_ERR_NOTFOUND` เมื่อซ่อน/ไม่มี texture)
- `td-widget-render.h`/`td-scene-render.c`: `td_cursor_to_layer` (cursor ที่มองเห็น
  → SHM layer) และ `td_scene_render_with_cursor` (วาด scene แล้วต่อ cursor ทับบนสุด;
  cursor ที่ซ่อน/ว่างถูกข้าม) — `td_scene_render` เดิมกลายเป็น wrapper ของตัวใหม่
  (ส่ง `NULL` cursor) พฤติกรรมเดิมไม่เปลี่ยน
- `libtd-widget/tests/test-cursor.c` (ใหม่): state + hotspot rect, การ map เป็น
  layer, ซ่อน/ล้าง texture, และ argument validation
- ต่อ `libtd-widget/tests/test-scene-render.c`: render บน GPU จริง (RADV) —
  cursor สีขาวทับ scene แล้วพิกเซลใน rect เป็นสี cursor, ซ่อน cursor แล้วกลับเป็นพื้นหลัง
- รัน `libtd-widget` tests 5 ครั้ง: 9 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **69 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **69/69 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี cursor-shape จากธีม/ไคลเอนต์, ไม่มี hide-on-typing, และยังไม่ผูก
cursor เข้ากับ event pointer จริงใน `td-compositor`

### หลักฐานที่ทำแล้ว (slice 7 — monitor layout / multi-monitor)

ต่อจาก slice 6: เพิ่มโมเดลการจัดวางจอหลายจอ (multi-monitor + hotplug) — pure model
ที่ compositor ป้อน event hotplug เข้าไป แล้วใช้ route node/pointer ไปยังจอที่ถูกต้อง

- `libtd-widget/src/td-monitor.c` (ใหม่) + API ใน `td-widget.h`:
  `td_monitor_info` (id, `td_rect geometry`, `uint32_t scale`),
  `td_monitor_set_create/destroy`, `td_monitor_count`, `td_monitor_add`
  (เพิ่มใหม่ หรือ **update in place** เมื่อ id ซ้ำ = hotplug re-enumeration),
  `td_monitor_remove` (คงลำดับที่เหลือ), `td_monitor_get` (ตาม index),
  `td_monitor_find` (ตาม id), `td_monitor_at` (หาจอที่บรรจุ point),
  `td_monitor_to_local` (global → local)
- capacity จำกัดแบบมีขอบเขต (8 จอ); เพิ่มเกิน = `TD_ERR_NOMEM`; ขนาดจอ/scale ที่ผิด
  = `TD_ERR_INVALID`; ยัง update id เดิมได้แม้เต็ม
- `libtd-widget/tests/test-monitor.c` (ใหม่): add/update/remove (hotplug),
  lookup ตาม index/id, point routing (ซ้าย/ขวา/นอกรวมถึงค่าติดลบ), global→local,
  capacity + NOMEM, argument validation
- รัน `libtd-widget` tests 5 ครั้ง: 8 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **68 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **68/68 PASS** ไม่มี leak

หมายเหตุ: เป็น layout model ล้วน — ยังไม่ผูก geometry/scale เข้ากับการวาดหรือ DRM
จริง, ยังไม่มี logic ย้ายหน้าต่างเมื่อจอหลุด, และยังไม่ผูกเข้า `td-compositor`

### หลักฐานที่ทำแล้ว (slice 6 — window decoration geometry)

ต่อจาก slice 4/5: เพิ่มเรขาคณิตของ **client-side decoration** ที่ TD วาดเอง (title bar +
border) — เป็น pure geometry ล้วน ไม่มี state/allocation จึงทดสอบง่าย

- `libtd-widget/src/td-decor.c` (ใหม่) + API ใน `td-widget.h`:
  `td_decor_default_style` (border 1, title 28, button 20),
  `td_decor_style_valid`, `td_decor_content_rect` (frame→content),
  `td_decor_frame_rect` (content→frame, inverse), `td_decor_button_rect`
  (ปุ่ม close/max/min ชิดขวา, close ขวาสุด), `td_decor_hit` (คืน
  `TD_DECOR_NONE`/`CONTENT`/`TITLE`/`BORDER`/`CLOSE`/`MAXIMIZE`/`MINIMIZE`)
- content = frame หดด้วย `border` ซ้าย/ขวา/ล่าง + `title_height` ด้านบน; ปุ่ม
  อยู่ใน title bar จึงทดสอบก่อน title; frame ที่แคบเกินไปซ่อนปุ่ม (คืน
  `TD_ERR_NOTFOUND`) แล้วแถวนั้นนับเป็น title; style ที่ผิด (ค่าติดลบ/ปุ่มสูงกว่า
  title bar) คืน `TD_ERR_INVALID`
- `libtd-widget/tests/test-decor.c` (ใหม่): content/frame mapping + inverse,
  ตำแหน่งปุ่มทั้งสาม + การจัดกลางแนวตั้ง, hit test ทุก part + นอก frame,
  undecorated (content==frame), border-only, frame แคบ (ปุ่มถูกซ่อน), frame จิ๋ว
  (clamp w/h = 0), และ argument/style validation
- รัน `libtd-widget` tests 5 ครั้ง: 7 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **67 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **67/67 PASS** ไม่มี leak

หมายเหตุ: เป็นเรขาคณิต/policy ล้วน — ยังไม่วาด decoration จริง (ไม่มี gradient/ขอบ/ไอคอน),
ยังไม่ผูกปุ่มเข้ากับ action (close/max/min) และยังไม่มี pointer grab สำหรับลาก/รีไซส์

### หลักฐานที่ทำแล้ว (slice 5 — frame clock / vsync pacing)

ต่อจาก slice 4: เพิ่มนาฬิกาเฟรม (frame clock) ที่ตัดสินใจว่า compositor ควรวาด
เมื่อไร — เป็น pure model บน time base ที่ inject เข้ามา (`now_ns`) จึง deterministic
และทดสอบได้โดยไม่ต้องมีจอ/vblank จริง

- `libtd-widget/src/td-frame.c` (ใหม่) + API ใน `td-widget.h`:
  `td_frame_clock_interval_from_hz`, `td_frame_clock_create/destroy`,
  `td_frame_clock_set_interval`/`_interval`, `td_frame_clock_start`/`_deadline`,
  `td_frame_clock_should_draw` (1 = วาด, 0 = รอ), `td_frame_clock_present`,
  `td_frame_clock_presented`, `td_frame_clock_skipped`
- `should_draw` คืน 0 ก่อนถึง deadline; คืน 1 เมื่อเลย deadline **และ** มี damage;
  ถ้าไม่มี damage จะนับจำนวน idle frame ที่ข้ามและเลื่อน deadline ให้พ้น `now`
  (ไม่ busy-wait บนจอนิ่ง); `present` ตั้ง deadline ถัดไป = `now + interval`
  (long stall **ไม่** ทำให้เกิด catch-up burst เพราะ re-base จาก `now`)
- `libtd-widget/tests/test-frame.c` (ใหม่): interval จาก hz, validation,
  deadline/roundtrip, draw-when-due + damage, skip-when-idle + counting,
  no-catch-up-after-stall, present/interval
- รัน `libtd-widget` tests 5 ครั้ง: 6 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **66 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **66/66 PASS** ไม่มี leak

หมายเหตุ: เป็น pacing model ล้วน — ยังไม่ผูก vblank/page-flip จริงของ DRM (ต้องมี
จอ) และยังไม่ผูกเข้า event loop ของ `td-compositor`

### หลักฐานที่ทำแล้ว (slice 4 — window-management policy)

ต่อจาก slice 3: เพิ่ม policy การจัดการหน้าต่างบน scene node — maximize/restore,
snap ครึ่งจอ, move/resize ที่ clamp กับ work area, minimize และ focus stack แบบ MRU
(สำหรับ click-to-focus + alt-tab)

- `libtd-widget/src/td-wm.c` (ใหม่) + API ใน `td-widget.h`:
  `td_wm_create/destroy`, `td_wm_set_work_area`/`_work_area`, `td_wm_set_gap`/
  `_gap`, `td_wm_manage`/`_unmanage`/`_is_managed`/`_window_count`,
  `td_wm_move`/`_resize` (clamp ใน work area), `td_wm_maximize`/`_snap_to`/
  `_restore`/`_snap_state`/`_is_maximized`, `td_wm_minimize`/`_is_minimized`,
  `td_wm_focus`/`_focused`/`_focus_next`
- work area ถูก inset ด้วย `gap` รอบด้าน; maximize เต็ม inner area, snap L/R/T ได้
  ครึ่ง area; `move`/`resize` ที่ทำมือจะล้าง snap/maximize state (unsnap) แล้วจำ
  geometry เดิมไว้ให้ `restore`; node ถูก clamp ให้อยู่ใน area เสมอ
- focus = raise node ขึ้นบนสุดของ layer + ดันขึ้นหน้า MRU; `focus_next` หมุน MRU
  (alt-tab); minimize ซ่อน node + ถอดออกจาก MRU, `restore`/`focus` เอากลับ
  (ทุกอย่างผ่าน scene API จึงได้ damage tracking อัตโนมัติ)
- `libtd-widget/tests/test-wm.c` (ใหม่): manage/unmanage, move/resize clamp,
  maximize/restore, snap L/R/T + gap inset, unsnap ตอน move, minimize/restore,
  focus+raise (top ของ render order), alt-tab cycle, และ argument validation
- รัน `libtd-widget` tests 5 ครั้ง: 5 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **65 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **65/65 PASS** ไม่มี leak

หมายเหตุ: เป็น policy บน node ล้วน — ยังไม่มี decoration (วาดขอบ/เงา), ไม่มี
pointer/keyboard grab, ไม่มี layer-shell, ไม่มี UI ของ alt-tab และยังไม่ผูกเข้า
`td-compositor`/vblank

### หลักฐานที่ทำแล้ว (slice 3 — texture upload + วาด scene เป็นพิกเซล)

ต่อจาก slice 1/2: scene graph + workspace ยังเป็นโครงข้อมูลล้วน. slice 3 ปิดช่อง
"ยังไม่วาดจริง" โดย bridge scene → piksel ผ่าน transfer compositor ของ
`libtd-render` (`td_vkcomp_*`)

- `libtd-widget/src/td-texture.c` (ใหม่) + API: `td_texture_create_shm`
  (คัดลอก piksel จาก wl_shm; format 0=ARGB8888, 1=XRGB8888; `stride <= 0` =
  บรรจุแน่น `width*4`), `td_texture_destroy`, `td_texture_{size,shm_format,
  stride,pixels}`
- `libtd-widget/src/td-scene-render.c` (ใหม่) + `td-widget-render.h`:
  `td_scene_build_layers` (map node ที่มองเห็นตาม render order เป็น layer ของ
  `td_vkcomp`: node ที่มี texture = SHM layer โดย dst ถูก clamp ไม่เกินขนาด
  texture; node ที่มีแต่สี = SOLID layer; ไม่มีทั้งคู่ = ข้าม) และ
  `td_scene_render` (composite scene เป็น frame BGRA8 ผ่าน `td_vkcomp_render`;
  scene ว่าง/วาดไม่ได้ = `TD_ERR_NOTFOUND`)
- แยก header: `td-widget.h` **ไม่** include `td-vkcomp.h` อีก (เดิม slice 3
  ทำให้ทุกโมดูลที่ include `td-widget.h` พังตอน build เพราะหา `td-vkcomp.h`
  ไม่เจอ) — ย้าย render API ไป `td-widget-render.h`; เฉพาะโมดูลที่ composite
  จริง (td-compositor, tests) จึง include + link `libtd-render`
- `libtd-widget/tests/test-scene-render.c` (ใหม่): ครึ่ง pure (layer mapping:
  ordering, clamp, solid vs shm vs ข้าม) + ครึ่งวาดจริง (สร้าง texture สีแดง/น้ำเงิน
  ทับกัน → ได้สีของอันบน, node สีเขียว solid, พื้นหลังดำ) รันบน GPU จริง
  `AMD Radeon RX 6600 (RADV NAVI23)` `software=0`; SKIP ครึ่งวาดเมื่อไม่มี ICD
- รัน `libtd-widget` tests 5 ครั้ง: 4 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **64 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **64/64 PASS** ไม่มี leak
- หมายเหตุ: เส้น texture นี้เป็น SHM/CPU upload; dma-buf import (GPU) มีอยู่แล้ว
  ใน `libtd-wayland` (`td-wl-composite.c`) — ยังไม่ผูก scene เข้ากับ
  `td-compositor`/`--serve` และยังไม่มี vblank/frame pacing (ต้องมีจอจริง)

### หลักฐานที่ทำแล้ว (slice 2 — workspace model)

- `libtd-widget/src/td-workspace.c` (ใหม่) + API ใน `td-widget.h`:
  `td_workspace_set_create/destroy` (1..64 workspaces), `td_workspace_count`,
  `td_workspace_active`, `td_workspace_switch`, `td_workspace_assign`,
  `td_workspace_unassign`, `td_workspace_of`, `td_workspace_node_count`
- workspace ที่ active จะแสดง node ของตัวเองและซ่อน node ของ workspace อื่น;
  `switch` เปลี่ยน visibility ผ่าน `td_scene_node_set_visible` (จึงได้ damage
  ต่อ node ที่เปลี่ยนจริง) — สลับไป workspace ที่ active อยู่แล้วเป็น no-op
  ไม่เกิด damage
- `assign` ย้าย node ออกจาก workspace เดิมก่อน (ไม่ซ้ำซ้อน), set ไม่เป็นเจ้าของ
  node → ต้อง `unassign` ก่อนลบ node ออกจาก scene
- `libtd-widget/tests/test-workspace.c` (ใหม่): assign/visibility ตาม active,
  damage ตอนสลับ, no-op ตอนสลับซ้ำ, ย้าย node แล้วซ่อน, unassign, และ
  argument validation
- รัน `libtd-widget` tests 5 ครั้ง: 3 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **63 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **63/63 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี transition/animation ระหว่างสลับ workspace และยังไม่ผูก
workspace เข้ากับ input (`td-compositor`)

### หลักฐานที่ทำแล้ว (slice 1 — scene graph + damage tracking)

- `libtd-widget/src/td-scene.c` (ใหม่) + API ใน `td-widget.h`:
  `td_scene_create/destroy`, `td_scene_add/remove`,
  `td_scene_node_set_geometry/layer/visible/opaque/texture`,
  `td_scene_node_raise/lower`, `td_scene_node_get_info`,
  `td_scene_render_node` (index 0 = ล่างสุด), `td_scene_node_at` (top-most
  visible ที่จุดนั้น), และ damage (`td_scene_damage`/`take_damage`/
  `invalidate_all`)
- ลำดับการวาด: 6 layers (BACKGROUND → LOCK) + คงลำดับภายใน layer;
  raise/lower/ย้าย layer ทำ reorder ให้ array เรียงตาม render order ตรง ๆ
- damage เป็น bounding box ของ rect ที่เปลี่ยน (geometry เปลี่ยน = union
  เก่า+ใหม่); `take_damage` คืนค่าแล้วล้าง; `NOTFOUND` เมื่อไม่มีอะไรเปลี่ยน
- `libtd-widget/tests/test-scene.c` (ใหม่): ตรวจ render order ข้าม layer,
  raise/lower, ย้าย layer, hit testing, node state, damage rect (รวม union
  ตอนย้าย), invalidate_all, "ไม่ redraw ซ้ำเปล่า", และ argument validation
- รัน `libtd-widget` tests 5 ครั้ง: 2 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **62 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **62/62 PASS** ไม่มี leak

หมายเหตุ: ยังเป็นซอฟต์แวร์ล้วน (ไม่มี texture upload/วาดจริง, ไม่ผูก vblank —
ต้องมีจอจริงจึงวัด latency/frame pacing ได้)

### หลักฐานที่ทำแล้ว (slice 24 — per-window workspace visibility)

- `libtd-wayland`: แต่ละ `td_wl_window` มี `workspace` (สร้างใหม่ = workspace ที่
  ใช้งานอยู่), server มี `active_workspace` (`TD_WL_MAX_WORKSPACES` = 8) และ API
  `td_wl_server_set_active_workspace` / `_window_workspace` /
  `_window_set_workspace` / `_visible_window_count`; `td_wl_window_info` รายงาน
  `workspace` + `visible`
- **หน้าต่างที่อยู่คนละ workspace ถูกข้ามจริง** ทั้ง 3 ทาง: GPU composite
  (`td_wl_server_composite`), hit test (`td_wl_server_window_at`) และ focus
  (สลับแล้วโฟกัสย้ายไปหน้าต่างบนสุดของ workspace ใหม่; ถ้าไม่มี = ไม่มีโฟกัส)
- `td-compositor`: `/run/tmos/workspace/cmd` (`next`/`prev`/`select N`) เรียก
  `td_wl_server_set_active_workspace` จริง และ publish
  `/run/tmos/workspace/state` = `active=N`, `count=4`, `visible=M`
- fixture ใหม่ `libtd-wayland/tests/test-wayland-workspace.c`: หน้าต่าง 2 ใบ,
  ซ่อน/แสดงตาม workspace, hit test, focus drop เมื่อย้ายหน้าต่างที่โฟกัสออก,
  bounds (`TD_WL_MAX_WORKSPACES`, NULL args) — ผ่านในชุดเทสต์ 40/40 ของโมดูล
- QEMU desktop gate: `workspace-switch` + `workspace-visibility` (โพสต์สลับ
  Super+PgDn → `workspace: active=1 visible=N` + state file)

หมายเหตุ: ยังไม่มีการย้ายหน้าต่างระหว่าง workspace ด้วยเมนู/ลาก และยังไม่ผูก
alt-tab/snap/maximize เข้ากับ event loop ของ `--serve`

## ความเสี่ยง (Risks)

| ความเสี่ยง | บรรเทา |
|---|---|
| damage tracking ผิด → ภาพค้าง/กระพริบ | เทสต์ region + เทียบ screenshot |
| hotplug KMS race | state machine + เทสต์จำลอง |
