# TD — TMOS Desktop (C17, modular)

TD = display server + WM + shell + settings + greeter + app stack เขียนเองด้วย
C17 แยกเป็น **27 โมดูลอิสระ** (build/ติดตั้ง/อัปเดต/ถอดแยกกันได้)

> AI/agent เริ่มที่ [`../../docs/td/AI-START-HERE.md`](../../docs/td/AI-START-HERE.md)
> สถาปัตยกรรม/การตัดสินใจ/สเปกหน้าตา: [`../../docs/tmos-desktop-c-only-plan-2026-12-10.md`](../../docs/tmos-desktop-c-only-plan-2026-12-10.md)

## สถานะ

- **M0 (Foundations) — เสร็จ** : โครง 27 โมดูล + contract/ABI + `libtd-core` +
  `libtd-config` + เครื่องมือตรวจ
- **ล่าสุด (2026-12-15) — desktop image บูตใน QEMU ใช้งานได้** :
  `M8_DESKTOP=1` ประกอบ image ที่ systemd เปิด `td-session.service` →
  `td-compositor --serve --auto` (KMS 1280x800@75 + page flip ผ่าน lavapipe)
  + `td-shell` panel (1280x24) + virtio-gpu/input modules + lavapipe ICD ;
  `td-compositor --evdev` อ่าน `/dev/input` จริงแล้ว (`--auto` = scanout เมื่อมี
  จอ + fallback headless) ; `make m8-desktop` ผ่าน 25 checks (frame pixel hash,
  panel, evdev 6/6, QMP-injected click/key/Enter → Overview search + launch,
  app server health) และ
  `make m8-desktop-negative` พิสูจน์ว่าไม่ผ่านถ้าไม่มี input ; `make m8-desktop-run`
  เปิด image เดียวกันบนจอ QEMU (gtk) แบบไม่มี auto poweroff เพื่อใช้งานจริง ;
  **`make td-full-desktop`** compose full Fedora 44 root (147 packages, ไม่มี
  GNOME/nodejs, rootless ผ่าน `tools/td-full-rootfs.sh`) แล้วบูตเข้า TD desktop
  ใน QEMU ผ่าน **27 checks** + negative control ; **logout→greeter→login + Settings UI + dbus-broker + settingsd/trayd/portal + tray icons/activate + portal FileChooser dialog + multi-select + multi-directory + filters + tray popup menu + media-key OSD + MPRIS panel ผ่าน QEMU gate 63 checks** ; `make acceptance` 12/12 gates
  (hardware ยัง NOT RUN)
- **M1 (Bring-up) — กำลังทำ** : `libtd-render` (DRM/KMS enumerate + selection,
  ADDFB2 + SETCRTC modeset + PAGE_FLIP + vblank wait + flip state machine,
  scanout modifier/PRIME/fb, Vulkan ICD dlopen + instance + device/queue +
  VkImage tiling DRM modifier + dmabuf export, `td-render-probe`),
  `libtd-input` (evdev decode/scan + keymap US/Thai Kedmanee + UTF-8, seat
  state machine + VT ioctls + logind TakeControl/Inhibit + signal pump,
  `td-input-probe`), `libtd-dbus` (D-Bus wire codec + live Unix-socket
  transport/auth + array/dict/variant marshalling + logind
  Can*/ListSessions/TakeControl/Inhibit with SCM_RIGHTS + signal AddMatch/decode)
  และ `td-compositor` bring-up + scanout attempt ;
  **แก้บั๊ก enumeration/PRIME (2026-12-11)** — เดิมรายงาน 0 connector ทั้งที่จอต่อจริง
  (รวม 3 บั๊ก: GETCONNECTOR รอบสอง EFAULT, ค่า CONNECTED/DISCONNECTED สลับ,
  `struct drm_prime_handle` เรียงฟิลด์ผิด) ตอนนี้เจอ output จริง `DP-1` 1920x1080@60
  และไปถึง `ADDFB2` สำเร็จ (fb=508) — `SETCRTC` บนเครื่องนี้ยังล้มเพราะ GNOME เป็น
  DRM master, input ยังเปิด `/dev/input/*` ไม่ได้ ;
  **ด่าน QEMU (llvmpipe) ผ่าน (2026-12-11)** — `tools/qemu-m1-guest.sh` บูตเคอร์เนลโฮสต์
  ใน QEMU + virtio-gpu โดยไม่ต้อง root: เจอ `Virtual-1 1280x800@75`, lavapipe โหลดได้,
  สร้าง scanout image + export dmabuf ได้ แต่ PRIME import ล้ม (`ENODEV` — llvmpipe เป็น
  software device ไม่ได้ผูกกับ DRM) จึงเพิ่ม **fallback native KMS dumb buffer**
  (`td_kms_dumb_create/map/destroy`) ให้ `td-compositor` เติม gradient → `DUMB`+`ADDFB2`
  → `SETCRTC` สำเร็จ → **page-flip + vblank ผ่าน** (`user_data=1`); guest เปิด input
  ได้ (4/4) ;
  ยังเหลือยืนยันบนจอ AMD จริง + input จริง + TTY switch + live seat arbitration
  (ASan/leak ผ่าน; ดู `docs/td/M1-bringup.md`)
- **M2 (Wayland server) — กำลังทำ** : `libtd-wayland` — server core
  (`wl_display` + ผูก event loop เข้า epoll ของ `libtd-core`, socket) และ core
  protocol: `wl_compositor`(v4)→`wl_surface`/`wl_region`, `wl_shm`(v1)→
  `wl_shm_pool`/`wl_buffer` (mmap read-only + refcount, ส่ง `wl_buffer.release`,
  frame callback), `wl_seat`(v5)→`wl_keyboard`/`wl_pointer` (keymap XKB_V1 +
  key/motion dispatch) และ `wl_output`(v4), `xdg_wm_base`(v6)→`xdg_surface`→
  `xdg_toplevel`/`xdg_popup` + `xdg_positioner` (generate จาก `protocols/
  xdg-shell.xml` ด้วย wayland-scanner), `zwp_linux_dmabuf_v1`(v3)→
  `zwp_linux_buffer_params_v1` (`create`/`create_immed`, ตรวจ geometry +
  `DMA_BUF_IOCTL_SYNC` ว่าเป็น dma-buf จริง, generate จาก `protocols/
  linux-dmabuf-v1.xml`), `wp_presentation`(v1)→`wp_presentation_feedback`
  (`presented`/`discarded`, timestamp synthetic 60 Hz; generate จาก
  `protocols/presentation-time.xml`), `zxdg_decoration_manager_v1`(v1)→
  `zxdg_toplevel_decoration_v1` (ตอบ `client_side`; generate จาก
  `protocols/xdg-decoration-unstable-v1.xml`), `wp_viewporter`(v1)→
  `wp_viewport` (crop/scale validate; generate จาก `protocols/viewporter.xml`),
  `wp_fractional_scale_manager_v1`(v1)→`wp_fractional_scale_v1` (ส่ง
  `preferred_scale` 1.0x; generate จาก `protocols/fractional-scale-v1.xml`)
  และ `wp_single_pixel_buffer_manager_v1`(v1) → 1×1 solid `wl_buffer`
  (generate จาก `protocols/single-pixel-buffer-v1.xml`), และ
  `wp_cursor_shape_manager_v1`(v1)→`wp_cursor_shape_device_v1` (`get_pointer` +
  `set_shape` validate; generate จาก `protocols/cursor-shape-v1.xml` ซึ่งต้อง
  vendor `protocols/tablet-unstable-v2.xml` ด้วย) ; เทสต์ client จริงสร้าง
  surface + commit shm buffer, รับ key/motion, ทำ toplevel configure/ack,
  ส่ง dma-buf จริง (ผ่าน `/dev/udmabuf`) ให้ server import สำเร็จ, รับ
  presentation feedback (`presented` + `discarded`), รับ decoration configure,
  set viewport source/destination, รับ fractional `preferred_scale`, สร้าง
  single-pixel buffer และ set cursor shape สำเร็จ, และ map toplevel 2 ใบพร้อม
  กันเป็น multi-window scene (cascade + stacking + click-to-focus/keyboard
  focus routing) ; และ GPU composing ของ window scene ใน `libtd-wayland`
  (`td-wl-composite.c`: retain buffer ที่ commit, สร้าง layer ต่อ window แล้ว
  composite ผ่าน `td-vkcomp` ของ `libtd-render` — transfer-only Vulkan import
  dma-buf (`VK_EXT_image_drm_format_modifier`) + อัปโหลด shm, blit bottom→top
  ลง output BGRA8 แล้ว copy กลับเป็นพิกเซลจริงบน device จริง) ; รองรับ core
  `wl_subcompositor`/`wl_subsurface` (`td-wl-subsurface.c`: `get_subsurface` +
  set_position/place_above/place_below/set_sync/set_desync + validation
  bad_surface/bad_parent, เก็บ placement/z-order/sync — ยังไม่ composite pixel
  ของ child เข้า parent) ; และพิสูจน์ dma-buf จาก client จริง composite บน GPU
  โดยไม่ copy ผ่าน CPU (`test-wayland-composite-dmabuf.c`: client ส่ง dma-buf
  ผ่าน `zwp_linux_dmabuf_v1` → import เป็น `VkImage` → blit → readback, pixel
  ตรงกับสีของ client) ; และ clipboard/selection
  (`td-wl-data-device.c`: `wl_data_device_manager` + source/device/offer,
  set_selection กระจาย offer ไปยัง device อื่น, `receive` forward เป็น
  `wl_data_source.send` โอนข้อมูลจริงผ่าน pipe; `td-clipboard.c`: store
  ฝั่ง server เก็บ mime→bytes ของ regular/primary selection + text history
  ใหม่สุดก่อน สำหรับ clipboard UI + `td_clipboard_capture` อ่าน pipe เข้า store
  + `td_clipboard_capture_to` อ่าน pipe แล้ว forward ไป destination (tee)
  และผูกเข้า receive path จริงแล้ว (`data_offer_receive` / `primary_offer_receive`
  tee ผ่าน pipe เข้า store + ส่งต่อ destination; เข้าถึงด้วย
  `td_wl_server_clipboard[_get]`) + tee แบบ non-blocking บน `td_loop`
  (`td-wl-capture.c`: `td_wl_capture_begin` ลงทะเบียน read end กับ loop,
  callback drain → store+destination, finalize ที่ EOF; fallback sync) +
  เขียน destination ผ่าน `td_wl_write_nosigpipe` (`td-wl-write.h`: กัน SIGPIPE
  เมื่อ client ปิด pipe → ได้ EPIPE) ) ; และ `xdg-output` v3
  (`td-wl-xdg-output.c`: `zxdg_output_manager_v1` → logical_position/size +
  name/description ของ virtual output; `done` เฉพาะ v1/v2, ไม่ส่งใน v3) ;
  และ primary selection (`td-wl-primary-selection.c`:
  `zwp_primary_selection_device_manager_v1` สำหรับ middle-click paste,
  set_selection กระจาย offer ไปยัง device อื่น, receive forward เป็น
  source.send โอนข้อมูลจริงผ่าน pipe) ; และ xdg-activation
  (`td-wl-activation.c`: `xdg_activation_v1` token → done, `activate` ตรวจ
  token single-use แล้ว raise+focus หน้าต่างเป้าหมาย) ; และ
  pointer-constraints/relative-pointer (`td-wl-pointer-constraints.c`:
  `zwp_pointer_constraints_v1` lock ระงับ motion / confine clamp กับ surface,
  `zwp_relative_pointer_manager_v1` ส่ง relative_motion delta ทุกครั้ง) ;
  และ `td-compositor`
  มีโหมด `--serve` ที่รันเป็น Wayland server จริง (ติดตั้ง global ครบ 20 ตัว,
  รับ client จริง, SIGINT/SIGTERM shutdown; พิสูจน์ด้วยเทสต์ที่ exec โปรแกรมจริง
  แล้วให้ libwayland-client จริงต่อเข้า bind) และ `--render-demo` ที่ประกอบ desktop
  ด้วย libtd-widget บน GPU พร้อม self-check พิกเซล; ยังเหลือ vblank จริง +
  scanout/display ของ frame และ Chromium DoD
  (ดู `docs/td/M2-wayland-server.md`)
- **M3 (Scene graph & WM) — กำลังทำ** : `libtd-widget` — scene graph
  (`td-scene.c`: 6 layers BACKGROUND→LOCK, render ordering, raise/lower,
  ย้าย layer, node state, hit testing) + damage tracking (bounding-box;
  `take_damage` คืนแล้วล้าง, `NOTFOUND` เมื่อไม่มีอะไรเปลี่ยน = ไม่ redraw ซ้ำ
  เปล่า) + workspace model (`td-workspace.c`: assign/unassign node, `switch`
  เปลี่ยน visibility + damage, สลับไป workspace เดิมเป็น no-op) + texture upload
  (`td-texture.c`: `td_texture_create_shm` จาก wl_shm) + วาด scene เป็นพิกเซลจริง
  (`td-scene-render.c` + `td-widget-render.h`: `td_scene_build_layers`/
  `td_scene_render` ผ่าน `td-vkcomp` ของ `libtd-render` — SHM/SOLID layer,
  พิสูจน์พิกเซลบน GPU จริง RADV) + window-management policy (`td-wm.c`:
  maximize/restore, snap ซ้าย/ขวา/บน, grid tile, move/resize clamp กับ work
  area + gap, reserved-edge work area (panel), minimize, MRU focus + alt-tab) + frame clock (`td-frame.c`: interval จาก hz,
  `should_draw`/`present`, skip idle frame + ไม่มี catch-up burst หลัง stall) +
  window decoration geometry (`td-decor.c`: frame↔content, ปุ่ม close/max/min,
  hit test title/edge/button/content) + monitor layout (`td-monitor.c`: set ของ
  จอ id/geometry/scale, add/update/remove สำหรับ hotplug, point routing, global→local) +
  cursor (`td-cursor.c`: position/hotspot/visibility + shapes + auto-hide +
  `td-cursor-theme.c` shape→glyph theme + วาดบนสุดผ่าน
  `td_scene_render_with_cursor`) + alt-tab switcher (`td-switcher.c`: snapshot
  MRU, next/prev, commit + `td_wm_stack_count/_stack_at`) + workspace transition
  (`td-transition.c`: slide/fade clock 0..1000 + slide-offset/fade-alpha helpers) +
  transition-aware desktop slide (`td_desktop_render_shifted`) +
  pointer grab (`td-grab.c`: move/resize drag, delta จากจุดกด, clamp ผ่าน WM) +
  keyboard grab (`td-keygrab.c`: route ตาม serial ไป owner) +
  decoration rendering (`td-decor-render.c`: border/title/ปุ่ม เป็น SOLID layer +
  `td_decor_render`, พิสูจน์พิกเซลบน GPU จริง) + window/desktop composition
  (`td-desktop-render.c`: `td_window_build_layers` = decoration+content,
  `td_desktop_render` = หน้าต่างที่ตกแต่ง+focus+cursor,
  `td_desktop_render_panels` = panel/overlay band background/bottom/top/overlay) +
  alt-tab switcher popup
  (`td-switcher-render.c`: panel + thumbnail + ไฮไลต์รายการที่เลือก) ;
  wlr-layer-shell (`libtd-wayland/src/td-wl-layer-shell.c`: panel/wallpaper/
  overlay, configure จาก anchor+margin, ack/map, `layer_at`) + ต่อเข้า
  `td-compositor --serve` (20 globals) ;
  ยังไม่มี popup UI อื่น besides switcher, ผูก vblank/page-flip จริง,
  และยังไม่ผูก layer surface เข้า renderer จริง (ดู `docs/td/M3-scene-wm.md`)
- **M4 (Shell UI) — กำลังทำ** : theme tokens "apps" ตามสเปก 4.6.1
  (`libtd-widget/src/td-theme.c`: 19 สี canonical `0xRRGGBBAA` — panel/menu/
  elevated/hover/cc-bg/cc-surface/border/text/muted/error/accent/selection ฯลฯ,
  `radius=0`, border 1px, ไม่มีเงา/แอนิเมชัน) + Control Center state
  (`td-cc.c`: Super+A toggle open/close, quick toggles, volume/brightness
  sliders, power page แยก) + app-grid allowlist model (`td-appgrid.c`:
  parse `/etc/tmos/app-grid.conf` `mode=allowlist|all` + `allow`, atomic
  reparse, `td_appgrid_allows`) + shell chrome state/นาฬิกา (`td-shellstate.c`:
  Overview/top-bar visibility 4.6.2 + blur 60 + ซ่อน thumbnails, `td_clock_*`
  12h Asia/Bangkok + civil date/month name) + OSD เสียง/ความสว่าง (`td-osd.c`:
  show/step + level per-kind + auto-hide 2s) + keymap/Super-tap (`td-keymap.c`:
  Super+A→Control Center, Super+C→TMC, Super+L→lock, (Print/screenshot = out of scope, D13),
  Super+PgUp/PgDn→workspace, Super tap→Overview)
  + screenshot UI (`td-screenshot.c`: full/region, drag/clamp, default filename
  Bangkok) + widget set (`td-widgets.c`: button/toggle/slider geometry+hit +
  list + popup/modal placement, `td_rect_contains`) + entry พร้อม caret UTF-8
  (`td-entry.c`) + calendar month grid (`td-calendar.c`) + app-grid layout/search
  (`td-grid.c`) + theme control colours (`td_theme_control` in `td-theme.c`)
  + overlay layout (`td-layout.c`: Control Center/OSD/power modal)
  + en/th UI strings (`td-i18n.c`)
  + app registry/launch (`td-apps.c`)
  ยังไม่มี widget/หน้าจอ
  (ดู `docs/td/M4-shell-ui.md`)
- **M5 (Config/Settings) — เริ่มแล้ว** : shortcut table ครบ 6 รายการ
  (`libtd-widget/src/td-keymap.c` + `td-widget.h`: `td_keymap_default` 6 bindings,
  `td_action_name`/`td_action_parse`, `td_key_parse`/`td_chord_parse`,
  `td_keymap_parse` ตาราง `chord = action`) + typed values + per-module schema
  (`libtd-config/src/td-schema.c`: `td_config_parse_int/bool`,
  `td_config_get_int/bool`, `td_config_set_int/bool`, `td_config_schema`
  defaults + validate) + schema version + migration (`libtd-config/src/td-migrate.c`:
  `config-version` + `td_config_migrate` + `td_config_apply_renames`)
  + power/idle/blank/lock policy (`libtd-config/src/td-power.c`: `td_power_policy`
  defaults + from config, `td_power_at`) + keyboard layout en/th + toggle
  (`libtd-config/src/td-kbd.c`: `td_kbd_*` + Ctrl+Space chord) + media keys
  (`libtd-config/src/td-media.c`: key→action + target + delta + mute)
  + settings panel registry (`libtd-config/src/td-panels.c`: 14 panels, default
  Wi-Fi/Network + Mouse, config override) + `td-settingsd --dump` (ไบนารีจริง
  โหลด config/apply defaults/validate/reject ค่าผิด) + `td-settings --list`
  (ไบนารีจริงสร้าง/print panel registry จาก config) + `td-settings --get/--set`
  (อ่าน/เขียนค่า config จริง + save) + configurable shortcuts
  (`libtd-config/src/td-shortcuts.c`: `shortcut-<action>` override + serialize
  → `td_keymap_parse`, `td-settings --shortcuts`) + feature toggles
  (`libtd-config/src/td-features.c`: animations/overview-blur/topbar-hidden/
  notifications + defaults) + `td-shell` อ่าน config (`--dump` resolve
  feature+shortcut → keymap) + `td-shell --polkit-dump` bridges the polkit
  Authority→agent→prompt path (BeginAuthentication decode → prompt
  queue/answer → AuthenticationAgentResponse2 round-trip + CheckAuthorization)
  + `td-shell --serve --bus-fd N` registers as a polkit authentication agent on
  an inherited bus and answers BeginAuthentication via the prompt model +
  AuthenticationAgentResponse2 (`test-shell-agent-serve.c`) +
  `td-shell --media-key KEY [--ctl P] [--step N]` hosts the media-key → audio →
  OSD pipeline (decode key → apply to the mixer → optional real-card write →
  update the OSD model; `test-shell-media.c`) +
  `td-shell --clipboard-dump` builds the clipboard history panel model from
  stdin (newest first + dedupe → labels + selected paste;
  `test-shell-clipboard.c`) +
  `td-shell --control-center` drives the Control Center model (Super+A
  open/close, quick toggles, sliders, power modal; `test-shell-cc.c`) +
  `td-shell --calendar [--year Y --month M]` prints the top-bar month grid
  (`test-shell-calendar.c`) +
  `td-shell --apps-search QUERY [--allowlist FILE]` hosts the overview app
  search (seed apps + allowlist → `td_apps_filter`; `test-shell-apps.c`) +
  `td-shell --mpris-panel` hosts the MPRIS player registry (two players,
  metadata/status/loop/volume, active switch, play/pause/tick/seek;
  `test-shell-mpris.c`) +
  `td-shell --shell-state` drives the shell chrome/Overview model (Super
  toggle, top-bar visibility, backdrop blur; `test-shell-state.c`) +
  `td-shell --theme` prints the default "apps" theme (flat) + resolved control
  colours (`test-shell-theme.c`) +
  `td-shell --wallpapers` builds the wallpaper registry from JSON (pick/assign
  per monitor, animated decode-limit; `test-shell-wallpapers.c`) +
  `td-shell --transition` runs the workspace-switch animation clock (slide
  offsets + fade alphas; `test-shell-transition.c`) +
  `td-shell --decor` prints the decoration style + geometry/hit-tests and
  `td-shell --grid` lays out the app grid (columns/rows/cell rects/hit;
  `test-shell-decor.c`, `test-shell-grid.c`) +
  `td-shell --frame-clock` runs the vsync frame-pacing clock (should_draw /
  present, idle-skip, no catch-up; `test-shell-frame.c`) +
  `td-shell --controls` drives the button/toggle/slider/list widget models
  (hover/press/release/disable, click, value clamp/value_at, list rows/row rects;
  `test-shell-controls.c`) +
  `td-shell --monitors` drives the monitor-layout model (add/get/find, point
  routing, global→local, in-place re-add, remove + errors;
  `test-shell-monitors.c`) +
  `td-shell --entry` drives the single-line text entry (UTF-8-safe editing,
  caret, byte vs codepoint, password masking) + Super-tap detection
  (`test-shell-entry.c`) +
  `td-shell --screenshot` drives the screenshot UI state (full/region,
  drag/clamp, empty-confirm, cancel, Bangkok filename;
  `test-shell-screenshot.c`) +
  `td-shell --keymap` prints the default shell bindings and parses a custom
  `chord = action` config (rejects malformed lines; `test-shell-keymap.c`) +
  `td-shell --workspace` drives the workspace-set model over a scene (assign,
  switch active, node visibility + per-workspace counts, re-assign, unassign +
  errors; `test-shell-workspace.c`) +
  `td-shell --keygrab` drives the keyboard-grab model (begin with a serial,
  route to owner vs focus, stale-serial end rejected, end + errors;
  `test-shell-keygrab.c`) +
  `td-shell --cursor` drives the cursor state + shape→glyph theme (glyph
  lookup, apply-theme, rect math) and hide-on-typing auto-hide
  (`test-shell-cursor.c`) +
  `td-shell --wm` drives the window-management policy (manage/focus, MRU
  alt-tab cycle, gap + panel reserves, maximize/snap/restore, minimize, clamped
  move/resize, tile; `test-shell-wm.c`) +
  `td-shell --switcher` drives the alt-tab switcher over the WM (snapshot MRU,
  step/wrap selection, at/selected, commit → focus, cancel, empty-WM NOTFOUND;
  `test-shell-switcher.c`) +
  `td-shell --grab` drives the interactive pointer grab (move vs resize from the
  press point, clamped through the WM, end, motion-after-end,
  unmanaged/bad-kind errors; `test-shell-grab.c`) +
  `td-shell --osd` drives the volume/brightness OSD model (defaults, show, step
  clamping, auto-hide tick, hide, per-kind levels, delay=0, kind names;
  `test-shell-osd.c`) +
  `td-shell --mpris` drives the MPRIS media-player model + registry
  (metadata/label, status/loop parse, capability-gated controls,
  tick/end-of-track, volume clamp, seek clamp, registry add/find/active/remove;
  `test-shell-mpris-model.c`) +
  `td-shell --i18n` drives the en/th UI-string model (default lang, code/parse
  of locales, full en+th tables, out-of-range/fallback handling;
  `test-shell-i18n.c`) +
  `td-shell --layout` drives the screen-anchored overlay geometry (top-right
  popup, bottom-centre OSD, centred power modal, clamp + invalid cases;
  `test-shell-layout.c`) +
  `td-shell --tray` drives the StatusNotifier tray model (register/replace,
  status updates + counts, per-item menu with toggle ids, context menu +
  "Close app", activate, remove + errors; `test-shell-tray.c`);
  ยังไม่ผูก `libtd-config` store จริง / `td-settingsd` /
  `td-settings` GUI (ดู `docs/td/M5-config-settings.md`)
- **M6 (Greeter/Session/Lock) — เริ่มแล้ว** : lock/login geometry + lock state
  (`libtd-widget/src/td-lock.c` + `td-widget.h`: 440×82 entry / 440×50 button /
  glyph 44px + 6px spacing / user row 100 + chip 110 + username 38,
  `td_lock_layout`, `td_lock` state + masked UTF-8 entry + `td_lock_submit`)
  + greeter user list + selection (`libtd-widget/src/td-greeter.c` +
  `td-widget.h`: `td_greeter_add_user`/`count`/`username_at`/`display_at`/
  `avatar_at`/`label_at` + `td_greeter_select`/`selected`) + `td-greeter --dump`
  bring-up (builds the user list on the real binary;
  `td-greeter/tests/test-greeter-dump.c`)
  + session plan + lifecycle (`libtd-core/src/td-session.c` + `td-core.h`:
  `td_session_plan_default` compositor/shell/settingsd/tray/portal + env +
  FSM; `td-session --dump`)
  + session desktop entry (`libtd-core/src/td-session.c`:
  `td_session_desktop_entry`/`_get`/`_validate` + `DesktopNames=TD`)
  + display-manager systemd unit model (`libtd-core/src/td-session.c`:
  `td_display_manager_service_unit`/`_validate`, section-aware INI reader)
  + wallpaper player model (`libtd-widget/src/td-wallpaper.c`: mode
  gdm/lock/desktop + scheme dark/light + still/animated 30 FPS/≤1280×720 +
  per-monitor override + `td_wallpapers_parse` JSON config + `td_wallpapers_load_file`)
  + `td-lock --dump` bring-up (creates the layout + walks the lock state on the
  real binary; `td-lock/tests/test-lock-dump.c`)
  + polkit agent + prompt model (`libtd-widget/src/td-polkit.c`: square apps
  prompt radius 0 / 20em field / centred square dots / no caret / no scrim +
  FIFO request queue; `libtd-dbus/src/td-polkit.c`: BeginAuthentication/
  CancelAuthentication decode + RegisterAuthenticationAgent build/parse +
  CheckAuthorization build/response + CancelCheckAuthorization +
  AuthenticationAgentResponse2 build/parse);
  ยังไม่มี UI จริง/PAM/polkit D-Bus (ดู `docs/td/M6-greeter-session-lock.md`)
- **M7 (Portal/Tray/Audio) — เริ่มแล้ว** : `libtd-audio` PCM/mixer model
  (`libtd-audio/src/td-audio.c` + `td-audio.h`: device registry
  playback/capture + channels/rate, active route, controls min/max/value/mute,
  percent↔raw conversion, step/volume/mute helpers, media-key → audio bridge
  `td_audio_mixer_apply_media` + end-to-end `td_audio_handle_media_key`
  (keycode → apply → optional real-card write, reporting target/level/mute)) + real PCM probe on `/dev/snd`
  (`td-alsa.c`: `td_audio_probe_pcm`/`_scan` via SNDRV_PCM_IOCTL_INFO, silent;
  `td_audio_play_silence` runs hw-params/prepare/write-zeros/drain)
  + `td_audio_play_samples` (same path with caller S16_LE samples) and pure
  `td_audio_tone_fill` (sine tone, no libm; hardware opt-in plays a 440 Hz
  tone) + real
  control/mixer read (`td_audio_probe_ctl`/`_ctl_scan` via
  SNDRV_CTL_IOCTL_CARD_INFO + `td_audio_ctl_read` named simple-mixer element
  via ELEM_INFO/ELEM_READ, read-only, loaded by `td_audio_mixer_apply_ctl`,
  and `td_audio_mixer_load_card` folds a whole card → device + preferred level
  control + route + `td_audio_ctl_write` (ELEM_WRITE, all channels, clamp;
  hardware write opt-in under TD_TEST_AUDIO_HW) + `td_audio_mixer_load_default`
  (scan /dev/snd, pick the first card with a level control) +
  `td_audio_mixer_write_control` (model control → real card, mute writes the
  element minimum)); ยังไม่มี playback เสียงจริง/hw mixer UI
  + tray (StatusNotifier) model (`libtd-widget/src/td-tray.c`: item registry
  id/title/icon/status, per-item menu (entries keep their dbusmenu id and
  checkbox/radio toggle state), left-click activate, right-click context
  menu ending with "Close app") + StatusNotifier D-Bus codec
  (`libtd-dbus/src/td-tray-dbus.c`: item a{sv} decode, Activate/Secondary/
  ContextMenu/Scroll, RegisterStatusNotifierItem/Host, RegisteredStatusNotifier
  Items + com.canonical.dbusmenu codec `libtd-dbus/src/td-dbusmenu.c`:
  GetLayout/Event/AboutToShow builders + GetLayout `(u(ia{sv}av))` decode into a
  flat pre-order menu, including checkbox/radio `toggle-type`/`toggle-state`)
  + `td-trayd --dump` bring-up (builds the tray on
  the real binary plus the MPRIS panel row: players/status/title/label, active
  selection, play-pause/stop; `--wire-item` encodes an a{sv} and registers the
  codec-decoded item; `td-trayd/tests/test-trayd-dump.c`) + `td-trayd --serve
  --bus-fd N` live StatusNotifierWatcher (RegisterStatusNotifierItem/Host,
  StatusNotifierItemRegistered signal, Properties.Get, items dropped on
  NameOwnerChanged via StatusNotifierItemUnregistered; the watcher resolves
  each item with Properties.GetAll into the td_tray model; mock-bus
  `td-trayd/tests/test-trayd-serve.c`) + MPRIS client
  (`--serve --mpris-name NAME`: Properties.GetAll into the panel player and
  follow PropertiesChanged; `td-trayd/tests/test-trayd-mpris-serve.c`) + MPRIS
  control dispatch (`--mpris-control ACTION`: play/pause/playpause/next/
  previous/stop/seek (+`--mpris-seek-us`) / volume (+`--mpris-volume PCT`) /
  loop (+`--mpris-loop STATUS`) / shuffle (+`--mpris-shuffle 0|1`) — the last
  three are Properties.Set `ssv` of the writable Volume/LoopStatus/Shuffle
  properties;
  `td-trayd/tests/test-trayd-mpris-control.c`) + tray item method dispatch
  (`--tray-action ACTION`: Activate/SecondaryActivate/ContextMenu/Scroll sent to
  a registered item; `td-trayd/tests/test-trayd-item-action.c`) + tray item menu
  fetch (`--serve`: when an item's `Menu` property points at an object, the
  watcher calls `com.canonical.dbusmenu.GetLayout` and adds each entry to the
  tray model's per-item menu, keeping its dbusmenu id; `--menu-click ROW` sends
  `com.canonical.dbusmenu.Event(clicked)` for that entry; `--menu-open` sends
  `com.canonical.dbusmenu.AboutToShow` before the layout fetch; `--tray-close`
  finds the item's own quit entry (`td_tray_menu_find_label`) and sends its click
  `Event` (graceful close); `td-trayd/tests/test-trayd-serve.c`)
  + clipboard history panel model (`libtd-widget/src/td-clipboard-ui.c`,
  `td_clipui_*`: newest-first, dedupe+pin, cap, selection/move, paste,
  one-line label; `libtd-widget/tests/test-clipboard-ui.c`)
  + MPRIS media-player model (`libtd-widget/src/td-mpris.c`: metadata title/album/
  artists, status stopped/paused/playing, loop/shuffle, position/length/volume,
  position tick (clamp+stop at the end), capability-gated
  play/pause/play_pause/stop/seek + label) + player registry +
  active selection (`td_mpris_registry_*`) + MPRIS D-Bus property codec
  (`libtd-dbus/src/td-mpris-dbus.c`: parse GetAll/PropertiesChanged `a{sv}`;
  build GetAll/Get/SetVolume/Play-Pause/Seek; `td_dbus_r/w_double` added)
  + portal codec (`libtd-dbus/src/td-portal.c`: OpenURI/FileChooser.OpenFile
  request parse + options a{sv} s/u/b + response `u` / `(ua{sv})` results["uris"]
  + request handle/token + method dispatch OpenURI/OpenFile/ReadAll/Read/
  Screenshot + Settings store/codec (Read/ReadAll request + `v`/`a{sv}` string
  response) + Screenshot codec (request `sa{sv}` + `(ua{sv})` results["uri"]))
  + `td-portal --dump` bring-up (round-trips OpenURI + FileChooser + Settings
  Read/ReadAll + Screenshot on the real binary;
  `td-portal/tests/test-portal-dump.c`) + `td-portal --serve --bus-fd N`
  Settings backend (EXTERNAL auth / Hello / RequestName
  `org.freedesktop.portal.Desktop` + Settings Read/ReadAll answered from a
  built-in store, plus the app-facing `org.freedesktop.portal.Settings`
  Read/ReadAll on the same store and a `Settings.SettingChanged` broadcast
  (`--emit-setting-changed KEY`); mock-bus `socketpair` test
  `td-portal/tests/test-portal-serve.c`) + backend request codecs with the
  request handle first (`td_portal_parse_open_uri_backend` /
  `_parse_file_chooser_backend`) and `--serve` dispatch for OpenURI (reply `u`)
  and FileChooser.OpenFile (reply `(ua{sv})`), plus the app-facing request flow:
  request handle path, reply `o`, and an `org.freedesktop.portal.Request.
  Response` signal (`td_dbus_build_message_from` added for the bus-set sender),
  including Screenshot (Response `ua{sv}` with results uri; backend
  `Screenshot(o,s,a{sv})` parsed and answered `(ua{sv})`);
  ยังไม่ผูก D-Bus watcher/MPRIS/portal service จริง)
  (ดู `docs/td/M7-portal-tray-audio.md`)
- **M0.5 (App migration) — กำลังทำ** : สเปกหน้าจอ/ฟีเจอร์ครบทุกแอปแล้ว
  (`docs/td/M05-*-ui-spec.md`) และเริ่มโค้ด native: โมดูล `td-tmc` พอร์ต
  App Center `.desktop` catalog (locale/Hidden/NoDisplay/OnlyShowIn/NotShowIn,
  recursive id) + DNF mirror presets/classify/`fedora-direct.repo` render +
  launch planning (Exec argv/`%%`/`%i`/`%c`/`%k`, terminal wrap, managed
  `app(s)/<id>/run-<id>.sh`, `Path` resolve) + blacklist JSON + Wayland socket
  fallback + wallpaper config model (safeName/ext/normalizeConfig/fit/
  allowed-root) + desktop environment (runtime/session/Wayland/bus address) +
  process identity/close-plan + `/proc` snapshot/services/locks + SHA-256 +
  catalog JSON + SVG scan + spawn (stderr/timeout) เป็น C ล้วน
  (`--desktop-catalog`, `--mirror*`, `--classify`, `--launch-plan`,
  `--blacklist`, `--wayland`, `--wallpaper-*`, `--path-within`,
  `--desktop-env`, `--apps`, `--app-def`, `--proc-*`, `--services`,
  `--stop-plan`, `--close-plan`, `--lock-held`, `--catalog-json`, `--svg-safe`,
  `--spawn`, `--wallpaper-save`, `--serve`; native loopback JSON API
  (apps/launch executes + services + real TERM/KILL stop; blacklist/mirrors/
  wallpapers); 11 tests) — ยังไม่มี UI/systemd stop (พอร์ต 8650)
- **td-tmgit** (M0.5): repo name/path validation (§9.1), upload limits + message
  normalization, and git argv builders (init/status/add/commit/log/rev-parse/
  tags/archive with TMGit identity + `/dev/null` hooks); CLI modes
  `--validate-name`, `--resolve-repo`, `--validate-path`, `--config`,
  `--check-upload`, `--upload-message`, `--git-args`, `--repo-*`; repo
  operations on the real `git` CLI (init/add/commit/HEAD ls-tree/create) + loopback JSON HTTP API (`--serve`;
  health/repos/summary/history/files/upload/multipart/releases/assets/archive
  downloads) + **embedded HTML UI** (`td_tmgit_ui_index/_css/_js` ใน
  `src/td-tmgit-ui.c`: topbar/sidebar/commit graph/file list/detail, CSP +
  `X-Frame-Options: DENY` + `nosniff` + `no-store`, exact-path dispatch
  `GET /`, `/index.html`, `/assets/app.css`, `/assets/app.js`; 404 traversal,
  405 non-GET, 403 bad Host); 5 tests
- **td-tmt** (M0.5): headless VT core — cols×rows grid, UTF-8 width, C0/ESC/
  CSI/OSC parser, SGR attributes, alternate screen, cursor/mouse/paste modes,
  main-screen scrollback history (alt screen excluded) + selection text,
  session registry (`t1..tN`, non-blocking PTY reads, resize limits, close) +
  portal launch queue (50 entries, 30 s TTL, FIFO claim) + loopback JSON API
  (`--serve`: health/config/launch push+claim/terminal CRUD/input/resize) +
  SSE `/stream` (base64 data, `id:` = output byte offset, Last-Event-ID/?since=
  resume, exit event) + poll-based multiplexing (32 streams; input/resize/
  health served while a stream is open); FD_CLOEXEC on PTY and server sockets;
  CLI `--vt`, `--vt-attr`, `--vt-history`, `--vt-select`, `--session-demo`,
  `--launch-demo`, `--pty-run`, `--pty-send`, `--serve PORT`; 5 tests — ยังไม่มี
  terminal widget/mouse selection/clipboard/UI
- **td-tmsystem** (M0.5): firewall port specs/service table, startup entry
  validation, session names + tmux argv (`-L tmsystem` attach/kill/new),
  `lsblk -P` disk inventory (system-disk hiding via mount/`PKNAME` subtree,
  partitions with uuid/fstype/mount/swap, fstab `# TMSYSTEM-AUTOMOUNT=`
  marker) + `/dev` path-shape, action-set and visible-device guards,
  privileged action argv plans, fork/exec execution, plus an atomic fstab
  automount rewrite (marker, escaping, uid/gid/umask, symlink/UUID guards),
  and a `--helper` root entry point: line-oriented key=value request on stdin,
  fixed tool allowlist, its own `lsblk -P` inventory, caller-uid pinning under
  sudo/setuid, fixed fstab/data-dir paths, fixed minimal environment,
  `PR_SET_NO_NEW_PRIVS` and a self-test mode (fake tools) for tests/guest;
  files-root path jail (`..`/`.`/backslash/control/`.tmsystem-tmp`/absolute
  escape rejected, deepest-existing-ancestor realpath check), directory
  listing (dirs first, 5000 cap, symlink target typing), capped regular-file
  read, startup store (`startup.json` v1, atomic 0600 write) with
  enable/disable, startup execution through `tmux -L tmsystem` with the cwd
  resolved inside the files root, live `has-session` detection (a running
  entry is refused with 409), stop, `capture-pane` output, and a boot pass
  at server start that skips disabled/running entries, file mutations (create/save/mkdir/rename/delete with entry-name
  rules, recursive delete that unlinks symlinks, atomic staged writes), plus
  a loopback JSON API (`/api/health`, `/api/files`, `/api/files/content`,
  `/api/files/create`, `/api/files/save`, `/api/files/mkdir`,
  `/api/files/rename`, `DELETE /api/files`, `/api/files/upload`,
  `/api/startup`, `PATCH`/`DELETE /api/startup/<id>`,
  `/api/startup/<id>/run`, `/api/startup/<id>/stop`,
  `/api/startup/<id>/output`) with loopback Host/Origin guards
  and a bounded multipart/form-data parser for uploads; CLI `--port-spec`,
  `--port-value`, `--service-port`, `--entry`, `--session`, `--tmux`,
  `--disks`, `--disk-action`, `--disk-allowed`, `--disk-plan`, `--disk-exec`,
  `--helper`, `--helper-gate`, `--path-clean`, `--files-list`, `--files-read`,
  `--files-create`, `--files-save`, `--files-mkdir`, `--files-rename`,
  `--files-delete`, `--files-upload`, `--startup-add`, `--startup-list`,
  `--startup-remove`, `--startup-enable`, `--startup-run`,
  `--startup-output`, `--startup-boot`, `--serve`; 3 tests — ยังไม่มี UI และ
  ยังไม่มี sudoers/polkit drop-in ที่ติดตั้งจริง
- **td-tmf** (M0.5): path containment/absolute resolve, copy names, archive
  kind/folder/compression/member safety, fs classes + device/uuid/fstype
  checks, and real filesystem execution (listing, mkdir/touch, rename,
  recursive copy with copy-name collisions + symlink preservation, recursive
  remove) with ownership guards, recursive name search + file-kind
  classification, atomic archive create/extract (zip/tar.gz via system tools,
  member + staged-tree safety checks); CLI `--resolve-within`, `--abs-path`,
  `--copy-name`, `--archive-*`, `--fs`, `--device-path`, `--uuid`, `--fstype`,
  `--name-valid`, `--list`, `--mkdir`, `--touch`, `--rename`, `--copy`,
  `--remove`, `--search`, `--file-kind`, `--archive-create`,
  `--archive-extract`, `--serve`; 6 tests — ยังไม่มี progress/cross-device
  transfer, disks I/O, file viewer, UI (HTTP มีแล้ว: loopback files API
  จำกัดอยู่ใน `/run/tmos/var/tmf/root` ต่อ boot, port 8254)
- **td-tmv** (M0.5): clip end/duration/timing/overlap, attribute ranges, text
  size, freeze clamps, VAAPI export argv; CLI `--size`, `--clip-end`,
  `--duration`, `--no-overlap`, `--clip-timing`, `--clip-attrs`,
  `--text-size`, `--freeze`, `--freeze-hold`, `--export-args`, `--serve`;
  3 tests — ยังไม่มี import/render/export jobs/UI (HTTP มีแล้ว: loopback
  validate API port 8255, รายงาน `encode:false` เพราะ image ไม่มี FFmpeg)
- **td-tms** (M0.5): RTMP/VAAPI/stream config, capture/publisher/recorder/
  remux/transcode FFmpeg argv, phone settings + scrcpy argv, overlay
  validation, recording probe; CLI `--rtmp`, `--vaapi`, `--stream-config`,
  `--capture-args`, `--publisher-args`, `--recorder-args`, `--remux-args`,
  `--transcode-args`, `--phone`, `--scrcpy-args`, `--overlay`, `--recording`,
  `--serve`; 3 tests — ยังไม่มี workers/execution/UI (HTTP มีแล้ว: loopback
  settings/plan API port 8256 คืน argv ที่จะรันจริงและรายงาน
  `encode:false`/`scrcpy:false`)
- **td-tml** (M0.5): instance id/name/memory/meta/extra args, Java runtime
  selection, Modrinth refs/limits/SHA checks, Microsoft device-code state;
  CLI `--instance-*`, `--memory*`, `--extra-args`, `--java-*`,
  `--modrinth-ref`, `--search-limit`, `--sha1`, `--sha512`, `--device-*`;
  `td-tml --serve PORT` เป็น loopback JSON API (8257) ที่ให้เฉพาะ model
  (`/api/instance-id|instance-name|memory|memory-pair|java|modrinth-ref|
  search-limit|hash|device-expired`, POST `/api/instance-meta|extra-args|
  java-pick|device-start|device-poll`) และ `/api/health` รายงาน
  `download:false`/`auth:false`/`java:false` เพราะ image ไม่มี JDK/downloader/
  token exchange; 3 tests (รวม HTTP 56 assertions) — ยังไม่มี
  downloads/install/auth exchange/UI
- **td-tmg** (M0.5): project path/rename/root, TME build-output/build/run
  argv, TSL build/check/run argv, tool whitelist; CLI `--resolve-safe`,
  `--rename-name`, `--project-*`, `--tme-path`, `--build-output`,
  `--build-args`, `--run-args`, `--tsl-args`, `--tool`, `--tme-find`,
  `--build-run`; `td-tmg --serve PORT` เป็น loopback JSON API (8258) ที่ให้
  path/argv model + `/api/health` รายงาน `tme:false`/`build:false`/`run:false`/
  `tsl:false` (ไม่มี route ที่ spawn process — `td_tmg_build_run` เป็น CLI-only);
  4 tests (รวม HTTP 53 assertions) — real `<tme> build` execution (project cwd,
  fixed argv, no shell, poll-drained 64 KiB stdout/stderr caps, 300 s alarm,
  exec failure distinguished from a failing build) — ยังไม่มี compiler/fs/UI
- **ด่าน QEMU M0.5 ผ่าน (2026-12-13)** — `tools/qemu-m05-guest.sh` ประกอบ
  initramfs (ไม่ต้อง root) แล้วบูตใน QEMU (`q35`, KVM, `-net none`) เพื่อรัน
  ไบนารีจริงของทั้ง 9 แอป + `td-shell` จาก `/td/lib`: version smoke, TMF
  list/search/copy + zip/tar.gz create/extract + malicious-tar refusal, TMT
  grid/history/PTY จริง + session/launch queue, TMGit create/add/commit/ls-tree
  ด้วย git ของ guest, model CLI ของ TMC/TMSystem/TMV/TML/TMS/TMG (รวม disk
  inventory/plans/execution/helper/files/startup/HTTP 48 checks + TMG build
  6 checks), JSON HTTP ของ TMC/TMT + SSE stream และ files/startup API ของ
  TMSystem (create/save/mkdir/rename/delete/upload, startup running/enable/
  stop/delete/output) บน loopback, แล้ว format `/dev/vda` เป็น ext4, ติดตั้ง
  payload ลง `/opt/tmos` (bin/lib + manifest 10 แอป) และรันชุดทดสอบซ้ำจาก
  installed root ผ่าน chroot (version 10, lib layout, TMF list, TMT VT, TMG
  build, TMC HTTP) — 118 checks `[m05] RESULT PASS` (log
  `/tmp/td-qemu-m05-run24.log`); ยังเป็น build/fixture-level (kernel เดียวกับ
  initramfs, ยังไม่ boot ระบบที่ติดตั้งจริง) ไม่ใช่ฮาร์ดแวร์จริง

## โครงสร้าง

```
App/TD/
  Makefile              # make / test / verify / pack / clean
  versions.json         # pinned module versions
  modules/<module>/{Version,module.conf,build.sh,pack.sh,update.sh,src/,tests/}
  tools/                # ตัวตรวจ + ตัวช่วย build/test/pack/update + เทมเพลตเทสต์
  tests/run-tool-tests.sh
  docs/contracts/       # module-conf.md, abi.md, dbus.md, config.md
```

## คำสั่ง

```bash
make            # validate module.conf + build ทุกโมดูล (เรียงตาม dep)
make test       # unit test ต่อโมดูล (headless)
make tool-test  # ทดสอบเชิงลบของตัวตรวจ (dep ขาด/วน, lib ต้องห้าม, pin)
make check-deps # ตรวจว่าไม่ link lib นอก ABI ที่อนุญาต (ข้อ 4.3)
make pack       # pack แต่ละโมดูลเป็น tarball
make asan       # build + รันทุกเทสต์ใต้ AddressSanitizer/leak (ต้องมี ASan runtime)
make verify     # gate M0 รวมทั้งหมด
```

## โมดูล (27)

lib (9): `libtd-core`, `libtd-config`, `libtd-wayland`, `libtd-render`,
`libtd-input`, `libtd-text`, `libtd-audio`, `libtd-dbus`, `libtd-widget`
prog (18): `td-compositor`, `td-shell`, `td-session`, `td-settingsd`,
`td-settings`, `td-greeter`, `td-portal`, `td-trayd`, `td-lock`, `td-tmc`,
`td-tmgit`, `td-tmt`, `td-tmsystem`, `td-tmf`, `td-tmv`, `td-tms`, `td-tml`,
`td-tmg`

## กฎ (ย่อ)

- C17 `-Wall -Wextra -Werror`; ห้าม GTK/Qt/cairo/freetype/libinput/libdrm/
  glib/libdbus/pipewire (ดู `docs/contracts/abi.md` + `tools/check-deps.sh`)
- 1 โมดูล = 1 หน่วย build/ติดตั้ง/อัปเดต/ถอด; ห้าม monolith
- ทุกโมดูลมี `module.conf` + เทสต์ + ABI guard ตั้งแต่แรก
