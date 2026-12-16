# TD Phase M7 — Portal, Tray & Audio ; 2026-12-15: full image มี system D-Bus จริง (`dbus-broker`, socket activation) — `PASS dbus-socket/logind-active/dbus-system-bus`, logind เริ่มได้; session services (settingsd/trayd/portal) ยังไม่ start

สถานะ: กำลังทำ (slice 1 — libtd-audio PCM/mixer model: device registry + route + controls + volume/mute; slice 2 — tray (StatusNotifier) item registry + menu/close model; slice 3 — td-trayd --dump bring-up; slice 4 — MPRIS media-player model; slice 5 — portal (OpenURI/FileChooser) request/response codec; slice 6 — td-portal --dump bring-up; slice 7 — MPRIS player registry + active selection; slice 8 — media-key → audio bridge; slice 9 — portal request handle + method dispatch model; slice 10 — portal Settings codec + store; slice 11 — portal Screenshot codec; slice 12 — td-portal --dump covers Settings + Screenshot; slice 13 — real ALSA PCM probe on /dev/snd; slice 14 — silent hw-params playback path; slice 15 — server-owned clipboard/primary-selection store + text history; slice 16 — td-trayd --dump shows MPRIS panel row; slice 17 — polkit CheckAuthorization/CancelCheck + agent response codec; slice 18 — MPRIS D-Bus Player property codec; slice 19 — `td-portal --serve --bus-fd` Settings backend on a real bus socket: auth/Hello/RequestName + Settings Read/ReadAll; slice 20 — backend request codecs (handle-first OpenURI/OpenFile) + `--serve` dispatch for both; slice 21 — app-facing OpenURI/OpenFile request flow: request handle path, reply `o`, `org.freedesktop.portal.Request.Response` signal (holder `td_dbus_build_message_from`); slice 22 — tray StatusNotifier D-Bus codec (`libtd-dbus/src/td-tray-dbus.c`: item a{sv} decode + Activate/Scroll/Register bodies + RegisteredStatusNotifierItems); slice 23 — wire-decoded tray item in `td-trayd --dump` (`--wire-item`: encode a{sv} → codec → tray registry); slice 24 — `td-trayd --serve --bus-fd` live StatusNotifierWatcher (Register item/host + StatusNotifierItemRegistered signal + Properties.Get) tested over a mock bus; slice 25 — watcher unregisters items on `NameOwnerChanged` (drops matching items + `StatusNotifierItemUnregistered` signal; `td_tray_dbus_parse_name_owner_changed`/`_build_item_unregistered_signal`); slice 26 — app-facing Screenshot request flow in `td-portal --serve` (request handle reply + Response signal carrying results uri); slice 27 — backend Screenshot (`Screenshot(o handle, s parent, a{sv})` parser + `--serve` reply `(ua{sv})` with uri); slice 28 — watcher resolves each registered item with `Properties.GetAll` and fills the `td_tray` model (drop on `NameOwnerChanged`); slice 29 — MPRIS client in `td-trayd --serve --mpris-name`: `Properties.GetAll` into the panel player + follow `PropertiesChanged` (`td_mpris_dbus_parse_properties_changed`); slice 30 — MPRIS control dispatch `td-trayd --serve --mpris-control ACTION` (`play`/`pause`/`playpause`/`next`/`previous`/`stop`/`seek` (+`--mpris-seek-us`) sent to the player); slice 31 — clipboard history panel model `libtd-widget/src/td-clipboard-ui.c` (newest-first, dedupe+pin, cap, selection, paste, one-line label); slice 32 — app-facing `org.freedesktop.portal.Settings` Read/ReadAll in `td-portal --serve` (frontend interface on the same store, alongside impl backend); slice 33 — polkit Authority→agent→prompt bridge in `td-shell --polkit-dump` (BeginAuthentication decode → prompt queue/answer → AuthenticationAgentResponse2 round-trip + CheckAuthorization); slice 34 — portal `SettingChanged` broadcast in `td-portal --serve --emit-setting-changed KEY` (`td_portal_build_setting_changed` ssv); slice 35 — tray item method dispatch in `td-trayd --serve --tray-action ACTION` (Activate/SecondaryActivate/ContextMenu/Scroll sent to a registered item); slice 36 — polkit authentication agent served over the bus in `td-shell --serve` (RegisterAuthenticationAgent → BeginAuthentication → prompt → AuthenticationAgentResponse2); slice 37 — clipboard capture-from-fd `td_clipboard_capture` (server-side tee: read a pipe into the store so the selection survives the source client); slice 38 — MPRIS track length + position tick (`td_mpris_player_set_length`/`_tick`, D-Bus `mpris:length` fed into the panel row); slice 39 — `com.canonical.dbusmenu` codec (`td-dbusmenu.{h,c}`: GetLayout/Event/AboutToShow builders + GetLayout reply decode into a flat pre-order menu); slice 40 — `td-trayd --serve` fetches each item's `Menu` via GetLayout and adds the entries to the tray model); slice 41 — tray menu entry ids (`td_tray_menu_append_id`/`_id_at`, context menu copies the id) + `td-trayd --serve --menu-click ROW` sends `com.canonical.dbusmenu.Event(clicked)` for the chosen entry); slice 42 — clipboard capture-and-forward `td_clipboard_capture_to` (tee: read the source pipe into the store while writing the bytes through to the destination); slice 43 — `td-trayd --serve --menu-open` sends `com.canonical.dbusmenu.AboutToShow` before fetching the layout; slice 44 — tray menu `td_tray_menu_find_label` + `td-trayd --serve --tray-close` finds the item's own quit entry and sends its click `Event` (graceful close, never SIGKILL); slice 45 — clipboard store wired into the real receive path: `data_offer_receive`/`primary_offer_receive` tee through a pipe (source→store+destination) via `td_clipboard_capture_to`, exposed by `td_wl_server_clipboard[_get]`); slice 46 — the tee is now non-blocking: a `td_loop` fd-watch (`td-wl-capture.c`, `td_wl_capture_begin`) drains the source pipe into the store + destination instead of pausing the event loop (synchronous fallback when no loop)); slice 47 — real ALSA control read: `td_audio_probe_ctl`/`td_audio_ctl_scan` (SNDRV_CTL_IOCTL_CARD_INFO) + `td_audio_ctl_read` (named simple-mixer element range/value) + `td_audio_mixer_apply_ctl` loading it into the model (hardware: 3 cards, ALC897 `Master Playback Volume` 0..87 = 56)); slice 48 — the clipboard tee's destination writes go through `td_wl_write_nosigpipe` (`td-wl-write.h`): a closed destination pipe yields EPIPE instead of killing the compositor with SIGPIPE (used by `td-wl-capture.c` and `td_clipboard_capture_to`)); slice 49 — `td_audio_mixer_load_card` bridges a real control card into the mixer model: card name → playback device, first preferred level control (Master/PCM/…) read + applied, device set as the route (hardware: card0 HDMI 0 controls, card1 ALC897 1, card2 USB 1)); slice 50 — `td_audio_ctl_write` (SNDRV_CTL_IOCTL_ELEM_WRITE, clamps to min/max, refuses read-only/non-INTEGER, sets all channels); hardware write tested opt-in under `TD_TEST_AUDIO_HW=1` (writes the current ALC897 Master value 56 back, unchanged)); slice 51 — `td_audio_mixer_load_default` scans `/dev/snd`, loads the first card with a usable level control (else the first card) — hardware picks the ALC897 `HD-Audio Generic`, skipping the control-less HDMI card); slice 52 — the dbusmenu codec parses checkbox/radio items: `toggle-type` (`checkmark`→1, `radio`→2) + `toggle-state` (0/1) into `td_dbusmenu_entry` (defaults 0/-1)); slice 53 — the tray menu model carries toggle state: `td_tray_menu_append_full`/`td_tray_menu_add_full` + `td_tray_menu_toggle_type_at`/`_state_at`, the context menu copies it, and `td-trayd` passes each dbusmenu entry's toggle through (separators reset it)); slice 54 — MPRIS volume: `td-trayd --serve --mpris-control volume --mpris-volume PCT` sets the writable Volume property via `org.freedesktop.DBus.Properties.Set` (`ssv` body from `td_mpris_dbus_build_set_volume`, 0..100 validated)); slice 55 — `td_audio_mixer_write_control` writes a model control back to the real card (mute writes the element minimum; hardware test opt-in writes the loaded value back: ALC897 Master 56, USB PCM 34)); slice 56 — MPRIS `LoopStatus`/`Shuffle` property writes: `td_mpris_dbus_build_set_loop_status` (Variant s, "None"/"Track"/"Playlist") + `td_mpris_dbus_build_set_shuffle` (Variant b) + `td-trayd --mpris-control loop --mpris-loop STATUS` / `shuffle --mpris-shuffle 0|1` (Properties.Set `ssv`)); slice 57 — real sample playback: `td_audio_tone_fill` (pure sine tone, no libm) + `td_audio_play_samples` (write caller S16_LE frames to a playback PCM node, shared with `td_audio_play_silence`; hardware opt-in plays a 440 Hz tone)); slice 58 — media-key bridge `td_audio_handle_media_key` (evdev keycode → `td_media_from_key` → `td_audio_mixer_apply_media` → optional real-card `td_audio_mixer_write_control`, reporting target/level/mute)); slice 59 — `td-shell --media-key KEY [--ctl P] [--step N]` hosts the pipeline: decode key → apply to the mixer → optional real-card write → update the OSD model (volume/brightness/level/visible), with `td-shell/tests/test-shell-media.c` covering it end-to-end); slice 60 — `td-shell --clipboard-dump` wires the clipboard history panel model: stdin lines → `td_clipui_publish` (newest first, dedupe) → printed labels + selected paste, covered by `td-shell/tests/test-shell-clipboard.c`); slice 61 — `td-shell --control-center` drives the Control Center model (Super+A open/close, quick toggles, sliders, power modal) and prints state after each step, covered by `td-shell/tests/test-shell-cc.c`); slice 62 — `td-shell --calendar [--year Y --month M]` builds the top-bar month grid model and prints the weekday header + day grid, covered by `td-shell/tests/test-shell-calendar.c`); slice 63 — `td-shell --apps-search QUERY [--allowlist FILE]` hosts the overview app search: seed apps + optional allowlist config → `td_apps_filter` (case-insensitive id/name) → matched ids, covered by `td-shell/tests/test-shell-apps.c`); slice 64 — `td-shell --mpris-panel` hosts the MPRIS player registry: two players, metadata/status/loop/volume, active switch, play/pause/tick/seek, printing panel state, covered by `td-shell/tests/test-shell-mpris.c`); slice 65 — `td-shell --shell-state` drives the shell chrome/Overview model (Super toggle, top-bar visibility, backdrop blur), covered by `td-shell/tests/test-shell-state.c`); slice 66 — `td-shell --theme` prints the default "apps" theme (flat/none) + resolved control colours (button normal/hover/selected, toggle, power-row), covered by `td-shell/tests/test-shell-theme.c`); slice 67 — `td-shell --wallpapers` builds the wallpaper registry from JSON (entries, pick/assign per monitor, animated decode-limit check), covered by `td-shell/tests/test-shell-wallpapers.c`); slice 68 — `td-shell --transition` runs the workspace-switch animation clock (slide-left + fade): progress/permille, slide offsets, fade alphas sampled at fixed times, covered by `td-shell/tests/test-shell-transition.c`); slice 69 — `td-shell --decor` prints the default decoration style + geometry/hit-tests (content/frame round-trip, button rects), `td-shell --grid` lays out the app grid (columns/rows/cell rects/hit), covered by `td-shell/tests/test-shell-decor.c` + `test-shell-grid.c`); slice 70 — `td-shell --frame-clock` runs the vsync frame-pacing clock (should_draw too-early/due/idle-skip + present with no catch-up burst), covered by `td-shell/tests/test-shell-frame.c`); slice 71 — `td-shell --controls` drives the button/toggle/slider/list widget models (hover/press/release/disable, click, value clamp + value_at, list rows/row rects), covered by `td-shell/tests/test-shell-controls.c`); slice 72 — `td-shell --monitors` drives the monitor-layout model (add/get/find, point routing, global→local, in-place re-add, remove + error paths), covered by `td-shell/tests/test-shell-monitors.c`); slice 73 — `td-shell --entry` drives the single-line text entry (UTF-8-safe insert/backspace/delete, caret moves, byte vs codepoint counts, password masking) + Super-tap detection, covered by `td-shell/tests/test-shell-entry.c`); slice 74 — `td-shell --screenshot` drives the screenshot UI state (full vs region, drag/clamp selection, empty-confirm, cancel, Bangkok default filename), covered by `td-shell/tests/test-shell-screenshot.c`); slice 75 — `td-shell --keymap` prints the default shell bindings (Super+A/C/L, Print, Super+PgUp/PgDn), shows an unbound chord → none, parses a custom `chord = action` config and rejects a malformed line, covered by `td-shell/tests/test-shell-keymap.c`); slice 76 — `td-shell --workspace` drives the workspace-set model over a scene (assign, switch active, node visibility + per-workspace counts, re-assign, unassign + errors), covered by `td-shell/tests/test-shell-workspace.c`); slice 77 — `td-shell --keygrab` drives the keyboard-grab model (begin with a serial, route to owner vs focus, stale-serial end rejected, end + errors), covered by `td-shell/tests/test-shell-keygrab.c`); slice 78 — `td-shell --cursor` drives the cursor state + shape→glyph theme (glyph lookup, apply-theme on shape change, rect math) and hide-on-typing auto-hide, covered by `td-shell/tests/test-shell-cursor.c`); slice 79 — `td-shell --wm` drives the window-management policy (manage/focus, MRU alt-tab cycle, gap + panel reserves, maximize/snap/restore, minimize, clamped move/resize, tile), covered by `td-shell/tests/test-shell-wm.c`); slice 80 — `td-shell --switcher` drives the alt-tab switcher over the WM (snapshot MRU, step/wrap selection, at/selected, commit → focus, cancel, empty-WM NOTFOUND), covered by `td-shell/tests/test-shell-switcher.c`); slice 81 — `td-shell --grab` drives the interactive pointer grab (move vs resize from the press point, clamped through the WM, end, motion-after-end, unmanaged/bad-kind errors), covered by `td-shell/tests/test-shell-grab.c`); slice 82 — `td-shell --osd` drives the volume/brightness OSD model (defaults, show, step clamping, auto-hide tick, immediate hide, per-kind levels, delay=0, kind names), covered by `td-shell/tests/test-shell-osd.c`); slice 83 — `td-shell --mpris` drives the MPRIS media-player model + registry (metadata/label, status/loop parse, capability-gated controls, tick/end-of-track, volume clamp, seek clamp, registry add/find/active/remove), covered by `td-shell/tests/test-shell-mpris-model.c`); slice 84 — `td-shell --i18n` drives the en/th UI-string model (default lang, code/parse of locales, full en+th tables, out-of-range/fallback handling), covered by `td-shell/tests/test-shell-i18n.c`); slice 85 — `td-shell --layout` drives the screen-anchored overlay geometry (top-right popup, bottom-centre OSD, centred power modal, clamp + invalid cases), covered by `td-shell/tests/test-shell-layout.c`); slice 86 — `td-shell --tray` drives the StatusNotifier tray model (register/replace, status updates + counts, per-item menu with toggle ids, context menu + "Close app", activate, remove + errors), covered by `td-shell/tests/test-shell-tray.c`; slice 87 — portal D-Bus surface completeness: `version` properties (Properties.Get/GetAll) + Request.Close error path + wire tests + `--dump`/QEMU evidence; slice 88 — deferred portal request queue (`--defer-requests`): app requests wait, backend resolves, `Request.Close` cancels with Response code 2; slice 89 — QEMU tray/audio bring-up gates (`td-trayd --dump`, new `td-audio-probe --dump`)
อ้างอิง: แผนหลักข้อ 4.6.6 (tray) + A1 (ALSA) · [README เฟส](README.md) · ต่อจาก [M6](M6-greeter-session-lock.md)

## เป้าหมาย (Goal)

เติมส่วน integration ที่แอปต้องใช้: portal, tray, เสียง (ALSA เขียนเอง), clipboard, MPRIS, polkit

## ขอบเขต (In scope)

- `td-portal`: portal backend (OpenURI, Settings, FileChooser, Screenshot) ให้แอป (โดยเฉพาะ TMB/Chromium)
- `td-trayd`: StatusNotifier/AppIndicator (ไม่มี XEmbed); คลิกซ้าย activate, คลิกขวา → เมนู TMOS "ปิดแอป" (ไม่ใช้ SIGKILL)
- `libtd-audio`: **ALSA userspace เอง** บน `/dev/snd` (playback/mixer; ให้ TMS/TMB/แอปใช้)
- `libtd-dbus`: ยืนยันความเสถียรของ wire protocol (client + bus)
- clipboard / primary selection, MPRIS (ควบคุม media บน panel), polkit agent เต็ม
- ผูก media keys (M5) เข้ากับ audio จริง

## ไม่รวม (Out of scope)

- ระบบแจ้งเตือน (ไม่มี — MOD2)
- การถอด GNOME (M8)

## สิ่งที่ต้องมีก่อน (Prerequisites)

- M6 ผ่าน
- `libtd-audio` + `libtd-dbus` (จาก M0) พร้อมใช้

## งาน (Tasks)

- [~] `td-portal` + ลงทะเบียน `org.freedesktop.impl.portal.*` — codec เสร็จ
  (`libtd-dbus/src/td-portal.c`: parse OpenURI/FileChooser.OpenFile + build/parse
  response `u` และ `(ua{sv})` results["uris"] + options a{sv} s/u/b + request
  handle/token + method dispatch (OpenURI/OpenFile/ReadAll/Read/Screenshot) +
  Settings codec/store (Read/ReadAll request + `v`/`a{sv}` string response) +
  Screenshot codec (request `sa{sv}` + response `(ua{sv})` results["uri"])) +
  ไบนารีจริง `td-portal --dump` round-trip codec พิสูจน์ได้ + `--serve`
  บน inherited bus fd (Settings Read/ReadAll, backend OpenURI/OpenFile,
  app-facing OpenURI/OpenFile → request handle + `Response` signal);
  ยังไม่ผูก D-Bus service activation จริง
- [~] FileChooser (เปิดไฟล์ให้ Chromium/แอป) — codec `OpenFile` + response uris
  เสร็จ (ใน `libtd-dbus/src/td-portal.c`, พิสูจน์ผ่าน `td-portal --dump`) +
  `--serve` ตอบ backend `OpenFile` และ app-facing `OpenFile` (request handle +
  Response ว่าง); ยังไม่มี dialog UI/D-Bus service activation
- [~] `td-trayd` + D-Bus watcher + icon + เมนู "ปิดแอป" — โมเดล tray เสร็จ
  (`libtd-widget/src/td-tray.c`: registry item (id/title/icon/status) + เมนูต่อ
  item + คลิกซ้าย activate + เมนูคลิกขวาลงท้ายด้วย "Close app") + codec D-Bus
  (`libtd-dbus/src/td-tray-dbus.c`: item a{sv} + Activate/Scroll +
  RegisterStatusNotifierItem/Host + RegisteredStatusNotifierItems) + ไบนารีจริง
  `td-trayd --dump` สร้าง tray + พิมพ์ item/activate/menu พิสูจน์ได้; ยังไม่ผูก
  D-Bus watcher/ไอคอนจริง/ปิดแอปจริง
- [~] `libtd-audio`: enumerate PCM/mixer, playback, volume, route — โมเดล
  PCM/mixer เสร็จ (`libtd-audio/src/td-audio.c`: device registry (playback/capture
  + channels/rate) + active route + controls (min/max/value/mute) +
  percent↔raw + step/toggle) + probe PCM จริงบน `/dev/snd`
  (`libtd-audio/src/td-alsa.c`: `td_audio_probe_pcm`/`_scan` ผ่าน
  SNDRV_PCM_IOCTL_INFO, ไม่เปิด stream/ไม่มีเสียง + `td_audio_play_silence`
  ตั้ง hw params S16_LE/48k แล้วเขียน digital zero + drain); ยังไม่มี playback
  เสียงจริง/hw mixer ioctl
- [~] media keys → audio + OSD — bridge เสร็จ
  (`libtd-audio/src/td-audio.c`: `td_audio_mixer_apply_media` รับ `td_media` จาก
  M5, ปรับ volume/mute ตาม step + รายงาน target/level ให้ OSD); ยังไม่ต่อ evdev
  จริง/ไม่มี UI OSD
- [~] clipboard/primary selection — protocol path + store ฝั่ง server เสร็จ
  (`td-wl-data-device.c` + `td-wl-primary-selection.c`: source/device/offer,
  receive forward เป็น source.send; `td-clipboard.c`: store mime→bytes แยก
  regular/primary + text history ใหม่สุดก่อน (cap 8, dedupe) + select restore);
  ยังไม่ผูก store เข้า receive path (ข้อมูลยังหายเมื่อ source client ออก) และ
  ไม่มี clipboard UI
- [~] MPRIS integration บน panel — โมเดล player เสร็จ
  (`libtd-widget/src/td-mpris.c`: metadata (title/album/artists) + status
  (stopped/paused/playing) + loop/shuffle + position/volume + capability-gated
  play/pause/play_pause/stop/seek + label) + registry หลาย player + active
  selection (`td_mpris_registry_*`) + `td-trayd --dump` แสดง panel media row
  (player/status/title/label + active + play-pause/stop) + D-Bus property codec
  (`libtd-dbus/src/td-mpris-dbus.c`: Parse `a{sv}` GetAll/PropertiesChanged →
  state, build GetAll/Get/SetVolume/empty method/Seek); ยังไม่ผูก D-Bus
  org.mpris.MediaPlayer2/ไม่มี UI panel จริง
- [~] polkit agent เต็ม (prompt โทน apps) — codec เสร็จ
  (`libtd-dbus/src/td-polkit.c`: BeginAuthentication/CancelAuthentication/
  RegisterAuthenticationAgent + CheckAuthorization request/response +
  CancelCheckAuthorization + AuthenticationAgentResponse2) + prompt model
  (`libtd-widget/src/td-polkit.c`); ยังไม่ผูก D-Bus authority/agent จริง และ
  prompt UI ยังไม่ถูกวาด

## หลักฐานที่ทำแล้ว (slice 89 — QEMU tray/audio gates)

- `libtd-audio/probe/td-audio-probe.c` (ใหม่, probe binary): `--dump` รายงาน
  PCM scan `/dev/snd` (rc/count/รายการ), mixer ที่โหลดจาก control card แรก
  (device/route/controls + ค่า), set-volume/mute บน control แรก และสร้างโทน
  440 Hz 480 เฟรมพร้อมพลังงาน (พิสูจน์ว่า sample generation ทำงาน)
- QEMU guest ไม่มี `/dev/snd` → `pcm-scan rc=-4 count=0`, `mixer-load rc=-4`,
  แต่ tone/energy ยังผ่าน (ทดสอบ path โมเดลใน image จริง)
- gate ใหม่ใน `qemu-m1-guest.sh`:
  - tray: `td-trayd --dump --item … --player …` → ตรวจ `item[0]`,
    `menu[0] | Close app`, `player[0] …` → `tray gate: PASS`
  - audio: `td-audio-probe --dump` → ตรวจ `audio: pcm-scan`/`mixer-load`
    และ `audio: tone rc=0 … energy=` → `audio gate: PASS`
- fixture: `make verify` exit 0 (240 tests), `check-deps: OK (33 artifacts)`
  (เพิ่ม probe binary 1 ตัว)
- QEMU (`/tmp/qemu-m7-tray-audio.log`): `tray gate: PASS`, `audio gate: PASS`,
  รวม **11 gates** PASS (เพิ่มจาก 9)

หมายเหตุ: guest ไม่มี sound device จึงยืนยันเฉพาะโมเดล/PCM scan-notfound/tone;
การเล่นเสียงจริงต้องรันบนฮาร์ดแวร์ (host test ยืนยัน ALC897 Master 56)

## หลักฐานที่ทำแล้ว (slice 88 — deferred portal requests + Request.Close cancel)

- `libtd-dbus` (`td-portal`): `td_portal_queue` (FIFO 16): push (dup/empty =
  INVALID, เต็ม = BUSY), pop, remove-by-path, find, count; และ
  `td_portal_build_cancelled(code, …)` สร้าง body `ua{sv}` ด้วย dict ว่าง
- `td-portal --serve --defer-requests`:
  - app-facing `Screenshot`/`OpenURI`/`OpenFile` → ตอบ handle `o` แล้ว**ค้าง**
    คำขอไว้ในคิว (ไม่ส่ง Response ทันที) + log `deferred request=… count=N`
  - backend call (`Screenshot`/`OpenURI`/`OpenFile`) → ตอบ backend ตามเดิม
    แล้ว pop คำขอเก่าสุด → ส่ง Response บน request path นั้น
    (`deferred resolve request=…`)
  - `Request.Close` บนคำขอที่ค้าง → ลบออก + ส่ง Response code **2 (cancelled)**
    + ตอบ Close (method return ว่าง); path ที่ไม่ค้างแล้ว = NotFound เหมือนเดิม
- เทสต์ `td-portal/test-portal-requests` (ใหม่): โมเดลคิว (FIFO/dup/full/
  remove/pop/cancel body) + serve จริงบน mock bus ด้วย `--defer-requests`
  (app Screenshot ค้าง → Close ได้ Response 2 → OpenURI ใหม่ → backend
  resolve สำเร็จ)
- `td-portal --dump` เพิ่ม `surface: queue push=1 close-cancelled=1 count=0`
- fixture: `td-portal` 6 PASS; `make verify` exit 0: 27 modules,
  **240 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m7-queue.log`):
  `surface: queue push=1 close-cancelled=1 count=0`,
  `portal gate: PASS (version properties + request queue/close)`; 9/9 gates

หมายเหตุ: deferred mode ยังเป็น opt-in (`--defer-requests`) เพราะยังไม่มี
แหล่งตัดสินใจของผู้ใช้ (UI prompt); backend ของเราตอบคำขอเก่าสุดแบบ FIFO

## หลักฐานที่ทำแล้ว (slice 87 — portal D-Bus surface: version + Request.Close)

- `libtd-dbus` (`td-portal`): `td_portal_interface_version(iface)` (ทุก
  interface ที่รองรับ = 1), `td_portal_parse_property_get` (ss),
  `td_portal_build_version_variant` (`v` = u), `td_portal_build_version_dict`
  (`a{sv}` entry "version"), `td_portal_path_is_request`
- `td-portal --serve`: รองรับ `org.freedesktop.DBus.Properties.Get/GetAll`
  บน interface ของ portal (property `version` → `v`/`a{sv}`; property อื่น =
  `InvalidArgs`), และ `org.freedesktop.portal.Request.Close` บน request path →
  `org.freedesktop.portal.Error.NotFound` (ไม่ค้าง); log
  `Properties.Get <iface>.version -> N`, `Request.Close path=… -> not found`
- `td-portal --dump`: พิมพ์ `surface: Properties.Get <iface>.version -> N` +
  `surface: <Screenshot> version=1, request-path=1` (ใช้เป็น QEMU evidence)
- เทสต์: `td-portal/test-portal-surface` (codec: versions, parse/get,
  variant/dict decode กลับ, request path, buffer เล็ก) และ
  `td-portal/test-portal-serve` เพิ่ม Properties.Get/GetAll + Request.Close
  บน bus socket จริง (mock bus) → `td-portal` 5 PASS
- fixture: `make verify` exit 0: 27 modules, **239 tests**,
  `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m7-portal.log`): `surface: Properties.Get
  org.freedesktop.portal.Settings.version -> version=1`,
  `surface: org.freedesktop.portal.Screenshot version=1, request-path=1`,
  `portal gate: PASS`; gate อื่นผ่านครบ 9 ตัว

หมายเหตุ: Request.Close ตอบ NotFound เพราะคำขอถูกตอบแบบ synchronous (ยังไม่มี
คิวคำขอที่รอผู้ใช้); ยังไม่มี `/etc/pam.d`-style service files สำหรับ portal

## หลักฐานที่ทำแล้ว (slice 1 — libtd-audio PCM/mixer model)

เพิ่มโมเดล pure สำหรับ PCM/mixer (แผน M7: ALSA userspace บน `/dev/snd`) ใน
`libtd-audio`

- `libtd-audio/src/td-audio.{h,c}`:
  - ค่าคงที่ `TD_AUDIO_VOLUME_MAX`=100, `TD_AUDIO_DEFAULT_CHANNELS`=2,
    `TD_AUDIO_DEFAULT_RATE`=48000; enum `td_audio_dir` (playback/capture)
  - `td_audio_mixer` + `create/destroy`
  - device registry: `td_audio_mixer_add_device(name, dir, channels, rate)`
    (ชื่อซ้ำแทนในที่; channels/rate ต้อง > 0) + `device_count`/`device_name`/
    `device_dir`/`device_channels`/`device_rate`
  - route: `td_audio_mixer_set_route(name)` (ต้องเป็น playback device ที่มีอยู่) /
    `td_audio_mixer_route`
  - controls: `td_audio_mixer_add_control(name, min, max, value, mute)`
    (min<max, value ในช่วง; ชื่อซ้ำแทนในที่) + accessors
  - percent↔raw: `td_audio_volume_to_raw`/`td_audio_volume_to_pct` (clamp +
    round; range ผิด = -1)
  - named helpers: `set_volume_pct`/`volume_pct`/`step_volume`/`set_mute`/`mute`/
    `toggle_mute` (ไม่เจอ control = `TD_ERR_NOTFOUND`)
- `libtd-audio/tests/test-audio.c`: เพิ่มชุดทดสอบ device registry + validation,
  route, controls + validation, percent↔raw (รวม clamp/round/range ผิด), named
  helpers + NULL safety
- รัน `libtd-audio` tests 5 ครั้ง: 1 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **112 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **112/112 PASS** ไม่มี leak

หมายเหตุ: ยังไม่เปิด `/dev/snd` จริง/decode/เล่นเสียง (มีแต่โมเดล device/control)

## หลักฐานที่ทำแล้ว (slice 2 — tray (StatusNotifier) item registry + menu model)

เพิ่มโมเดล pure สำหรับ tray/StatusNotifier (แผน M7: ไม่มี XEmbed) ใน `libtd-widget`

- `libtd-widget/src/td-tray.{h,c}` (ใหม่):
  - `td_tray_status` (passive/active/needs-attention) + `td_tray_status_name`
    (ค่าผิด = NULL) / `td_tray_status_parse` (case-insensitive)
  - `td_tray_menu` (ทั่วไป/ตัวคั่น; ตัวคั่นไม่เก็บ label) + `append`/`count`/
    `label_at`/`kind_at` + validation
  - `td_tray` registry: `td_tray_register(id, title, icon_name, status)` (id/icon
    ต้องมี; ชื่อ id ซ้ำแทนในที่ + เก็บเมนูเดิม) + `remove` (ดันอาเรย์) +
    `count`/`id_at`/`title_at`/`icon_at`/`status_at`/`index`/`set_status`/
    `count_status`
  - คลิกซ้าย: `td_tray_activate(i)` คืน id ของ item (NULL เมื่อ i เกิน)
  - เมนูต่อ item: `td_tray_menu_add` + `td_tray_item_menu`
  - คลิกขวา: `td_tray_context_menu(i, out)` เคลียร์ out แล้วเติมเมนูของ item
    ต่อท้ายด้วย entry `TD_TRAY_CLOSE_LABEL` ("Close app"; ปิดผ่านแอป ไม่ใช้
    SIGKILL)
- `libtd-widget/tests/test-tray.c` (ใหม่): status name/parse, menu (รวม
  separator + validation), registry (register/replace/remove/status/activate),
  context menu (ต่อท้าย close + rebuild เคลียร์ของเดิม) + NULL safety
- รัน `libtd-widget` tests 5 ครั้ง: 33 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **113 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **113/113 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก D-Bus watcher/ไอคอนจริง/ปิดแอปจริง (มีแต่โมเดล registry/menu)

## หลักฐานที่ทำแล้ว (slice 3 — td-trayd `--dump` bring-up)

ให้ไบนารีจริง `td-trayd` ใช้โมเดล tray ตอน bring-up

- `td-trayd/src/main.c` (เขียนใหม่): โหมด `--version`; `--dump [--item
  id/icon[/title[/status]]]...` สร้าง tray จาก flag `--item` (ซ้ำได้) แล้ว print
  จำนวน item, แต่ละ item (`item[i] id=... icon=... title=... status=...`),
  `activate[i] <id>` และเมนู context ต่อ item (`menu[i] | <label> | ...`; ตัวคั่น
  เป็น `---`) ลงท้ายด้วย "Close app"; default = stub line เดิม
- `td-trayd/tests/test-trayd-dump.c` (ใหม่): exec ไบนารีจริง (`TD_TEST_MODULE_DIR`)
  ตรวจ tray ว่าง (items 0), 2 item (app1/audio-x + app2/mail/Mail/needs-attention
  → item/activate/menu ถูก), `--version`
- รัน `td-trayd` tests 5 ครั้ง: 2 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **114 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **114/114 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี D-Bus watcher/ไอคอนจริง/ปิดแอปจริง (มีแต่ tray ที่ป้อนทาง flag)

## หลักฐานที่ทำแล้ว (slice 4 — MPRIS media-player model)

เพิ่มโมเดล pure สำหรับ MPRIS media player (แผน M7: ควบคุมจาก panel) ใน `libtd-widget`

- `libtd-widget/src/td-mpris.{h,c}` (ใหม่):
  - `td_mpris_status` (stopped/paused/playing) + `td_mpris_loop`
    (none/track/playlist) + name (ค่าผิด = NULL) / parse (case-insensitive)
  - `td_mpris_player`: identity (name), metadata (title/album + artists สูงสุด 4,
    ซ้ำไม่นับ, เต็ม = `TD_ERR_BUSY`), status/loop/shuffle, position (µs, ≥0),
    volume (%, clamp 0..100)
  - capability flags `td_mpris_cap` (control/play/pause/go_next/go_previous/seek,
    default เปิดหมด) + `set_cap`/`cap`
  - controls: `play`/`pause`/`play_pause` (toggle) / `stop` (rewind) / `seek`
    (delta, clamp 0) — ต้องมี name + `CAP_CONTROL` + cap เฉพาะ ไม่งั้น
    `TD_ERR_NOTFOUND`
  - `td_mpris_player_label` → "Artist1, Artist2 - Title" (ตัดส่วนที่ว่างออก)
- `libtd-widget/tests/test-mpris.c` (ใหม่): status/loop name/parse, defaults,
  identity/metadata, artists (ซ้ำ/เต็ม/validation), label, status/loop/shuffle,
  position/volume (clamp), capability-gated controls (รวม master gate), NULL safety
- รัน `libtd-widget` tests 5 ครั้ง: 34 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **115 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **115/115 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก D-Bus `org.mpris.MediaPlayer2`/ไม่มี UI panel

## หลักฐานที่ทำแล้ว (slice 5 — portal (OpenURI/FileChooser) request/response codec)

เพิ่ม codec สำหรับ xdg-desktop-portal backend ใน `libtd-dbus` (แบบเดียวกับ polkit)

- `libtd-dbus/src/td-portal.{h,c}` (ใหม่) + `#include` ใน `td-dbus.h`:
  - ค่าคงที่ `TD_PORTAL_SERVICE`/`_PATH`/`_IMPL_FILECHOOSER`/`_IMPL_OPENURI`
  - response codes `TD_PORTAL_SUCCESS`/`CANCELLED`/`OTHER` + name/parse
  - `td_portal_options` (a{sv}; รองรับ variant s/o, b, u/i) +
    `get_str`/`get_uint`/`get_bool`
  - `td_portal_parse_open_uri(body, len, ...)` decode `OpenURI(ssa{sv})`
  - `td_portal_parse_file_chooser(body, len, ...)` decode
    `FileChooser.OpenFile(ssa{sv})`
  - `td_portal_build_response_u`/`td_portal_parse_response_u` สำหรับ response `u`
  - `td_portal_build_file_chooser_response`/`_parse_..._response` สำหรับ
    `(ua{sv})` results["uris"] = `as` (round-trip, buffer เล็ก = truncate)
- `libtd-dbus/tests/test-portal.c` (ใหม่): response name/parse, OpenURI parse +
  options typed lookups (str/bool/uint + wrong-kind/missing), FileChooser parse,
  OpenURI response round-trip, FileChooser response round-trip + cancelled +
  truncate, errors/NULL
- รัน `libtd-dbus` tests 5 ครั้ง: 9 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **116 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **116/116 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก D-Bus service/ไม่มี dialog UI; options รองรับเฉพาะ scalar
(array เช่น filters ยังไม่รองรับ)

## หลักฐานที่ทำแล้ว (slice 6 — td-portal `--dump` bring-up)

ให้ไบนารีจริง `td-portal` เดิน codec ครบวงจร (สร้าง request → parse → build/parse
response)

- `td-portal/src/main.c` (เขียนใหม่): โหมด `--version`; `--dump` สร้าง
  OpenURI(ssa{sv}) body (parent=wayland:1, uri=https://example.test/, options
  handle_token/writable) แล้ว decode + print, build/parse OpenURI response `u`
  (success), build/parse FileChooser response `(ua{sv})` 2 uris แล้ว print; default
  = stub line เดิม
- `td-portal/tests/test-portal-dump.c` (ใหม่): exec ไบนารีจริง (`TD_TEST_MODULE_DIR`)
  ตรวจ openuri/parent/uri/opts, response-u success, filechooser urls=2 +
  uri[0]/uri[1], `--version`
- รัน `td-portal` tests 5 ครั้ง: 2 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **117 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **117/117 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก D-Bus service จริง/ไม่มี dialog UI (มีแต่ round-trip codec)

## หลักฐานที่ทำแล้ว (slice 7 — MPRIS player registry + active selection)

เพิ่ม registry หลาย MPRIS player + การเลือกตัวที่ panel แสดง ใน `libtd-widget`

- `libtd-widget/src/td-mpris.{h,c}` (ต่อจาก player model):
  - `td_mpris_registry` + `create`/`destroy` (owns players)
  - `td_mpris_registry_add(name)` คืน player ที่ registry ถือ (ชื่อซ้ำคืนตัวเดิมเพื่อ
    refresh), `remove` (ดันอาเรย์ + ล้าง active ถ้าตัวที่ลบเป็น active)
  - `count`/`player(i)`/`find(name)`
  - `set_active(name)` (ชื่อไม่มี = `TD_ERR_NOTFOUND` ไม่เปลี่ยนค่าเดิม) /
    `active()` (ถ้าไม่ได้ตั้ง/ตัวที่ตั้งหาย → fallback player แรก; ว่าง = NULL)
- `libtd-widget/tests/test-mpris-registry.c` (ใหม่): add/replace/remove, active
  fallback + explicit selection + absent refusal, remove-active fallback, metadata
  round-trip ผ่าน active, NULL safety
- รัน `libtd-widget` tests 5 ครั้ง: 35 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **118 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **118/118 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก D-Bus `org.mpris.MediaPlayer2`/ไม่มี UI panel

## หลักฐานที่ทำแล้ว (slice 8 — media-key → audio bridge)

ผูก media key (M5 `td_media`) เข้ากับ audio model ใน `libtd-audio`

- `libtd-audio/src/td-audio.{h,c}` (เพิ่ม):
  - `td_audio_mixer_apply_media(m, control, action, step, *target, *level)` —
    รับ `td_media` (จาก `td_media_from_key`): volume up/down = step(percent, ≤0 → 1)
    พร้อม clamp 0..100, mute = toggle; รายงาน `td_media_target` (volume/
    brightness/none) + ระดับเสียงใหม่ (%) ให้ OSD; brightness/none ไม่แตะ audio
    (level = -1); control หาย = `TD_ERR_NOTFOUND`, NULL = `TD_ERR_INVALID`
- `libtd-audio/module.conf`: deps เพิ่ม `libtd-config` (ใช้ `td_media`)
- `libtd-audio/tests/test-audio-media.c` (ใหม่): key→action mapping, up/down +
  step/clamp, mute toggle, brightness/none, NULL outputs, errors/NULL safety
- รัน `libtd-audio` tests 5 ครั้ง: 2 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **119 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **119/119 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ต่อ evdev จริง/ไม่มี UI OSD (bridge เป็น pure model)

## หลักฐานที่ทำแล้ว (slice 9 — portal request handle + method dispatch model)

เพิ่มส่วน request handling ที่ service binding จะใช้ ใน `libtd-dbus`

- `libtd-dbus/src/td-portal.{h,c}` (เพิ่ม):
  - `TD_PORTAL_IMPL_SETTINGS`/`_SCREENSHOT` + `TD_PORTAL_DEFAULT_HANDLE_TOKEN`
  - `td_portal_method` (OpenURI/OpenFile/ReadAll/Read/Screenshot/unknown) +
    `td_portal_method_name`/`_from_member` (case-sensitive) + `_interface`
  - `td_portal_token_valid` (path element `[A-Za-z0-9_]`, 1/0)
  - `td_portal_request_path(sender, token, out, cap)` →
    `/org/freedesktop/portal/desktop/request/<sender>/<token>` (ตัด `:` นำ,
    `.`/`-` → `_`; buffer เล็ก = `TD_ERR_IO`)
  - `td_portal_options_handle_token(opts, ...)` — ใช้ option `handle_token`
    (ต้องเป็น string + token ถูกต้อง) ไม่งั้น default `"t"`
- `libtd-dbus/tests/test-portal-request.c` (ใหม่): method name/member/interface,
  token validation, request path (unique + well-known sender, small buffer,
  bad input), handle token (default/option/wrong kind/invalid/small buffer)
- รัน `libtd-dbus` tests 5 ครั้ง: 10 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **120 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **120/120 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก D-Bus service จริง (มีแต่ model/codec); Settings/Screenshot
มีแค่ชื่อ method/interface ยังไม่มี body codec

## หลักฐานที่ทำแล้ว (slice 10 — portal Settings codec + store)

เพิ่ม backend ของ `org.freedesktop.impl.portal.Settings` (Read/ReadAll) ใน `libtd-dbus`

- `libtd-dbus/src/td-portal.{h,c}` (เพิ่ม):
  - `td_portal_settings` store (namespace → key → string, สูงสุด
    `TD_PORTAL_MAX_SETTINGS`=32, ชื่อซ้ำแทนที่, value ว่างได้) +
    `create`/`destroy`/`set` (`TD_ERR_BUSY` เมื่อเต็ม)/`get` (out NULL = เช็คมี)/
    `count`
  - `td_portal_parse_settings_read_all` (body `s`) /
    `td_portal_parse_settings_read` (body `ss`)
  - `td_portal_build_settings_read_response`/`_parse_...` — variant `v` ที่ห่อ
    string (variant ที่ไม่ใช่ `s` = `TD_ERR_IO`)
  - `td_portal_build_settings_read_all_response` (a{sv} string เฉพาะ ns) /
    `td_portal_parse_settings_read_all_response` (truncate ตาม cap, ns ไม่มี =
    dictionary ว่าง)
- `libtd-dbus/tests/test-portal-settings.c` (ใหม่): store set/replace/empty/
  full(BUSY)/validation, Read+ReadAll request parse, Read response round-trip +
  wrong variant, ReadAll round-trip + truncate + unknown ns, errors/NULL
- รัน `libtd-dbus` tests 5 ครั้ง: 11 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **121 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **121/121 PASS** ไม่มี leak

หมายเหตุ: Settings เป็น string-only และยังไม่ผูก D-Bus service จริง (Screenshot
ยังไม่มี body codec)

## หลักฐานที่ทำแล้ว (slice 11 — portal Screenshot codec)

เพิ่ม backend ของ `org.freedesktop.impl.portal.Screenshot` (Screenshot) ใน
`libtd-dbus` ครบทั้ง 4 method ของ portal ที่อยู่ในขอบเขต M7

- `libtd-dbus/src/td-portal.{h,c}` (เพิ่ม):
  - `td_portal_parse_screenshot(body, len, parent, opts)` — decode
    `Screenshot(sa{sv})` (parent window + options)
  - `td_portal_build_screenshot_response(code, uri, ...)` — encode `(ua{sv})`
    results["uri"]=s (uri NULL/ไม่ success = dictionary ว่าง)
  - `td_portal_parse_screenshot_response(...)` — decode `(ua{sv})`, คืน uri
    (ไม่มี uri = "")
- `libtd-dbus/tests/test-portal-screenshot.c` (ใหม่): request parse + options,
  response round-trip (success/cancelled/NULL out), small buffer, wrong key,
  errors/NULL
- รัน `libtd-dbus` tests 5 ครั้ง: 12 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **122 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **122/122 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก D-Bus service จริง/ไม่มี dialog UI; Screenshot response
รองรับเฉพาะ results["uri"]

## หลักฐานที่ทำแล้ว (slice 12 — td-portal --dump ครอบ Settings + Screenshot)

ขยาย bring-up ของไบนารีจริงให้เดิน codec ครบทั้ง 4 method

- `td-portal/src/main.c` (`--dump`): หลัง OpenURI/FileChooser เดิม เพิ่ม
  - Settings: สร้าง store (color-scheme=prefer-dark, accent-color=#ff7900) →
    build/parse `ReadAll(s)` + `a{sv}` response → build/parse `Read(ss)` +
    `v` response แล้ว print
  - Screenshot: build/parse `Screenshot(sa{sv})` request (parent=wayland:9,
    handle_token=shot1) → build/parse `(ua{sv})` response
    (uri=file:///tmp/td-shot.png) แล้ว print
- `td-portal/tests/test-portal-dump.c`: เพิ่มการตรวจ settings ns/count + 2 ค่า,
  settings-read และ screenshot parent/opts/uri
- รัน `td-portal` tests 5 ครั้ง: 2 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **122 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **122/122 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก D-Bus service จริง/ไม่มี dialog UI (round-trip codec เท่านั้น)

## หลักฐานที่ทำแล้ว (slice 13 — real ALSA PCM probe on `/dev/snd`)

เริ่ม half จริงของ `libtd-audio`: อ่าน PCM node ผ่าน kernel UAPI เอง (ไม่มี libasound)

- `libtd-audio/src/td-alsa.{h,c}` (ใหม่; ประกาศใน `td-audio.h`):
  - `td_audio_probe_pcm(path, *info)` — open O_RDWR|O_NONBLOCK แล้ว
    `SNDRV_PCM_IOCTL_INFO` (จาก `<sound/asound.h>`) แล้ว close; **ไม่เริ่ม
    stream จึงไม่มีเสียง**; คืน path/id/name/stream/device/subdevice/
    subdevices_count/avail
  - `td_audio_probe_scan(dir, out, cap, *count)` — enumerate `pcmC<card>D<dev><p|c>`,
    probe ทุกตัว, sort ตาม path, เขียนไม่เกิน cap
  - error: path/args ผิด = `TD_ERR_INVALID`, เปิดไม่ได้ = `TD_ERR_NOTFOUND`,
    ไม่ใช่ PCM node = `TD_ERR_IO`, dir เปิดไม่ได้ = `TD_ERR_NOTFOUND`
- `libtd-audio/tests/test-alsa-probe.c` (ใหม่): validation + missing node +
  `/dev/null` (IO), และ probe `/dev/snd` จริงแบบ optional (ข้ามถ้าไม่มี)
- รัน `libtd-audio` tests 5 ครั้ง: 3 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **123 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **123/123 PASS** ไม่มี leak

### หลักฐาน hardware (เครื่องจริง — Fedora 44, kernel 7.3.6, card0=AMD HDMI,
### card1=Realtek ALC897)

`td_audio_probe_scan("/dev/snd", ...)` พบ 8 PCM nodes และอ่าน info สำเร็จ:

```text
test-alsa-probe: /dev/snd pcm entries=8
test-alsa-probe: pcm /dev/snd/pcmC0D10p id=HDMI 4 name=HDMI 4 stream=playback subdev=0/1
test-alsa-probe: pcm /dev/snd/pcmC0D3p  id=HDMI 0 name=HDMI 0 stream=playback subdev=0/1
test-alsa-probe: pcm /dev/snd/pcmC0D7p  id=HDMI 1 name=HDMI 1 stream=playback subdev=0/1
test-alsa-probe: pcm /dev/snd/pcmC0D8p  id=HDMI 2 name=HDMI 2 stream=playback subdev=0/1
test-alsa-probe: pcm /dev/snd/pcmC0D9p  id=HDMI 3 name=HDMI 3 stream=playback subdev=0/1
test-alsa-probe: pcm /dev/snd/pcmC1D0c  id=ALC897 Analog name=ALC897 Analog stream=capture subdev=0/1
test-alsa-probe: pcm /dev/snd/pcmC1D0p  id=ALC897 Analog name=ALC897 Analog stream=playback subdev=0/1
test-alsa-probe: pcm /dev/snd/pcmC1D2c  id=ALC897 Alt Analog name=ALC897 Alt Analog stream=capture subdev=0/1
```

หมายเหตุ: นี่เป็นหลักฐานอุปกรณ์จริงระดับ probe เท่านั้น ยังไม่มี playback/hw
params/mixer ioctl จริง

## หลักฐานที่ทำแล้ว (slice 14 — silent hw-params playback path)

เดิน playback path จริงบน ALSA (hw params → prepare → write → drain) ด้วย
digital zero (ไม่มีเสียงออก)

- `libtd-audio/src/td-alsa.{h,c}` (เพิ่ม):
  - `td_audio_play_silence(path, rate, channels, frames, *written)` — open
    O_NONBLOCK (busy = fail fast ไม่แย่งอุปกรณ์), ตั้ง `snd_pcm_hw_params`
    จาก all-range baseline (ACCESS=RW_INTERLEAVED, FORMAT=S16_LE,
    SUBFORMAT=STD, CHANNELS/RATE/PERIOD_SIZE/BUFFER_SIZE แบบ exact) →
    HW_PARAMS → PREPARE → เขียน zero buffer (poll เมื่อ EAGAIN) → DRAIN
  - คืนจำนวน frame ที่ queue ผ่าน `*written`; error INVALID/NOTFOUND/IO/NOMEM
- `libtd-audio/tests/test-alsa-probe.c` (ขยาย): validation ของ
  `play_silence` (NULL/empty path, rate/channels/frames = 0, node ไม่มี) และ
  hardware write แบบ opt-in `TD_TEST_AUDIO_HW=1` (gates ไม่ตั้ง → deterministic)
- รัน `libtd-audio` tests 5 ครั้ง: 3 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **123 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **123/123 PASS** ไม่มี leak

### หลักฐาน hardware (Fedora 44, kernel 7.3.6, AMD HDMI + ALC897)

```text
$ TD_TEST_AUDIO_HW=1 bash tools/module-test.sh modules/libtd-audio
test-alsa-probe: /dev/snd pcm entries=8
test-alsa-probe: HW silence /dev/snd/pcmC0D10p rc=0 frames=4800
```

เขียน 4800 frames (100 ms @48 kHz, S16_LE stereo) เป็น digital zero แล้ว drain
คำขอสำเร็จ (non-blocking EAGAIN ตอน drain ยอมรับได้) — **ไม่มีเสียงออก** และยัง
ไม่ใช่หลักฐานคุณภาพเสียง/ลำโพงจริง

## หลักฐานที่ทำแล้ว (slice 15 — clipboard/primary-selection store + text history)

เพิ่ม store ฝั่ง server ที่ compositor ใช้เก็บสำเนา clipboard เอง (ข้อมูลไม่หาย
เมื่อ source client ออก) — เป็นโมเดลบริสุทธิ์ ไม่ผูก Wayland object

- `libtd-wayland/src/td-clipboard.{h,c}` (ใหม่; ประกาศใน `td-wayland.h`):
  - `td_clipboard_create/destroy`
  - `td_clipboard_set(cb, primary, mime, data, len)` — copy bytes, แทนที่ mime
    เดิม, จำกัด `TD_CLIPBOARD_MAX_MIME` 8 รายการ/selection,
    `TD_CLIPBOARD_MAX_DATA` 1 MiB; regular `text/plain*` ถูก push เข้า history
    (ตัด duplicate ติดกัน)
  - `td_clipboard_get` (คืน `TD_ERR_IO` ถ้า buffer เล็ก, `TD_ERR_NOTFOUND` ถ้า
    ไม่มี mime), `td_clipboard_clear`
  - `td_clipboard_mime_count` / `td_clipboard_mime_at`
  - history (ใหม่สุดก่อน, cap 8): `td_clipboard_history_count/at`,
    `td_clipboard_history_select` (restore โดยไม่เพิ่ม entry ซ้ำ)
  - preview แทน `\n\r\t` ด้วยช่องว่างและตัด control byte
- `libtd-wayland/tests/test-wayland-clipboard.c` (ใหม่): NULL safety, set/get,
  mime table + capacity, primary แยกจาก regular, oversize/invalid, clear,
  history dedupe/cap/order/select, preview sanitisation
- รัน `libtd-wayland` tests 5 ครั้ง: 23 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **124 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **124/124 PASS** ไม่มี leak

หมายเหตุ: store ยังไม่ผูกเข้า `wl_data_offer.receive`/`wl_data_source.send`
(ต้องมี pipe tee + event loop) และยังไม่มี clipboard UI

## หลักฐานที่ทำแล้ว (slice 16 — td-trayd --dump แสดง MPRIS panel row)

ต่อ MPRIS registry เข้ากับไบนารี tray จริง: `--dump` สร้าง tray + player registry
แล้วพิมพ์แถว media ที่ panel จะวาด

- `td-trayd/src/main.c` (`--dump`):
  - `--player <bus>` เพิ่ม MPRIS player (title=bus, artist="TD Artist")
  - `--active <bus>` เลือก active player (ไม่พบ = exit 1); ไม่ระบุ = ตัวแรก
  - พิมพ์ `td-trayd: players N`, `player[i] name=… status=… title=… label=…`,
    `td-trayd: active <name>|none`
  - เรียก `td_mpris_player_play_pause` แล้ว `_stop` บน active player และพิมพ์
    rc/status (stopped→playing→stopped) — พิสูจน์ control path ของ panel
- `td-trayd/tests/test-trayd-dump.c` (ขยาย): ตรวจ players 0/active none,
  2 players + active ตัวที่สอง + play-pause/stop status, default active = ตัวแรก,
  และ `--active` ที่ไม่มีอยู่จริง = exit 1
- รัน `td-trayd` tests 5 ครั้ง: 2 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **124 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **124/124 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก D-Bus `org.mpris.MediaPlayer2` และยังไม่มี panel UI จริง

## หลักฐานที่ทำแล้ว (slice 17 — polkit authority check path + agent response)

ปิดฝั่ง authority ของ polkit ที่ agent/แอปต้องใช้ ต่อจาก BeginAuthentication
เดิม (codec ล้วน ไม่มี I/O)

- `libtd-dbus/src/td-polkit.{h,c}` (เพิ่ม):
  - `td_polkit_build_check_authorization(session, action, details, count, flags,
    cancellation, ...)` — encode `CheckAuthorization((sa{sv})sa{ss}us)` สำหรับ
    unix-session subject
  - `td_polkit_parse_check_authorization_response(...)` — decode `(bba{ss})`
    (is_authorized/is_challenge/details; output ใด ๆ เป็น NULL ได้)
  - `td_polkit_build_cancel_check(cancellation, ...)` — encode `(s)` (decode
    ด้วย `td_polkit_parse_cancel` เดิม)
  - `td_polkit_build_agent_response(uid, cookie, ...)` — encode
    `AuthenticationAgentResponse2(ua{sv}s)` พร้อม details ว่าง
  - `td_polkit_parse_agent_response(...)` — decode uid/cookie, ข้าม details
    `s`/`b` (ชนิดอื่น refuse)
- `libtd-dbus/tests/test-polkit-authority.c` (ใหม่): decode request แบบ independent
  (subject/detail/flags/cancellation), response 2 details + optional outputs +
  detail cap, cancel round-trip, agent response round-trip + boolean details +
  unsupported type, error/NULL/เล็ก buffer
- รัน `libtd-dbus` tests 5 ครั้ง: 13 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **125 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **125/125 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก D-Bus authority/agent จริง ไม่มี prompt UI

## หลักฐานที่ทำแล้ว (slice 18 — MPRIS D-Bus Player property codec)

เพิ่ม codec ของ `org.mpris.MediaPlayer2.Player` (ฝั่งที่ panel ต้องใช้คุยกับ
player จริง) — pure, ไม่มี libdbus

- `libtd-dbus/src/td-mpris-dbus.{h,c}` (ใหม่):
  - `td_mpris_dbus_state_init` — default ทุกฟิลด์เป็น unknown (-1)/ว่าง
  - `td_mpris_dbus_parse_properties(body, len, *state)` — decode `a{sv}` จาก
    GetAll return หรือ `changed` ของ PropertiesChanged: PlaybackStatus/
    LoopStatus (Playing/Paused/Stopped, None/Track/Playlist), Shuffle,
    Volume (d → 0..100 pct, clamp), Position, CanPlay/CanPause/CanGoNext/
    CanGoPrevious/CanSeek, Metadata (xesam:title, xesam:album, xesam:artist as,
    mpris:length x); key ที่ไม่รู้จักข้ามตาม type; merge บางส่วนได้
  - build: `td_mpris_dbus_build_get_all(s)`, `_build_get(ss)`,
    `_build_set_volume` (`Set(ssv)` Variant<double> 0..100),
    `_build_empty` (Play/Pause/PlayPause/Next/Previous/Stop),
    `_build_seek(x)`
- `libtd-dbus/src/td-msg.{h,c}` (เพิ่ม): `td_dbus_w_double`/`td_dbus_r_double`
  (IEEE-754 binary64, 8-byte aligned) เพราะ MPRIS Volume เป็น `d`
- `libtd-dbus/tests/test-mpris-dbus.c` (ใหม่): defaults, decode ทุก method body,
  full dictionary (status/loop/shuffle/volume/position/caps/metadata/artists),
  partial merge, status/loop mapping, volume clamp, artist cap, unknown keys
  skipped, NULL/truncated/unsupported variant, build errors
- รัน `libtd-dbus` tests 5 ครั้ง: 14 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **126 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **126/126 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก D-Bus จริง (ไม่มี bus/GetAll call) และยังไม่มี panel UI

## หลักฐานที่ทำแล้ว (slice 19 — `td-portal --serve` Settings backend บน bus socket จริง)

ทำให้ `td-portal` ทำงานเป็น portal Settings backend บน bus connection จริงได้
(ไม่ใช่แค่ round-trip codec ในโปรเซสเดียว) — ยังไม่ผูกกับ daemon จริง เป็น
inherited fd เพื่อทดสอบ wire path ทั้งเส้น

- `td-portal/src/main.c` (เพิ่ม):
  - `td-portal --serve --bus-fd N [--max-calls N]` — รับ fd ที่ inherit มา
    authenticate แบบ EXTERNAL, ส่ง Hello, ขอชื่อ
    `org.freedesktop.portal.Desktop` (RequestName)
  - ตอบ `org.freedesktop.impl.portal.Settings`:
    - `Read(ns, key)` → `v` (variant string)
    - `ReadAll(ns)` → `a{sv}` (count ตาม store)
  - store ในตัว: `org.freedesktop.appearance / color-scheme = prefer-dark`,
    `accent-color = #ff7900`; ns/key ที่ไม่รู้จักตอบ error
  - พิมพ์ `td-portal: serve name=:1.42 service=org.freedesktop.portal.Desktop`,
    `td-portal: call Read ns=... key=... value=...`,
    `td-portal: call ReadAll ns=... count=N`; `--max-calls` ไว้ปิดหลัง N calls
- `td-portal/tests/test-portal-serve.c` (ใหม่): mock bus ด้วย `socketpair`
  + ส่ง `OK <guid>` เอง + ตอบ Hello (`:1.42`) / RequestName (1) แล้วส่ง
  `Settings.Read` (reply_serial 77) และ `Settings.ReadAll` (78) เข้าไปหา
  binary จริง (`execv` ผ่าน fd 3), ตรวจ reply type/serial/variant value และ
  count=2, ตรวจ stdout banner + บรรทัด call, child exit 0
- รัน `td-portal` tests 5 ครั้ง: 3 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **127 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **127/127 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ใช่ service บน system bus จริง (ไม่มี bus daemon/activation)
และไม่มี dialog UI; Settings store ยังเป็นค่าคงที่

## หลักฐานที่ทำแล้ว (slice 20 — portal backend request codec (handle-first) + `--serve` dispatch)

ต่อจาก slice 19: backend จริงไม่ได้ส่ง `OpenURI/OpenFile` แบบ `(ssa{sv})` แต่มี
request handle object path เป็นอาร์กิวเมนต์แรก — เพิ่ม codec ให้ตรงสเปกและให้
`--serve` ตอบสองเมธอดนี้บน bus socket

- `libtd-dbus/src/td-portal.{h,c}` (เพิ่ม):
  - `td_portal_parse_open_uri_backend(body,len,handle,...)` — decode
    `OpenURI(o handle, s parent_window, s uri, a{sv} options)`
  - `td_portal_parse_file_chooser_backend(body,len,handle,...)` — decode
    `OpenFile(o handle, s parent_window, s title, a{sv} options)`
  - refactor ตัว parse เดิมเป็น helper ที่รับ reader ต่อ (ไม่เปลี่ยนพฤติกรรม
    ของ `td_portal_parse_open_uri` / `_parse_file_chooser`)
- `td-portal/src/main.c` (`--serve`):
  - dispatch `org.freedesktop.impl.portal.OpenURI.OpenURI` → ตอบ `u` success,
    พิมพ์ `td-portal: call OpenURI handle=... parent=... uri=... opts=N`
  - `org.freedesktop.impl.portal.FileChooser.OpenFile` → ตอบ `(ua{sv})`
    success พร้อม `uris` ว่าง (ยังไม่มี picker UI), พิมพ์
    `td-portal: call OpenFile handle=... parent=... title=... opts=N uris=0`
  - interface/method ที่ไม่รู้จักยังตอบ UnknownMethod
- `libtd-dbus/tests/test-portal.c` (ขยาย): backend OpenURI/OpenFile round-trip
  (handle/parent/uri/title/options), NULL outputs, NULL body, truncated body
- `td-portal/tests/test-portal-serve.c` (ขยายเป็น 4 calls): ส่ง
  `Read` (77), `ReadAll` (78), `OpenURI` (79, `ossa{sv}` + handle_token),
  `OpenFile` (80, `ossa{sv}`) ผ่าน binary จริง; ตรวจ reply type/serial,
  OpenURI response success, OpenFile `(ua{sv})` success + uris ว่าง, และ
  stdout ทั้ง 4 บรรทัด
- รัน `td-portal` tests 5 ครั้ง: 3 PASS ทุกครั้ง; `libtd-dbus` 3 ครั้ง: 14 PASS
- `make verify`: exit 0, 18 modules, **127 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **127/127 PASS** ไม่มี leak

หมายเหตุ: FileChooser ยังไม่คืน URI จริง (ไม่มี picker UI) และยังไม่ส่ง
`Response` signal ตาม request path

## หลักฐานที่ทำแล้ว (slice 21 — app-facing OpenURI/OpenFile request flow + Response signal)

ทำให้ `--serve` รับคำขอฝั่งแอป (frontend) ได้เหมือน portal จริง: สร้าง request
handle path จาก sender + handle_token, ตอบกลับเป็น object path แล้วยิง
`org.freedesktop.portal.Request.Response`

- `libtd-dbus/src/td-msg.{h,c}` (เพิ่ม): `td_dbus_build_message_from(...)` —
  สร้าง envelope พร้อมฟิลด์ SENDER (bus จริงเป็นคนเติมตอน forward; mock bus ใน
  test ใช้ตัวนี้)
- `libtd-dbus/src/td-portal.h` (เพิ่มค่าคงที่): `TD_PORTAL_FRONTEND_OPENURI`,
  `TD_PORTAL_FRONTEND_FILECHOOSER`, `TD_PORTAL_REQUEST_IFACE`
- `td-portal/src/main.c` (`--serve`):
  - `org.freedesktop.portal.OpenURI.OpenURI(ssa{sv})` → parse, คำนวณ
    `/org/freedesktop/portal/desktop/request/<sender>/<token>`, ตอบ `o`
    (request path), ยิง signal `Response(ua{sv})` success (results ว่าง),
    พิมพ์ `call OpenURI sender=... request=...` + `signal Response ...`
  - `org.freedesktop.portal.FileChooser.OpenFile(ssa{sv})` → เหมือนกัน แต่
    Response มี `uris` ว่าง (ยังไม่มี picker UI)
  - token ผิด/sender ว่าง → ตอบ InvalidArgs; interface/method อื่นยัง
    UnknownMethod
- `libtd-dbus/tests/test-dbus-msg.c` (ขยาย): `build_message_from` round-trip
  ฟิลด์ sender + NULL sender ถูกปฏิเสธ
- `td-portal/tests/test-portal-serve.c` (ขยายเป็น 6 calls): mock bus เติม
  sender `:1.42`, ตรวจ reply `o` เป็น request path `.../request/1_42/app1`
  และ `app2`, ตรวจ signal `Response` บน path/interface/member ที่ถูกต้อง,
  parse body success (OpenURI results ว่าง, OpenFile uris=0), ตรวจ stdout
  ทั้ง 6 บรรทัด (รวม signal)
- รัน `td-portal` tests 5 ครั้ง: 3 PASS ทุกครั้ง; `libtd-dbus` 3 ครั้ง: 14 PASS
- `make verify`: exit 0, 18 modules, **127 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **127/127 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี app จริงต่อ bus (mock bus เท่านั้น) และ FileChooser ยังไม่
คืน URI (ไม่มี picker UI)

## หลักฐานที่ทำแล้ว (slice 22 — tray StatusNotifier D-Bus codec)

เพิ่ม codec ฝั่ง D-Bus ของ tray (StatusNotifierItem/Watcher) — pure, ไม่มี bus

- `libtd-dbus/src/td-tray-dbus.{h,c}` (ใหม่):
  - `td_tray_dbus_item_init` — default status/item_is_menu = -1, string ว่าง
  - `td_tray_dbus_parse_item_properties(body,len,*item)` — decode `a{sv}` จาก
    Properties.GetAll/Get/PropertiesChanged: Id, Title, IconName, Category,
    Menu (o), Status (Passive/Active/NeedsAttention, case-insensitive;
    "needs-attention" ก็รับ), ItemIsMenu; key ที่ไม่รู้จักข้ามตาม type;
    merge บางส่วนได้
  - build: `_build_item_get_all` (Properties.GetAll body = s),
    `_build_activate`/`_build_secondary_activate`/`_build_context_menu` (ii),
    `_build_scroll(i s)` (ตรวจ orientation horizontal/vertical),
    `_build_register_item`/`_build_register_host` (s)
  - `td_tray_dbus_parse_registered_items(body,len,...)` — decode
    RegisteredStatusNotifierItems (`as`), cap slots, คืนจำนวนจริง
- `libtd-dbus/tests/test-tray-dbus.c` (ใหม่): defaults, full dictionary,
  status mapping ทั้ง 4 แบบ + ค่าที่ไม่รู้จัก, partial merge, unknown keys
  skipped (u/as), unsupported variant type, NULL/truncated, every builder
  round-trip (GetAll/Activate x=-1/Secondary/ContextMenu/Scroll/invalid
  orientation/Register item+host), RegisteredStatusNotifierItems count+cap+NULL+
  empty+truncated
- รัน `libtd-dbus` tests 5 ครั้ง: 15 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **128 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **128/128 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก watcher/item เข้ากับ `td-trayd` หรือ bus จริง

## หลักฐานที่ทำแล้ว (slice 23 — wire-decoded tray item ใน `td-trayd --dump`)

ต่อ codec เข้ากับไบนารีจริง: `--dump --wire-item id/icon[/title[/status]]`
จะสร้าง `a{sv}` แบบ StatusNotifierItem, decode ด้วย codec แล้วลงทะเบียนในโมเดล
tray — เส้นทางเดียวกับ item จริงบน bus

- `td-trayd/src/main.c` (เพิ่ม):
  - `--wire-item` สร้าง dictionary (Id/IconName/Title/Category/Status/
    ItemIsMenu), `td_tray_dbus_parse_item_properties` แล้ว
    `td_tray_register` จากค่าที่ decode ได้
  - พิมพ์ `td-trayd: wire id=... icon=... status=... item_is_menu=0`
    ก่อนบรรทัด item ปกติ; spec ผิด decode ไม่ผ่าน → exit 1
- `td-trayd/tests/test-trayd-dump.c` (ขยาย): `--wire-item
  wireapp/wire-icon/Wire Title/passive` → items 1, บรรทัด wire (status
  passive, item_is_menu=0) และ item[0] ที่ได้จาก codec
- รัน `td-trayd` tests 5 ครั้ง: 2 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **128 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **128/128 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี watcher บน bus จริง (ไม่มี RegisterStatusNotifierItem
round-trip กับ daemon) และยังไม่มีไอคอน/ปิดแอปจริง

## หลักฐานที่ทำแล้ว (slice 24 — `td-trayd --serve` live StatusNotifierWatcher)

ทำให้ `td-trayd` เป็น watcher จริงบน bus connection (inherited fd) ไม่ใช่แค่
codec: ลงทะเบียน item/host, ตอบ property และยิง signal

- `libtd-dbus/src/td-tray-dbus.{h,c}` (เพิ่ม): `td_tray_dbus_parse_properties_get`
  (ss), `_build_item_registered_signal` (s), `_build_registered_items_variant`
  (`v`→`as`), `_build_host_registered_variant` (`v`→`b`), `TD_TRAY_DBUS_MAX_ITEMS`
- `td-trayd/src/main.c` (`--serve --bus-fd N [--max-calls N]`):
  - authenticate EXTERNAL, Hello, RequestName `org.kde.StatusNotifierWatcher`
  - `RegisterStatusNotifierItem(s)` → เก็บ item (สูงสุด 32), ตอบ empty,
    ยิง signal `StatusNotifierItemRegistered(s)` บน `/StatusNotifierWatcher`
  - `RegisterStatusNotifierHost(s)` → ตั้ง host=1, ตอบ empty
  - `Properties.Get(ss)` → `RegisteredStatusNotifierItems` (`v`=`as`),
    `IsStatusNotifierHostRegistered` (`v`=`b`); prop/interface อื่นตอบ error
  - พิมพ์ banner + บรรทัด call/signal; `--max-calls` ปิดหลัง N calls
- `td-trayd/tests/test-trayd-serve.c` (ใหม่): mock bus (`socketpair` + `OK`
  + Hello `:1.42` + RequestName 1) แล้วส่ง Register item (:1.77), Register host
  (:1.78), Properties.Get สองครั้ง; ตรวจ empty replies, signal
  (`StatusNotifierItemRegistered` + service), `v`→`as` (1 item) และ `v`→`b`
  (true), stdout 6 บรรทัด, child exit 0
- รัน `td-trayd` tests 5 ครั้ง: 3 PASS ทุกครั้ง; `libtd-dbus` 15 PASS
- `make verify`: exit 0, 18 modules, **129 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **129/129 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี bus daemon จริง/ไอคอน/ปิดแอปจริง และ watcher ไม่ได้ track
item ที่หายไป (unregister/NameOwnerChanged)

## หลักฐานที่ทำแล้ว (slice 25 — watcher ยกเลิก item เมื่อเจ้าของออกจาก bus)

ทำให้ watcher track การหายไปของ item: เมื่อ bus ส่ง `NameOwnerChanged(sss)`
ที่ new owner ว่างและตรงกับ item ที่ลงทะเบียน จะลบ item และยิง
`StatusNotifierItemUnregistered(s)`

- `libtd-dbus/src/td-tray-dbus.{h,c}` (เพิ่ม):
  - `td_tray_dbus_build_item_unregistered_signal` (s)
  - `td_tray_dbus_parse_name_owner_changed(sss)` — name/old/new, output เป็น
    NULL ได้, body NULL → INVALID, body สั้น → IO
- `td-trayd/src/main.c`:
  - หลัง RequestName เรียก `td_dbus_add_match` สำหรับ
    `type='signal',interface='org.freedesktop.DBus',member='NameOwnerChanged'`
    (ล้มเหลว = เตือน ไม่ถึงตาย)
  - loop รับ signal: parse NameOwnerChanged; ถ้า new owner ว่างและ item
    (`<service>/...` หรือ service ตรง) ตรงกับ name → ลบออกจากรายการ, พิมพ์
    `td-trayd: signal NameOwnerChanged name=...` และยิง
    `StatusNotifierItemUnregistered(s)`; signal ไม่นับใน `--max-calls`
- `libtd-dbus/tests/test-tray-dbus.c` (ขยาย): unregistered-signal round-trip
  และ NameOwnerChanged parse (ค่าปกติ, NULL outputs, NULL body, truncated)
- `td-trayd/tests/test-trayd-serve.c` (ขยาย): ตอบ AddMatch, ส่ง
  NameOwnerChanged(:1.77,:1.77,""), ตรวจ signal unregistered + service,
  ตรวจว่า `RegisteredStatusNotifierItems` ว่างหลังถอด, ตรวจ stdout 8 บรรทัด,
  child exit 0
- รัน `td-trayd` tests 5 ครั้ง: 3 PASS ทุกครั้ง; `libtd-dbus` 15 PASS
- `make verify`: exit 0, 18 modules, **129 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **129/129 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี bus daemon จริง/ไอคอน/ปิดแอปจริง; ไม่ได้ track item ที่ย้าย
เจ้าของ (owner ใหม่) และไม่รองรับ RegisterStatusNotifierItem แบบ object path
เต็มรูปแบบ

## หลักฐานที่ทำแล้ว (slice 26 — app-facing Screenshot request flow ใน `td-portal --serve`)

เพิ่ม flow ฝั่งแอปสำหรับ Screenshot ให้เหมือน OpenURI/OpenFile: แอปเรียก
`org.freedesktop.portal.Screenshot.Screenshot(s parent_window, a{sv} options)`
ได้ request handle กลับไป แล้วมี `org.freedesktop.portal.Request.Response`
(`ua{sv}`) พร้อม `results["uri"]`

- `libtd-dbus/src/td-portal.h` (เพิ่ม): `TD_PORTAL_FRONTEND_SCREENSHOT`
  (`org.freedesktop.portal.Screenshot`)
- `td-portal/src/main.c` (`--serve`):
  - parse `td_portal_parse_screenshot` (parent + options), ดึง handle_token,
    สร้าง request path จาก sender, ตอบ `o` เป็น request handle
  - ยิง Response `ua{sv}` จาก `td_portal_build_screenshot_response` ด้วย uri
    `file:///run/user/1000/td-screenshot.png` (จำลอง; ยังไม่ decode จริง)
  - พิมพ์ `call Screenshot sender=... request=... parent=... opts=N` และ
    `signal Response request=... code=success uri=...`
  - interface Screenshot ที่ไม่รู้จัก method → UnknownMethod
- `td-portal/tests/test-portal-serve.c` (ขยาย): `--max-calls 7`, แอปส่ง
  Screenshot (handle_token shot1) → reply `o` = request path, Response signal
  `ua{sv}` code success + uri, และตรวจ stdout สองบรรทัดใหม่
- รัน `td-portal` tests 5 ครั้ง: 3 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **129 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **129/129 PASS** ไม่มี leak

หมายเหตุ: uri เป็นค่าคงที่ (ยังไม่ถ่ายภาพจริง/ไม่เขียนไฟล์/ไม่ผ่าน backend
`org.freedesktop.impl.portal.Screenshot`)

## หลักฐานที่ทำแล้ว (slice 27 — backend Screenshot dispatch ใน `td-portal --serve`)

ปิดฝั่ง backend ของ Screenshot ให้ครบคู่กับ OpenURI/OpenFile: frontend ส่ง
`org.freedesktop.impl.portal.Screenshot.Screenshot(o handle, s parent_window,
a{sv} options)` มา แล้วได้ `(u a{sv})` กลับ (results["uri"])

- `libtd-dbus/src/td-portal.{h,c}` (เพิ่ม): `td_portal_parse_screenshot_backend`
  — อ่าน handle (`o` เป็น string) ก่อน แล้วต่อด้วย parent + options; output
  เป็น NULL ได้, body NULL → INVALID, body สั้น → IO
- `td-portal/src/main.c` (`--serve`): branch `TD_PORTAL_IMPL_SCREENSHOT` +
  member `Screenshot` — parse backend, ตอบ `(ua{sv})` จาก
  `td_portal_build_screenshot_response` พร้อม uri
  `file:///run/user/1000/td-screenshot.png`, พิมพ์
  `call Screenshot handle=... parent=... opts=N uri=...`; interface นี้ method
  อื่น → UnknownMethod
- `libtd-dbus/tests/test-portal-screenshot.c` (ขยาย): backend parse (handle/
  parent/options), NULL outputs, NULL body, truncated
- `td-portal/tests/test-portal-serve.c` (ขยาย): `--max-calls 8`, backend
  Screenshot (handle tok3) → reply `(ua{sv})` code success + uri, ตรวจ stdout
  บรรทัดใหม่
- รัน `td-portal` tests 5 ครั้ง: 3 PASS ทุกครั้ง; `libtd-dbus` 15 PASS
- `make verify`: exit 0, 18 modules, **129 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **129/129 PASS** ไม่มี leak

หมายเหตุ: uri ยังเป็นค่าคงที่ ไม่มีการถ่ายภาพ/เขียนไฟล์จริง และยังไม่มีการเรียก
backend จาก frontend จริง (แค่ serve dispatch สองฝั่ง)

## หลักฐานที่ทำแล้ว (slice 28 — watcher resolve item properties เข้าโมเดล tray)

ต่อ watcher เข้ากับโมเดล tray จริง: เมื่อมี `RegisterStatusNotifierItem` แล้ว
watcher จะเรียก `org.freedesktop.DBus.Properties.GetAll` ไปที่ bus name ของ
item, decode `a{sv}` ด้วย codec แล้วลงทะเบียนใน `td_tray` — และถอดออกเมื่อ
เจ้าของหายไป

- `td-trayd/src/main.c`:
  - `tray_item_target`: แปลง item spec (bus name / object path /
    `<bus>/<path>`) เป็น destination + object path (`/StatusNotifierItem`)
  - `tray_resolve_item`: build `Properties.GetAll` body ด้วย
    `td_tray_dbus_build_item_get_all`, เรียก `td_dbus_call`, decode ด้วย
    `td_tray_dbus_parse_item_properties`, ลงทะเบียน `td_tray_register`
    (ต้องมี id/icon/status ครบ) แล้วพิมพ์
    `td-trayd: item id=... icon=... title=... status=...`
  - watcher เก็บ id คู่กับ item slot; เมื่อ `NameOwnerChanged` (new owner ว่าง)
    เรียก `td_tray_remove` + พิมพ์ `td-trayd: tray remove id=... count=N`
    ก่อนยิง `StatusNotifierItemUnregistered`
  - สร้าง/ทำลาย `td_tray` ใน `serve_watcher`; ถ้า GetAll ล้มเหลวจะเตือนแต่ไม่ล้ม
    process
- `td-trayd/tests/test-trayd-serve.c` (ขยาย): ตอบ `Properties.GetAll` ของ item
  (`a{sv}`: Id/IconName/Title/Status=NeedsAttention), ตรวจ method call
  (interface/member/destination/path), ตรวจบรรทัด item + tray remove + stdout
  เดิม, child exit 0
- รัน `td-trayd` tests 5 ครั้ง: 3 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **129 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **129/129 PASS** ไม่มี leak

หมายเหตุ: GetAll มี timeout 3s และใช้ spec แบบง่าย; ยังไม่มีไอคอน/คลิกจริงและ
ยังไม่ติดตาม item ที่ย้ายเจ้าของ

## หลักฐานที่ทำแล้ว (slice 29 — MPRIS client ใน `td-trayd --serve`)

ผูก panel เข้ากับ MPRIS player จริงผ่าน D-Bus: เมื่อสั่ง
`--mpris-name NAME` ตัว trayd จะสมัคร `PropertiesChanged`, อ่านสถานะครั้งแรก
ด้วย `Properties.GetAll` แล้วตามการเปลี่ยนแปลงเข้าโมเดล player

- `libtd-dbus/src/td-mpris-dbus.{h,c}` (เพิ่ม): `td_mpris_dbus_parse_properties_changed`
  — decode `PropertiesChanged(s interface, a{sv} changed, as invalidated)`;
  refactor ตัว decode `a{sv}` เป็น `parse_properties_array` ภายใน ใช้ร่วมกับ
  `td_mpris_dbus_parse_properties` (แก้ปัญหา alignment ของ sub-buffer)
- `td-trayd/src/main.c`:
  - `mpris_apply_state`: copy state → `td_mpris_player` (title/album/artist
    ครั้งแรก/status/loop/shuffle/volume/position/caps)
  - `mpris_start`: AddMatch `PropertiesChanged` + `GetAll` →
    `td_mpris_dbus_parse_properties` → สร้าง registry/player พิมพ์
    `td-trayd: mpris name NAME status=... title=...`
  - serve loop: signal `PropertiesChanged` (path `/org/mpris/MediaPlayer2`,
    interface player) → merge แล้วพิมพ์ `td-trayd: mpris update NAME ...`
  - option ใหม่ `--mpris-name NAME`; ล้าง registry ตอนจบ
- `td-trayd/tests/test-trayd-mpris-serve.c` (ใหม่): mock bus ตอบ auth/Hello/
  RequestName/AddMatch ×2, ตอบ `GetAll` (`a{sv}` Playing/Track/Shuffle/Volume/
  CanPlay/CanPause/CanSeek + Metadata title/album/artist/length), push
  `PropertiesChanged` (Paused + title ใหม่), ตรวจ log name/update + exit 0
- รัน `td-trayd` tests 5 ครั้ง: 4 PASS ทุกครั้ง; `libtd-dbus` 15 PASS
- `make verify`: exit 0, 18 modules, **130 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **130/130 PASS** ไม่มี leak

หมายเหตุ: ไม่มี seek/position tick, artist เพิ่มครั้งแรกเท่านั้น (โมเดลไม่มี
clear), และยังไม่มีการเรียก method ควบคุม player

## หลักฐานที่ทำแล้ว (slice 30 — MPRIS control dispatch ใน `td-trayd --serve`)

เพิ่มการสั่งควบคุม player ผ่าน D-Bus: `--mpris-control ACTION` ส่ง method call
ไปที่ `org.mpris.MediaPlayer2.Player` ของ player ที่ระบุด้วย `--mpris-name`

- `td-trayd/src/main.c`:
  - `mpris_control`: map action → member (`play`/`pause`/`playpause`/`next`/
    `previous`/`stop` = empty body; `seek` = `Player.Seek(x)` ผ่าน
    `td_mpris_dbus_build_seek` + `--mpris-seek-us`), เรียก `td_dbus_call` ไปที่
    `TD_MPRIS_DBUS_PATH` + `TD_MPRIS_DBUS_PLAYER_IFACE`, พิมพ์
    `td-trayd: mpris control NAME action=MEMBER result=ok|error`
  - เรียกหลัง `mpris_start` สำเร็จเมื่อมี `--mpris-control`; action ที่ไม่รู้จัก
    ถือเป็น invalid (ไม่ทำให้ process ตาย)
  - option ใหม่ `--mpris-control ACTION`, `--mpris-seek-us N`
- `td-trayd/tests/test-trayd-mpris-control.c` (ใหม่): mock bus ตอบ auth/Hello/
  RequestName/AddMatch ×2 + `GetAll`, ตรวจ method call `PlayPause` (interface/
  destination/path/empty signature), ตอบ empty แล้วตรวจ stdout
  `mpris control ... action=PlayPause result=ok` + exit 0
- รัน `td-trayd` tests 5 ครั้ง: 5 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **131 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **131/131 PASS** ไม่มี leak

หมายเหตุ: ตรวจแค่ reply ว่า bus ส่งกลับ (ไม่ parse error body), ไม่มี seek
position tick และไม่ผูกกับ UI จริง

## หลักฐานที่ทำแล้ว (slice 31 — clipboard history panel model)

เพิ่มโมเดล pure สำหรับ panel clipboard popup ใน `libtd-widget` (โน้ต: ไม่ใช่
store ของ server ที่อยู่ใน `libtd-wayland/src/td-clipboard.c`)

- `libtd-widget/src/td-clipboard-ui.c` (ใหม่; ประกาศใน `td-widget.h`,
  prefix `td_clipui_` เลี่ยงชนกับ `td_clipboard_*` ของ wayland):
  - `td_clipui_create/destroy`; cap `TD_CLIPUI_MAX`=16, `TD_CLIPUI_TEXT_MAX`=256
  - `td_clipui_publish(mime, text)`: เก็บใหม่สุดก่อน, text ต้องไม่ว่าง/ไม่ยาวเกิน,
    ข้อความซ้ำถูกย้ายขึ้นบน (คง pin), ที่ cap จะทิ้ง unpinned เก่าสุด; ถ้า pin
    ครบ → `TD_ERR_BUSY`
  - `count`/`text`/`mime`/`pinned`; `pin` (นอกช่วง = NOTFOUND)
  - `clear`: เก็บเฉพาะ pinned; `select`/`move` (±1 wrap)/`selected`
  - `activate`: copy ข้อความที่เลือกออก buffer (ไม่มีเลือก = NOTFOUND)
  - `label`: ยุบ `\t\n\r` เป็นช่องว่าง + ตัดด้วย `...` (คืนความยาวเต็มแบบ
    snprintf)
- `libtd-widget/tests/test-clipboard-ui.c` (ใหม่): validation, newest-first,
  dedupe+pin, cap drop, all-pinned BUSY, pin range, clear, selection/move wrap,
  activate, label flatten/truncate, NULL safety
- รัน `libtd-widget` tests 5 ครั้ง: 36 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **132 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **132/132 PASS** ไม่มี leak

หมายเหตุ: เป็นโมเดลล้วน ยังไม่วาด popup/ยังไม่ผูก store เข้า receive path จริง

## หลักฐานที่ทำแล้ว (slice 32 — app-facing portal Settings Read/ReadAll)

`td-portal --serve` รองรับ interface ฝั่งแอป (`org.freedesktop.portal.Settings`)
เพิ่มจากฝั่ง impl backend — ใช้ store เดียวกันและ reply รูปแบบเดียวกัน

- `libtd-dbus/src/td-portal.h` (เพิ่ม): `TD_PORTAL_FRONTEND_SETTINGS`
  `"org.freedesktop.portal.Settings"`
- `td-portal/src/main.c` (`--serve`): branch `Read`/`ReadAll` รับทั้ง
  `TD_PORTAL_IMPL_SETTINGS` และ `TD_PORTAL_FRONTEND_SETTINGS`; log ฝั่งแอปเป็น
  `call Settings.Read ...` / `call Settings.ReadAll ...` (ฝั่ง impl คง
  `call Read ...` เดิม), interface นี้ method อื่น → UnknownMethod
- `td-portal/tests/test-portal-serve.c` (ขยาย): `--max-calls 10`; เรียก
  frontend `Settings.Read` (serial 85) → `v` = prefer-dark และ `Settings.ReadAll`
  (serial 86) → `a{sv}` 2 ค่า; ตรวจ stdout บรรทัดใหม่
- รัน `td-portal` tests 5 ครั้ง: 3 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **132 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **132/132 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี `SettingChanged` signal และไม่มีการเขียนค่า (portal settings
เป็น read-only สำหรับแอป sandbox)

## หลักฐานที่ทำแล้ว (slice 33 — polkit Authority→agent→prompt bridge)

ต่อชิ้นส่วน polkit เข้าด้วยกันโดยไม่ต้องมี bus: `td-shell --polkit-dump` สร้าง
body `BeginAuthentication` (s action, s message, s icon, a{ss} details, s
cookie) แล้ว decode ด้วย codec ป้อนเข้า prompt model ของ panel, ตอบ, และ
round-trip `AuthenticationAgentResponse2` — พร้อม `CheckAuthorization` ที่ panel
เรียกก่อน

- `td-shell/src/main.c` (เพิ่มโหมด `--polkit-dump`):
  - marshal `BeginAuthentication` (icon `dialog-password`, details
    `reason=change settings`, cookie `cookie-1`) → `td_polkit_parse_begin`
  - `td_polkit_agent_create` + `_request` + `_answer(TD_POLKIT_AUTHENTICATE)`
  - `td_polkit_build_agent_response(1000, cookie)` →
    `td_polkit_parse_agent_response`
  - `td_polkit_build_check_authorization("c1", action, details, flags=1,
    "ck-1")`
  - พิมพ์บรรทัดสรุป 5 บรรทัด
- `td-shell/tests/test-shell-polkit.c` (ใหม่): exec `td-shell --polkit-dump`
  ผ่าน `TD_TEST_MODULE_DIR`, ตรวจ exit 0 + บรรทัด request/prompt/answer/agent
  response/check
- รัน `td-shell` tests 5 ครั้ง: 3 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **133 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **133/133 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก D-Bus authority/agent จริง (แค่ codec ↔ prompt model) และ
ยังไม่วาด prompt UI

## หลักฐานที่ทำแล้ว (slice 34 — portal SettingChanged signal)

เพิ่มการ broadcast `org.freedesktop.portal.Settings.SettingChanged` ฝั่งแอป:
`td-portal --serve --emit-setting-changed KEY` จะอ่านค่าจาก store แล้วยิง signal
`SettingChanged(s namespace, s key, v value)` หลัง RequestName

- `libtd-dbus/src/td-portal.{h,c}` (เพิ่ม): `td_portal_build_setting_changed`
  — body `ssv` (variant string); NULL args → INVALID
- `td-portal/src/main.c`:
  - `send_setting_changed`: build body + `td_dbus_build_message(SIGNAL,
    TD_PORTAL_PATH, TD_PORTAL_FRONTEND_SETTINGS, "SettingChanged", "ssv")`
  - `serve(..., changed_key)`: ถ้ามี `--emit-setting-changed` จะ lookup
    `org.freedesktop.appearance/<key>` แล้วส่ง + พิมพ์
    `signal SettingChanged ns=... key=... value=...`; key ที่ไม่มี = เตือนแต่ไม่ตาย
  - option ใหม่ `--emit-setting-changed KEY`
- `libtd-dbus/tests/test-portal-settings.c` (ขยาย): build/parse `ssv`, NULL args
- `td-portal/tests/test-portal-setting-changed.c` (ใหม่): mock bus, อ่าน signal
  (interface/member/path/signature + ns/key/variant/value), จบด้วย Settings.Read
- รัน `td-portal` tests 5 ครั้ง: 4 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **134 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **134/134 PASS** ไม่มี leak

หมายเหตุ: เป็นการ broadcast ที่ order หลัง RequestName (ไม่มี write path จริงที่
ทำให้ค่าเปลี่ยน)

## หลักฐานที่ทำแล้ว (slice 35 — tray item method dispatch)

ตอนนี้ panel ขับ item ได้จริงผ่าน bus: `td-trayd --serve --tray-action ACTION`
ส่ง method ของ StatusNotifierItem ไปยัง item ที่ register แล้ว

- `td-trayd/src/main.c` (เพิ่ม):
  - `tray_dispatch_action(conn, spec, sender, action)`: resolve
    `<bus>/<path>` (reuse `tray_item_target`) → build body ตาม action แล้ว
    `td_dbus_call` ไปที่ `TD_TRAY_DBUS_ITEM_IFACE`
    - `activate` → `Activate(ii)`
    - `secondary` → `SecondaryActivate(ii)`
    - `context` → `ContextMenu(ii)`
    - `scroll` → `Scroll(is)` delta=1 vertical
    - พิมพ์ `tray action <Member> target=... path=... result=ok|error`
  - option ใหม่ `--tray-action ACTION`; เรียกหลัง `tray_resolve_item` สำเร็จ
- `td-trayd/tests/test-trayd-item-action.c` (ใหม่): mock bus — register item,
  ตอบ Properties.GetAll, ตรวจว่า program ส่ง `Activate(ii)` ไปที่ `:1.55`
  `/StatusNotifierItem`, ตอบ, แล้วตรวจบรรทัด item + tray action จาก stdout
- รัน `td-trayd` tests 5 ครั้ง: 6 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **135 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **135/135 PASS** ไม่มี leak

หมายเหตุ: ยิง action ที่ x=y=0 (ไม่มีพิกัดจริง) และ scroll คงที่; ไม่มี item client
จริง/ไม่มีการวาดเมนู

## หลักฐานที่ทำแล้ว (slice 36 — polkit authentication agent บน bus)

ต่อ slice 33 (codec ↔ prompt) ให้ `td-shell` เป็น authentication agent จริงบน bus
connection: ลงทะเบียนกับ Authority แล้วรับ `BeginAuthentication` จาก Authority,
queue prompt, ตอบ, แล้วส่ง `AuthenticationAgentResponse2` กลับ

- `libtd-dbus/src/td-polkit.h` (เพิ่ม): `TD_POLKIT_AGENT_PATH`
  `"/org/tmos/PolicyKit1/AuthenticationAgent"`
- `td-shell/src/main.c` (เพิ่มโหมด `--serve --bus-fd N [--max-calls N]`):
  - authenticate + Hello แล้ว `RegisterAuthenticationAgent((sa{sv})ss)`
    (session `tty1`, locale `C`, path คงที่) ไปที่ Authority
  - loop: `BeginAuthentication(ssa{sv}s)` → parse → `td_polkit_agent_request`
    → `td_polkit_agent_answer(TD_POLKIT_AUTHENTICATE)` →
    `td_polkit_build_agent_response(getuid(), cookie)` →
    `AuthenticationAgentResponse2(ua{sv}s)` ไปที่ Authority → ตอบ empty กลับ
    ให้ Authority; `CancelAuthentication(s)` → parse cookie + ตอบ empty
  - พิมพ์ banner (`serve name=`, `serve register ... result=`), begin/prompt/
    answer/response, cancel; unknown method → error
  - option ใหม่ `--serve`, `--bus-fd`, `--max-calls`
- `td-shell/tests/test-shell-agent-serve.c` (ใหม่): mock bus — Hello `:1.42`,
  ตอบ RegisterAuthenticationAgent (ตรวจ body session/locale/path), ส่ง
  `BeginAuthentication` (cookie-9), ตรวจ `AuthenticationAgentResponse2`
  (uid=getuid, cookie-9), ตอบ begin reply, ตรวจ stdout + exit 0
- รัน `td-shell` tests 5 ครั้ง: 4 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **136 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **136/136 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี authority daemon จริง/ไม่มี password UI จริง (ตอบ
AUTHENTICATE ทันที) และไม่ได้อ่าน prompt จากคีย์บอร์ด

## หลักฐานที่ทำแล้ว (slice 37 — clipboard capture-from-fd)

เพิ่มจุด tee ฝั่ง server ให้ store เก็บสำเนา clipboard ได้จริง: compositor สร้าง
pipe, ส่ง write end ให้ `wl_data_source.send`, แล้วอ่าน read end เข้า store ผ่าน
`td_clipboard_capture` — ข้อมูลจึงอยู่ต่อแม้ source client ออกไป

- `libtd-wayland/src/td-clipboard.{h,c}` (เพิ่ม):
  - `td_clipboard_capture(cb, primary, mime, fd)` — อ่าน `fd` จนถึง EOF หรือ
    cap `TD_CLIPBOARD_MAX_DATA` (1 MiB) แล้วเรียก `td_clipboard_set`; byte
    เกิน cap = `TD_ERR_INVALID`, read error = `TD_ERR_IO`, NULL/mime ว่าง/fd ติดลบ
    = `TD_ERR_INVALID`; **ไม่ปิด fd** (caller เป็นเจ้าของ)
- `libtd-wayland/tests/test-wayland-clipboard-capture.c` (ใหม่): pipe ที่เขียน
  แล้วปิด write end, capture แล้ว get กลับ; selection ว่าง (len 0); primary แยก
  จาก regular; NULL/mimeว่าง/fd=-1; history ถูก push 1 รายการ
- รัน `libtd-wayland` tests 5 ครั้ง: 24 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **137 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **137/137 PASS** ไม่มี leak

หมายเหตุ: เป็น primitive ที่ทดสอบด้วย pipe fixture — ยังไม่ผูกเข้า event loop
ของ compositor (ยังไม่เรียก `wl_data_source.send` จริง/ไม่มี tee อัตโนมัติเมื่อ
set_selection)

## หลักฐานที่ทำแล้ว (slice 38 — MPRIS track length + position tick)

เพิ่มความยาวเพลงและ tick  Position ให้แถบความคืบหน้าของ panel ทำงานได้: model
เก็บ length (unknown = -1) และเลื่อน position ระหว่างเล่น หยุดที่ปลายเพลง

- `libtd-widget/src/td-mpris.{h,c}` (`td-widget.h`, เพิ่ม):
  - `td_mpris_player_set_length(p, us)` / `_length(p)` — us = -1 = unknown,
    < -1 = INVALID
  - `td_mpris_player_tick(p, delta_us)` — ถ้า playing จะบวก position; ถึง
    length ที่รู้ → clamp + ตั้ง status = stopped; paused/stopped ไม่ขยับ;
    delta < 0 = INVALID
- `td-trayd/src/main.c`:
  - `mpris_apply_state` ใช้ `st->length_us` → `td_mpris_player_set_length`
  - บรรทัด `mpris name/update` เพิ่ม `len=%lld`
- `libtd-widget/tests/test-mpris.c` (ขยาย): default -1, set/clear length,
  tick playing/paused, clamp-at-end + stop, errors/NULL
- `td-trayd/tests/test-trayd-mpris-serve.c` (ขยาย): ตรวจ `len=180000000`
  (มาจาก `mpris:length` ใน GetAll)
- รัน `libtd-widget` (36) + `td-trayd` (6) tests 5 ครั้ง: PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **137 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **137/137 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี timer จริงที่เรียก tick (panel ต้องเดินเอง) และไม่มีการ
sync position กับ player เป็นช่วง ๆ

## หลักฐานที่ทำแล้ว (slice 39 — com.canonical.dbusmenu codec)

tray item เปิดเมนูของตัวเองผ่าน object ที่ implement `com.canonical.dbusmenu`
ให้ panel ดึง tree ครั้งเดียว (GetLayout) แล้วส่ง click (Event) และ AboutToShow

- `libtd-dbus/src/td-dbusmenu.{h,c}` (ใหม่):
  - `td_dbusmenu_build_get_layout(parent_id, depth, props[], nprops, ...)` —
    signature `iias` (props ว่าง = ขอทุก property)
  - `td_dbusmenu_build_event(id, event_id, timestamp, ...)` — `isvu`
    (data = `a{sv}` ว่าง)
  - `td_dbusmenu_build_about_to_show(id, ...)` — `i`
  - `td_dbusmenu_parse_layout(body, len, entries, cap, count)` — decode
    `u(ia{sv}av)` เป็น list เรียง pre-order: `td_dbusmenu_entry { id, label,
    type, enabled(-1 unknown), visible(-1), depth, has_children }`; เกิน cap =
    `TD_ERR_BUSY`
  - `td_dbusmenu_entry_init`
- `libtd-dbus/tests/test-dbusmenu.c` (ใหม่): builder round-trip ทั้ง 3,
  decode tree root+2 children (id/label/enabled/depth/has_children),
  cap เล็ก → BUSY, NULL/len 0 → INVALID/IO, entry init
- รัน `libtd-dbus` tests 5 ครั้ง: 16 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **138 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **138/138 PASS** ไม่มี leak

หมายเหตุ: เป็น codec บริสุทธิ์ — ยังไม่ผูก td-trayd ให้ดึงเมนูจริงมาแทน
`td_tray_item_menu` (menu ยังมาจาก model) และไม่มี `Event` ที่ส่งจริง

## หลักฐานที่ทำแล้ว (slice 40 — td-trayd ดึง tray item menu ผ่าน GetLayout)

ต่อ slice 39 ให้ `td-trayd --serve` ใช้ codec จริง: เมื่อ resolve item ได้และ
property `Menu` ชี้ไปที่ object หนึ่ง จะเรียก `com.canonical.dbusmenu.GetLayout`
บน bus name ของ item แล้วเพิ่ม entry เข้าเมนูของ item ใน tray model

- `td-trayd/src/main.c` (เพิ่ม):
  - `tray_fetch_menu(conn, tray, id, dest, menu_path)` — `td_dbusmenu_build_get_layout(0,-1,NULL,0)`
    → `td_dbus_call("GetLayout","iias")` → `td_dbusmenu_parse_layout` →
    ข้าม root (entries[0]) แล้ว `td_tray_menu_add` แต่ละ entry (type
    "separator" → `TD_TRAY_ENTRY_SEPARATOR`)
  - `tray_resolve_item` เรียก `tray_fetch_menu` เมื่อ `it.menu[0] != '\0'`
  - log `item menu id=... entries=N` และ `item menu id=... row=K menu_id=.. label=.. kind=.. depth=..`
- `td-trayd/tests/test-trayd-serve.c` (ขยาย): GetAll ตอบ `Menu=/MenuBar`,
  ตอบ `GetLayout` (`u(ia{sv}av)`) root + 3 children (Open / separator / Quit),
  ตรวจ log ทั้ง 4 บรรทัด (entries=4, row 0/1/2 + kind + depth)
- รัน `td-trayd` tests 5 ครั้ง: 6 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **138 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **138/138 PASS** ไม่มี leak

หมายเหตุ: เมนูถูกเพิ่มเข้า model แต่ยังไม่ส่ง `Event` ตอนคลิก และไม่เรียก
`AboutToShow` (model เก็บได้แค่ label/kind ไม่เก็บ menu id → ยังคลิกไม่ได้จริง)

## หลักฐานที่ทำแล้ว (slice 41 — tray menu entry ids + click dispatch)

เก็บ id ของ entry (com.canonical.dbusmenu) ไว้ใน model เพื่อให้คลิกแล้ว route
กลับไปที่ item ได้ แล้วเพิ่ม option ส่ง `Event` จริง

- `libtd-widget/src/td-tray.{h,c}` (เพิ่ม):
  - `struct td_tray_entry` มี `menu_id` (default -1)
  - `td_tray_menu_append_id(m, label, kind, menu_id)` + `td_tray_menu_append`
    = `_id(..., -1)`
  - `td_tray_menu_id_at(m, i)` (bad → -1)
  - `td_tray_menu_add_id(t, id, label, kind, menu_id)` + `td_tray_menu_add`
    = `_id(..., -1)`
  - `td_tray_context_menu` copy `menu_id` มาด้วย (close entry = -1)
- `libtd-widget/tests/test-tray.c` (ขยาย): id default -1, `_id` เก็บ id (42),
  context menu copy id (42), close = -1, bad index = -1
- `td-trayd/src/main.c`:
  - `tray_fetch_menu` ใช้ `td_tray_menu_add_id(..., entries[i].id)`
  - `tray_send_menu_event(...)` build `Event(id,"clicked",ts)` → call
  - option ใหม่ `--menu-click ROW` (0-based ไม่นับ root) ส่ง Event ของ row นั้น
  - log `item menu event id=... menu_id=.. event=clicked result=ok|error`
- `td-trayd/tests/test-trayd-serve.c` (ขยาย): ส่ง `--menu-click 2`, ตรวจ
  `Event(isvu)` (id=3, clicked, a{sv}) ไปที่ `:1.77 /MenuBar` + log result=ok
- รัน `libtd-widget` (36) + `td-trayd` (6) tests 5 ครั้ง: PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **138 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **138/138 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี UI คลิกจริง (ทดสอบส่ง Event แบบกำหนด row) และยังไม่เรียก
`AboutToShow`; "Close app" ยังไม่ map เป็น `Event` (close entry ไม่มี menu id)

## หลักฐานที่ทำแล้ว (slice 42 — clipboard capture-and-forward)

tee ฝั่ง server สำหรับ `wl_data_offer.receive`: อ่าน source pipe เข้า store
พร้อมเขียนไบต์เดียวกันออกไปให้ destination ทันที ข้อมูลจึงถึง client และ
server เก็บสำเนาได้ในจังหวะเดียว

- `libtd-wayland/src/td-clipboard.{h,c}` (เพิ่ม):
  - `td_clipboard_capture_to(cb, primary, mime, fd, out_fd)` — เหมือน
    `td_clipboard_capture` แต่ forward ทุก chunk ไป `out_fd` (ถ้า >= 0);
    `td_clipboard_capture` = `_to(..., -1)`; write fail = `TD_ERR_IO`;
    ไม่ปิด fd ใด ๆ; ยัง cap 1 MiB
- `libtd-wayland/tests/test-wayland-clipboard-tee.c` (ใหม่): capture+forward
  (destination ได้ "hello tee", store ได้เหมือนกัน + history 1),
  out_fd=-1 (capture อย่างเดียว), stream ว่าง (forward 0 ไบต์, store ว่าง),
  validation NULL/mimeว่าง/fd=-1
- รัน `libtd-wayland` tests 5 ครั้ง: 25 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **139 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **139/139 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูกเข้า `data_offer_receive` ของ compositor จริง (ต้องมี
event loop + non-blocking pipe เพื่อไม่บล็อก source; primitive นี้พร้อมสำหรับ
จุดนั้น)

## หลักฐานที่ทำแล้ว (slice 43 — AboutToShow ก่อนดึง layout)

ปิดครบชุด dbusmenu: ก่อนดึง layout ให้แจ้ง item ว่าเมนูกำลังเปิด ด้วย
`com.canonical.dbusmenu.AboutToShow` (panel แจ้ง item ให้ populate เมนู)
- `td-trayd/src/main.c` (เพิ่ม):
  - `tray_about_to_show(conn, id, dest, menu_path)` — `td_dbusmenu_build_about_to_show(0)`
    → `td_dbus_call(\"AboutToShow\",\"i\")`; log
    `item menu about-to-show id=... menu_id=0 result=ok|error`
  - `tray_fetch_menu(..., menu_open, menu_click)` เรียก `tray_about_to_show` ก่อน
    GetLayout เมื่อ `menu_open`
  - `tray_resolve_item` / `serve_watcher` thread `menu_open` เพิ่ม
  - option ใหม่ `--menu-open`
- `td-trayd/tests/test-trayd-serve.c` (ขยาย): ส่ง `--menu-open`, ตรวจ call
  `AboutToShow(i)` ไปที่ `:1.77 /MenuBar` ก่อน `GetLayout` + log result=ok
- รัน `td-trayd` tests 5 ครั้ง: 6 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **139 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **139/139 PASS** ไม่มี leak

หมายเหตุ: เป็นการยิง AboutToShow เชิงบังคับตอน resolve item ไม่ได้ผูกกับ UI เปิดเมนูจริง

## หลักฐานที่ทำแล้ว (slice 44 —  graceful "Close app")

ทำให้ entry "Close app" ของ TMOS ทำงานจริงแบบ graceful: หา entry quit ของ
item เองแล้วส่ง click `Event` ให้แอปปิดตัวเอง (ไม่ส่งสัญญาณ SIGKILL)
- `libtd-widget/src/td-tray.{h,c}` (เพิ่ม):
  - `td_tray_menu_find_label(m, label)` — หา index ของ entry ปกติที่ label
    ตรง (ไม่สนตัวพิมพ์) หรือ -1- `libtd-widget/tests/test-tray.c` (ขยาย): find_label case-insensitive (\"quit\"→2,
  \"OPEN\"→0), ไม่เจอ → -1, NULL args → -1- `td-trayd/src/main.c`:
  - refactor `tray_send_event` (คืน rc) + `tray_send_menu_event` (log)
  - `tray_close_item(conn, tray, id, dest, menu_path)` — หา label {\"quit\",
    \"exit\", \"close\", \"close app\"} ในเมนูของ item แล้วส่ง `Event` ของ entry นั้น;
    ไม่มี → log `result=no-quit-entry`
  - `tray_resolve_item` เรียก `tray_close_item` เมื่อ `tray_close`
  - option ใหม่ `--tray-close`
  - log `item close id=... label=... menu_id=.. result=ok|error`
- `td-trayd/tests/test-trayd-serve.c` (ขยาย): ส่ง `--tray-close`, ตรวจ `Event`
  (id=3) เพิ่มอีกครั้ง + log close result=ok
- รัน `libtd-widget` (36) + `td-trayd` (6) tests 5 ครั้ง: PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **139 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **139/139 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี UI คลิก "Close app" จริง (ทดสอบสั่ง `--tray-close`); ถ้า item
ไม่มี entry quit จะไม่ปิด (log no-quit-entry) ตามนโยบายไม่ SIGKILL

## หลักฐานที่ทำแล้ว (slice 45 — ผูก clipboard store เข้า receive path จริง)

เก็บข้อมูล clipboard ให้รอดเมื่อ source client ออก: ตอน `wl_data_offer.receive`
ฝั่ง server สร้าง pipe, ส่ง write end ให้ source (`data_source.send`), อ่าน
read end เข้า store พร้อม forward ไป destination fd พร้อมกัน (tee)

- `libtd-wayland/src/td-wl-internal.h`: `struct td_wl_server` เพิ่ม `td_clipboard *clipboard`
- `libtd-wayland/src/td-wayland.c`:
  - `td_wl_server_create` สร้าง store (fail → คืน NULL), `td_wl_server_destroy` คืนหน่วยความจำ
  - accessors: `td_wl_server_clipboard`, `td_wl_server_clipboard_get`, `td_wl_server_clipboard_mime_count`
- `libtd-wayland/src/td-wl-data-device.c` (`data_offer_receive`): tee ผ่าน pipe (regular, primary=0)
- `libtd-wayland/src/td-wl-primary-selection.c` (`primary_offer_receive`): tee ผ่าน pipe (primary=1)
- `libtd-wayland/tests/test-wayland-data-device.c` (ขยาย): หลัง transfer ตรวจ get regular "text/plain" = CLIP_TEXT + mime_count regular ≥ 1, primary == 0
- `libtd-wayland/tests/test-wayland-primary-selection.c` (ขยาย): ตรวจ get primary "text/plain" = PRIMARY_TEXT + mime_count primary ≥ 1, regular == 0
- รัน `libtd-wayland` tests 5 ครั้ง: 25 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **139 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **139/139 PASS** ไม่มี leak

หมายเหตุ: tee เป็นแบบ synchronous (อ่านจน EOF) จึงต้อง flush send event ให้
source ก่อน แล้วบล็อกรอ source เขียน — client ที่ดีจะปิด fd หลังเขียนจึงไม่มี
ปัญหา; ในอนาคตควรย้ายเป็น fd-watch บน `td_loop` เพื่อไม่หยุด event loop

## หลักฐานที่ทำแล้ว (slice 46 — tee แบบ non-blocking บน td_loop)

เอา tee ออกจาก synchronous path: ตอน `receive` สร้าง pipe, ส่ง write end ให้
source แล้วลงทะเบียน read end กับ `td_loop`; callback จะอ่านเท่าที่มี, forward
ไป destination fd, สะสมลง buffer (cap 1 MiB) จน EOF แล้วเก็บลง store —
event loop ไม่หยุดรอ source ที่ช้า/ค้าง

- `libtd-wayland/src/td-wl-capture.c` (ใหม่):
  - `struct td_wl_capture` (srv/read_fd/dest_fd/primary/mime/data/len/cap/overflow/link)
  - `capture_ready` (fd-watch: forward + append, EAGAIN = รอ, EOF = finalize),
    `capture_forward`, `capture_append` (โตถึง `TD_CLIPBOARD_MAX_DATA`, overflow = ทิ้ง store)
  - `td_wl_capture_begin(srv, read_fd, dest_fd, primary, mime)` — ตั้ง read_fd
    non-blocking + `td_loop_add(EPOLLIN)`; สำเร็จ = โอน fd ทั้งคู่, ล้มเหลว = คืน fd ไม่แตะ (fallback sync)
  - `td_wl_captures_flush(srv)` — finalize ทุก capture ตอน detach/destroy
- `libtd-wayland/src/td-wl-internal.h`: `struct td_wl_capture` + `wl_list captures` + decls
- `libtd-wayland/src/td-wayland.c`: init `captures`, `detach` flush ก่อนถอด wl_fd
- `libtd-wayland/src/td-wl-data-device.c` / `td-wl-primary-selection.c`:
  ใช้ `td_wl_capture_begin` เมื่อมี `srv->loop`; ถ้าไม่มี falls back เป็น synchronous tee (slice 45)
- test เดิม (`test-wayland-data-device.c`, `test-wayland-primary-selection.c`)
  ผ่านโดยใช้ async path (server attach loop) — store ยังได้ข้อมูลถูกต้อง
- รัน `libtd-wayland` tests 5 ครั้ง: 25 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **139 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **139/139 PASS** ไม่มี leak

หมายเหตุ: `dest_fd` ยังเป็น blocking write (ข้อมูลปกติเล็กกว่าขนาด pipe) — ถ้า
destination ไม่ยอมอ่านและข้อมูลใหญ่ อาจสะดุดได้; ยังไม่ handle SIGPIPE ของ pipe

## หลักฐานที่ทำแล้ว (slice 47 — อ่าน ALSA control/mixer จริง)

อ่านการ์ดเสียงจริงผ่าน control node (`/dev/snd/controlC<N>`) แบบอ่านอย่างเดียว
(ไม่เขียนค่า mixer) แล้วโหลดเข้า mixer model เดิม

- `libtd-audio/src/td-alsa.c`:
  - `td_audio_probe_ctl(path, out)` — `SNDRV_CTL_IOCTL_CARD_INFO` → card/id/driver/name/mixername
    (คัด fixed-width field ให้ NUL-terminated ผ่าน `copy_field`)
  - `td_audio_ctl_scan(dir, out, cap, count)` — enumerate `controlC<N>`, probe, sort by card
  - `td_audio_ctl_read(ctl_path, name, out)` — `ELEM_INFO` (numid=0 = ค้นด้วยชื่อ) +
    `ELEM_READ` → type (INTEGER/BOOLEAN/OTHER) + min/max + ค่าช่องแรก + channels
  - `td_audio_mixer_apply_ctl(m, v)` — INTEGER → control ตาม min/max/ค่าจริง;
    BOOLEAN → control 0/1 ที่ mute = สถานะสวิตช์ (OTHER → TD_ERR_INVALID)
- `libtd-audio/src/td-audio.h`: `td_audio_ctl_info`, `td_audio_ctl_type`,
  `td_audio_ctl_value`, decls + constants
- `libtd-audio/tests/test-alsa-ctl.c` (ใหม่): fixture (arg validation, `/dev/null`
  → IO, node ไม่มี → NOTFOUND, element ไม่มี → NOTFOUND) + hardware scan
- `libtd-audio/module.conf`: degrade-note เพิ่ม control read

หลักฐานฮาร์ดแวร์จริง (Fedora 44 เครื่องพัฒนา — `/dev/snd` 3 control cards):

```
test-alsa-ctl: /dev/snd control entries=3
test-alsa-ctl: control /dev/snd/controlC0 card=0 id=HDMI driver=HDA-Intel name=HDA ATI HDMI mixer=ATI R6xx HDMI
test-alsa-ctl: control /dev/snd/controlC1 card=1 id=Generic driver=HDA-Intel name=HD-Audio Generic mixer=Realtek ALC897
test-alsa-ctl: element /dev/snd/controlC1/Master Playback Volume type=0 min=0 max=87 value=56 channels=1
test-alsa-ctl: control /dev/snd/controlC2 card=2 id=Device driver=USB-Audio name=USB Audio Device mixer=USB Mixer
```

- รัน `libtd-audio` tests 5 ครั้ง: 4 PASS ทุกครั้ง (เดิม 3)
- `make verify`: exit 0, 18 modules, **140 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **140/140 PASS** ไม่มี leak

หมายเหตุ: อ่านอย่างเดียว — ยังไม่เขียนค่าไปฮาร์ดแวร์ (hw mixer write) และยังไม่
map ชื่อ control มาตรฐาน (Master/PCM) เข้า route อัตโนมัติ; ค่า `value` เป็นช่องแรก

## หลักฐานที่ทำแล้ว (slice 48 — tee เขียนแบบกัน SIGPIPE)

tee เขียนข้อมูลลง destination fd ของ client — ถ้า client ปิด read end ไปแล้ว
(เช่น crash ระหว่าง paste) `write()` จะเกิด SIGPIPE แล้วฆ่า compositor ทั้งตัว
แก้ด้วย helper ที่บล็อก SIGPIPE เฉพาะรอบ write แล้ว drain signal ที่เกิดจาก write
ของเรา → คืน `EPIPE` แทน (`errno` คงไว้), ไม่แตะ signal disposition ของ process

- `libtd-wayland/src/td-wl-write.h` (ใหม่): `td_wl_write_nosigpipe(fd, buf, len)`
  (static inline, `sigprocmask(SIG_BLOCK)` + `sigtimedwait` แบบ zero-timeout;
  ไม่กวน SIGPIPE ที่ pending มาก่อน; คืน mask เดิม + `errno` เดิม)
- `libtd-wayland/src/td-wl-capture.c`: `capture_forward` ใช้ helper
- `libtd-wayland/src/td-clipboard.c`: `td_clipboard_capture_to` (sync fallback) ใช้ helper
- `libtd-wayland/tests/test-wayland-write-nosigpipe.c` (ใหม่):
  pipe ปกติได้ bytes ครบ / read end ปิด → `-1` + `EPIPE` (ไม่ตาย) /
  write 0 byte บน pipe ปิด → `0` / หลังเรียกแล้ว mask กลับเป็นปกติ (pipe ใหม่ยังเขียนได้)
- `libtd-wayland` → **26 tests** (เดิม 25)

หลักฐาน fixture (รันซ้ำได้):

- รัน `libtd-wayland` tests 5 ครั้ง: 26 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 49 — โหลดการ์ดจริงเข้า mixer model)

ต่อจาก slice 47: `td_audio_mixer_load_card(m, ctl_path)` รวมทุกอย่างของการ์ดหนึ่ง
ใบเข้า model ในคำสั่งเดียว (อ่านอย่างเดียว)

- `libtd-audio/src/td-alsa.c`:
  - `td_audio_mixer_load_card(m, ctl_path)`:
    - `td_audio_probe_ctl` → ใช้ card name (fallback id/"default") เป็น playback device
      (channels/rate = default 2ch/48000)
    - วน preference list `Master Playback Volume`, `Master`, `PCM Playback Volume`,
      `PCM`, `Speaker`, `Headphone` → ตัวแรกที่อ่านได้เป็น INTEGER → `td_audio_mixer_apply_ctl`
    - `td_audio_mixer_set_route(m, dev)` ให้ device นี้เป็น route
    - `TD_OK` / `TD_ERR_INVALID` / `TD_ERR_NOTFOUND` (probe ไม่ได้) / `TD_ERR_NOMEM`
- `libtd-audio/src/td-audio.h`: ประกาศ `td_audio_mixer_load_card`
- `libtd-audio/tests/test-alsa-ctl.c` (ขยาย): fixture (NULL/""/node ไม่มี → NOTFOUND,
  `/dev/null` → IO) + hardware: ทุกการ์ด load แล้ว device_count=1, route = ชื่อ device

หลักฐานฮาร์ดแวร์จริง (Fedora 44 — `/dev/snd` 3 การ์ด):

```
test-alsa-ctl: control /dev/snd/controlC0 card=0 id=HDMI driver=HDA-Intel name=HDA ATI HDMI mixer=ATI R6xx HDMI
test-alsa-ctl: load /dev/snd/controlC0 -> device=HDA ATI HDMI route=HDA ATI HDMI controls=0
test-alsa-ctl: control /dev/snd/controlC1 card=1 id=Generic driver=HDA-Intel name=HD-Audio Generic mixer=Realtek ALC897
test-alsa-ctl: element /dev/snd/controlC1/Master Playback Volume type=0 min=0 max=87 value=56 channels=1
test-alsa-ctl: load /dev/snd/controlC1 -> device=HD-Audio Generic route=HD-Audio Generic controls=1
test-alsa-ctl: control /dev/snd/controlC2 card=2 id=Device driver=USB-Audio name=USB Audio Device mixer=USB Mixer
test-alsa-ctl: load /dev/snd/controlC2 -> device=USB Audio Device route=USB Audio Device controls=1
```

- รัน `libtd-audio` tests 5 ครั้ง: 4 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 50 — เขียนค่า mixer จริง, opt-in)

ต่อจาก slice 47/49: เพิ่มทางเขียนค่า control จริง (`ELEM_WRITE`) สำหรับ UI ปรับเสียง
โดยปกติ gate จะอ่านอย่างเดียว; การเขียนจริงเปิดเฉพาะ `TD_TEST_AUDIO_HW=1`

- `libtd-audio/src/td-alsa.c`:
  - `td_audio_ctl_write(ctl_path, name, value)`:
    - `ELEM_INFO` (numid=0 = ค้นด้วยชื่อ) → ตรวจ type INTEGER + `ACCESS_WRITE` +
      min<max (ไม่ผ่าน → `TD_ERR_INVALID`)
    - clamp `value` เข้า [min,max], ตั้ง **ทุก channel** เป็นค่าเดียวกัน (slider เป็น scalar)
    - `SNDRV_CTL_IOCTL_ELEM_WRITE`
    - `TD_OK` / `TD_ERR_INVALID` / `TD_ERR_NOTFOUND` / `TD_ERR_IO`
- `libtd-audio/src/td-audio.h`: ประกาศ `td_audio_ctl_write`
- `libtd-audio/tests/test-alsa-ctl.c` (ขยาย): fixture (NULL/""/node ไม่มี → NOTFOUND)
  + hardware opt-in: อ่านค่าปัจจุบันของ `Master Playback Volume` (channels=1) แล้ว
  เขียนค่าเดิมกลับ (idempotent) + อ่านซ้ำยืนยันไม่เปลี่ยน

หลักฐานฮาร์ดแวร์จริง (`TD_TEST_AUDIO_HW=1` — เขียนค่าเดิม ไม่เปลี่ยนระดับเสียงจริง):

```
test-alsa-ctl: HW write (same value) /dev/snd/controlC1/Master Playback Volume value=56 rc=0
test-alsa-ctl: ok
test: libtd-audio OK (4)
```

- gate ปกติ (`make verify`) ไม่เขียนฮาร์ดแวร์ — เห็นเฉพาะบรรทัด read-only
- รัน `libtd-audio` tests 5 ครั้ง (โหมดปกติ): 4 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS** ไม่มี leak

หมายเหตุ: เขียนทุก channel เป็นค่าเดียวกัน; ถ้า control มี per-channel ต่างกันจะถูกปรับ
ให้เท่ากัน — caller ที่ต้องการคง balance ต้องอ่าน/แก้เอง; ยังไม่มี auto-map เข้า route

## หลักฐานที่ทำแล้ว (slice 51 — เลือกการ์ดเสียง default อัตโนมัติ)

`td_audio_mixer_load_default(m, dir)` สแกน control cards แล้วโหลดการ์ดที่ "ใช้งานได้"
เข้า model (อ่านอย่างเดียว) — เหมาะกับตอนเปิดเครื่องที่ยังไม่รู้ว่าการ์ดไหนคือ analog

- `libtd-audio/src/td-alsa.c`:
  - `td_audio_mixer_load_default(m, dir)`:
    - `td_audio_ctl_scan` (สูงสุด 16 การ์ด); ไม่มี cards → `TD_ERR_NOTFOUND`
    - เลือกการ์ดแรกที่มี level control ที่อ่านได้เป็น INTEGER จาก
      `Master Playback Volume`/`Master`/`PCM Playback Volume`/`PCM`
    - ไม่มีการ์ดที่มี level control → ใช้การ์ดแรก
    - โหลดด้วย `td_audio_mixer_load_card`
    - `TD_OK` / `TD_ERR_INVALID` / `TD_ERR_NOTFOUND` / `TD_ERR_NOMEM`
- `libtd-audio/src/td-audio.h`: ประกาศ `td_audio_mixer_load_default`
- `libtd-audio/tests/test-alsa-ctl.c` (ขยาย): fixture (NULL/""/dir ไม่มี → NOTFOUND)
  + hardware: `load_default("/dev/snd")` → device_count=1, route ตั้งค่า

หลักฐานฮาร์ดแวร์จริง (Fedora 44 — เลือก ALC897 ข้าม HDMI ที่ไม่มี level control):

```
test-alsa-ctl: load /dev/snd/controlC0 -> device=HDA ATI HDMI route=HDA ATI HDMI controls=0
test-alsa-ctl: load /dev/snd/controlC1 -> device=HD-Audio Generic route=HD-Audio Generic controls=1
test-alsa-ctl: load /dev/snd/controlC2 -> device=USB Audio Device route=USB Audio Device controls=1
test-alsa-ctl: default card -> device=HD-Audio Generic route=HD-Audio Generic controls=1
```

- รัน `libtd-audio` tests 5 ครั้ง: 4 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 52 — dbusmenu checkbox/radio)

เมนู tray จริงมี item แบบ checkbox/radio (`toggle-type`/`toggle-state`) — codec เดิมอ่าน
แค่ label/type/enabled/visible ทำให้ state หาย; slice นี้ parse เพิ่ม

- `libtd-dbus/src/td-dbusmenu.h`:
  - `td_dbusmenu_entry` เพิ่ม `int toggle_type` (0 none, 1 checkmark, 2 radio)
    และ `int toggle_state` (-1 unknown, 0/1)
  - `td_dbusmenu_entry_init` ตั้ง `toggle_state = -1`
- `libtd-dbus/src/td-dbusmenu.c` (`parse_props`):
  - `toggle-type` (s): `checkmark` → 1, `radio` → 2, อื่น ๆ → 0
  - `toggle-state` (i): 0/1 (ค่าอื่นที่ไม่ใช่ 0 ถือเป็น 1)
- `libtd-dbus/tests/test-dbusmenu.c` (ขยาย):
  - init defaults: `toggle_type == 0`, `toggle_state == -1`
  - root (ไม่มี toggle) + checkbox on (1/1) + radio off (2/0) + plain (0/-1)

หลักฐาน fixture (รันซ้ำได้):

- `libtd-dbus` tests: **16 PASS** (test-dbusmenu + test-tray-dbus)
- รัน `libtd-dbus` tests 5 ครั้ง: 16 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 53 — tray menu model พา toggle state ไปถึง UI)

slice 52 parse toggle ได้แต่ไม่มีที่เก็บ; slice นี้ทำให้ tray menu model เก็บ + คัดลอก
สถานะ checkbox/radio ไปถึง context menu ที่ UI จะวาด

- `libtd-widget/src/td-widget.h`:
  - `td_tray_menu_append_full(m, label, kind, menu_id, toggle_type, toggle_state)`
    (`toggle_type` 0 none / 1 checkmark / 2 radio; `toggle_state` -1 unknown / 0 / 1)
  - `td_tray_menu_add_full(t, id, label, kind, menu_id, toggle_type, toggle_state)`
  - accessors `td_tray_menu_toggle_type_at` / `td_tray_menu_toggle_state_at`
    (คืน -1 เมื่อ index ผิด)
- `libtd-widget/src/td-tray.c`:
  - `struct td_tray_entry` เพิ่ม `toggle_type`/`toggle_state`
  - `append`/`append_id`/`add`/`add_id` เดิมDelegate ไป `*_full` (ค่า default 0/-1)
  - separator บังคับ toggle เป็น 0/-1 เสมอ; ค่า toggle นอกช่วง → `TD_ERR_INVALID`
  - `td_tray_context_menu` คัดลอก toggle ของทุก entry (ผ่าน `append_full`)
- `td-trayd/src/main.c`: fetch menu ใช้ `td_tray_menu_add_full` ส่ง
  `entries[i].toggle_type/state`; บรรทัด dump เพิ่ม `toggle=T/S`
- tests:
  - `libtd-widget/tests/test-tray.c`: append_full (checkmark on / radio off /
    separator reset), accessors + out-of-range, add_full + context-menu copy
  - `td-trayd/tests/test-trayd-serve.c`: layout มี item `Mute` (checkmark, on)
    → row=3 `toggle=1/1`; entry อื่น `toggle=0/-1`

หลักฐาน fixture (รันซ้ำได้):

- `libtd-widget` tests: **36 PASS**; `td-trayd` tests: **6 PASS**
- รันทั้งสองโมดูล 5 ครั้ง: 36 PASS + 6 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 54 — MPRIS ตั้งระดับเสียง)

MPRIS `Volume` เป็น property แบบ read-write (ไม่ใช่ method) — การปรับเสียงจึงต้อง
`org.freedesktop.DBus.Properties.Set`; builder `td_mpris_dbus_build_set_volume`
มีอยู่แล้วตั้งแต่ slice 18 แต่ยังไม่มี dispatch

- `td-trayd/src/main.c`:
  - `mpris_control(..., int volume_pct)` + action `volume`:
    member `Set`, interface `org.freedesktop.DBus.Properties`, signature `ssv`,
    body จาก `td_mpris_dbus_build_set_volume` (interface, "Volume", variant d)
  - `serve_watcher(..., int mpris_volume_pct)` ส่งต่อ
  - CLI `--mpris-volume PCT` (default 50); ค่านอก 0..100 → builder คืน
    `TD_ERR_INVALID`, พิมพ์ error และไม่ส่ง call
- `td-trayd/tests/test-trayd-mpris-control.c` (refactor เป็น `run_case`):
  - case `playpause`: Player.PlayPause, signature ว่าง (ยังคงเดิม)
  - case `volume 55`: Properties.Set `ssv` — ตรวจ interface string =
    `org.mpris.MediaPlayer2.Player`, ชื่อ prop = `Volume`, variant `d` = 0.55,
    log `action=Set result=ok`

หลักฐาน fixture (รันซ้ำได้):

- `td-trayd` tests: **6 PASS**
- รัน `td-trayd` 5 ครั้ง: 6 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 55 — เขียนค่า model กลับลงการ์ดจริง)

ต่อจาก slice 49–51: model โหลดค่าจริงได้แล้ว แต่ยังไม่มีทางเขียนกลับ; slice นี้ปิดวงจร
load → ปรับใน model → เขียนลงการ์ด (ยังอ่านค่าอย่างเดียวใน gate ปกติ)

- `libtd-audio/src/td-audio.h`: ประกาศ
  `td_audio_mixer_write_control(m, ctl_path, control)`
- `libtd-audio/src/td-alsa.c`:
  - ค้น control ใน model ตามชื่อ; ไม่มี → `TD_ERR_NOTFOUND`
  - mute=1 → อ่าน element จริงเพื่อเอา `min` แล้วเขียน `min` (ยังไม่มี switch toggle)
  - ปกติ → เขียนค่าใน model ผ่าน `td_audio_ctl_write` (clamp ที่ชั้น ctl)
- `libtd-audio/tests/test-alsa-ctl.c` (ขยาย):
  - fixture: NULL/""/control ไม่มี → `TD_ERR_INVALID`/`NOTFOUND`;
    การ์ดปลอม → `NOTFOUND` (ไม่เขียนอะไร)
  - hardware opt-in (`TD_TEST_AUDIO_HW=1`): เขียนค่าที่โหลดมาเดิมกลับ
    (idempotent) + อ่านซ้ำยืนยันไม่เปลี่ยน

หลักฐานฮาร์ดแวร์จริง (`TD_TEST_AUDIO_HW=1` — เขียนค่าเดิม):

```
test-alsa-ctl: HW write-control /dev/snd/controlC1/Master Playback Volume value=56 rc=0
test-alsa-ctl: HW write (same value) /dev/snd/controlC1/Master Playback Volume value=56 rc=0
test-alsa-ctl: HW write-control /dev/snd/controlC2/PCM Playback Volume value=34 rc=0
```

- gate ปกติ (`make verify`) ไม่เขียนฮาร์ดแวร์
- รัน `libtd-audio` tests 5 ครั้ง (โหมดปกติ): 4 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 56 — MPRIS LoopStatus/Shuffle property writes)

`LoopStatus` และ `Shuffle` ก็เป็น property แบบ read-write เหมือน `Volume`; slice นี้
เพิ่ม builder ทั้งสอง + dispatch ใน `td-trayd` ให้ตั้งค่าผ่าน
`org.freedesktop.DBus.Properties.Set` (`ssv`)

- `libtd-dbus/src/td-mpris-dbus.h` / `.c`:
  - `td_mpris_dbus_build_set_loop_status(status, out, cap, out_len)`:
    interface = `org.mpris.MediaPlayer2.Player`, prop `LoopStatus`,
    Variant `s`; ค่าที่รับได้คือ `"None"`/`"Track"`/`"Playlist"` เท่านั้น
    (อื่น ๆ → `TD_ERR_INVALID`)
  - `td_mpris_dbus_build_set_shuffle(on, out, cap, out_len)`: prop `Shuffle`,
    Variant `b`; `on` ต้องเป็น 0/1 (อื่น ๆ → `TD_ERR_INVALID`)
- `td-trayd/src/main.c`:
  - `mpris_control(..., const char *loop_status, int shuffle)` + action
    `loop` / `shuffle` (member `Set`, interface
    `org.freedesktop.DBus.Properties`, signature `ssv`)
  - CLI `--mpris-loop STATUS` (default `None`) + `--mpris-shuffle 0|1`
    (default `1`); ค่าไม่ถูกต้อง → พิมพ์ error แล้วไม่ส่ง call
  - แก้ bug buffer: body ของ `mpris_control` เดิม `body[64]` เล็กเกินไปสำหรับ
    `ssv` + `LoopStatus` + `Track` (ต้อง 66 bytes) → เปลี่ยนเป็น `body[128]`
- `libtd-dbus/tests/test-mpris-dbus.c` (ขยาย): ตรวจ body ของ
  LoopStatus (`Track`) และ Shuffle (`1`) + ค่าไม่ถูกต้อง (`Bogus`, `NULL`, `2`)
  เป็น `TD_ERR_INVALID`
- `td-trayd/tests/test-trayd-mpris-control.c` (refactor `run_case` รับ option
  เดียว + `value_kind`): เพิ่มเคส `loop --mpris-loop Track`
  (Properties.Set `ssv` prop `LoopStatus` = `Track`) และ
  `shuffle --mpris-shuffle 0` (prop `Shuffle` = false)

หลักฐาน fixture (รันซ้ำได้):

- `libtd-dbus` tests: **16 PASS**; `td-trayd` tests: **6 PASS**
- รันทั้งสองโมดูล 5 ครั้ง: 16 PASS + 6 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 57 — real sample playback + pure tone)

slice 14 เดิมเล่นได้แค่ silence; slice นี้เพิ่มการเล่น "ตัวอย่างเสียงจริง" และ
ตัวสร้างโทนบริสุทธิ์ (fixture-testable) เพื่อให้ path playback มีเนื้อเสียงจริง

- `libtd-audio/src/td-audio.h` / `.c`:
  - `td_audio_tone_fill(buf, frames, channels, rate, freq_hz, amplitude)`:
    เติม sine แบบ interleaved S16_LE แบบ pure (ไม่ทำ I/O)
  - ใช้ Bhaskara I approximation แทน `sin()` เพราะ build ไม่ link libm
    (และ GCC constant-fold `sin(const)` ทำให้หลอกตาว่าลิงก์ผ่าน)
- `libtd-audio/src/td-alsa.c`:
  - ดึงสาธารณูปของ `td_audio_play_silence` ออกเป็น `play_buffer()` (open
    non-blocking + hw_params + prepare + write + drain)
  - `td_audio_play_samples(path, rate, channels, data, frames, frames_written)`:
    เขียน sample ที่ผู้เรียกให้ลง playback PCM node
  - `td_audio_play_silence` เรียก `play_buffer` ด้วยบัฟเฟอร์ศูนย์เหมือนเดิม
- `libtd-audio/tests/test-alsa-probe.c` (ขยาย):
  - fixture: `td_audio_tone_fill` argument validation (NULL/0 frames/0
    channels/0 rate/freq<=0/amp นอกช่วง) + ตรวจว่าโทนขึ้นต้นที่ 0,
    peak ~ amplitude (30000), ทุก channel เท่ากัน
  - fixture: `td_audio_play_samples` argument validation + node ปลอม → NOTFOUND
  - hardware opt-in (`TD_TEST_AUDIO_HW=1`): silence แล้วต่อด้วยโทน 440 Hz
    ~0.1 วินาที ผ่าน `td_audio_play_samples`

หลักฐานฮาร์ดแวร์จริง (`TD_TEST_AUDIO_HW=1`):

```
test-alsa-probe: HW silence /dev/snd/pcmC0D10p rc=0 frames=4800
test-alsa-probe: HW tone /dev/snd/pcmC0D10p rc=0 frames=4800
```

- gate ปกติ (`make verify`) ไม่เล่นเสียง (ไม่ตั้ง TD_TEST_AUDIO_HW)
- fixture: `test-alsa-probe: tone peak=30000 (amplitude 30000)`
- รัน `libtd-audio` tests 5 ครั้ง: 4 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 58 — media-key bridge → audio + real card)

models สามชิ้น (evdev key → `td_media`, mixer change, real-card write) มีอยู่แล้ว
แต่ไม่เคยต่อกันเป็น pipeline เดียว; slice นี้เพิ่มตัวเชื่อมใน libtd-audio

- `libtd-audio/src/td-audio.h` / `.c`:
  - `td_audio_handle_media_key(m, control, ctl_path, keycode, step, target,
    level, muted)`:
    - decode keycode ผ่าน `td_media_from_key`; `TD_MEDIA_NONE` → `TD_ERR_INVALID`
    - apply ผ่าน `td_audio_mixer_apply_media` (level 0..100, target)
    - ถ้า `ctl_path` ไม่ว่างและ target เป็น volume → เขียนค่าลงการ์ดจริงผ่าน
      `td_audio_mixer_write_control` (mute เขียน element min ตาม slice 55)
    - เติม `target`/`level`/`muted` (out pointer ใดเป็น NULL ได้)
- `libtd-audio/tests/test-audio-media.c` (ขยาย):
  - bad keycode (0) / NULL mixer / NULL control → `TD_ERR_INVALID`;
    control ไม่มี → `TD_ERR_NOTFOUND`
  - volume-up key +5 → level 55, target volume, mute 0
  - mute key → toggle mute 1 แล้ว 0
  - `ctl_path` ปลอม + volume key → `TD_ERR_NOTFOUND` (write ล้มเหลว)
  - `ctl_path` ปลอม + brightness key → `TD_OK` (brightness ไม่เขียนการ์ด)

หลักฐาน fixture (รันซ้ำได้):

- `libtd-audio` tests: **4 PASS** (`test-audio-media: ok`)
- รัน `libtd-audio` tests 5 ครั้ง: 4 PASS ทุกครั้ง
- ไม่มีการเขียนฮาร์ดแวร์ใน gate ปกติ (path ปลอมคืน NOTFOUND ก่อนถึง write จริง)
- `make verify`: exit 0, 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 59 — td-shell media-key → audio → OSD)

Slice 58 ให้ตัวเชื่อมระดับ lib; slice นี้ยก pipeline ทั้งหมดขึ้นมาที่โปรแกรม
`td-shell` ซึ่งถือ OSD model อยู่แล้ว (เพิ่ม `libtd-audio` เป็น dependency)

- `td-shell/module.conf`: deps + `libtd-audio`
- `td-shell/src/main.c`:
  - โหมด `--media-key KEY [--ctl PATH] [--step N]`
  - `media_demo()`: สร้าง mixer, ถ้า `--ctl` โหลดการ์ดจริง
    (`td_audio_mixer_load_card`) ไม่งั้น seed control `Master` 0..100 = 50;
    เรียก `td_audio_handle_media_key` (decode → apply → เขียนการ์ดถ้ามี)
  - อัปเดต OSD: target volume → `td_osd_show(volume, level)`;
    target brightness → `td_osd_step(brightness, delta*step)`
  - พิมพ์บรรทัดเดียว: key/action/target/audio-level/muted/osd(kind/level)/visible
- `td-shell/tests/test-shell-media.c` (ใหม่, exec จริงผ่าน `TD_TEST_MODULE_DIR`):
  - 115 (vol-up, step 5) → level 55, osd volume/55
  - 114 (vol-down, step 5) → level 45
  - 113 (mute) → muted 1
  - 225 (brightness-up, step 5) → target brightness, osd brightness/75
  - 0 (ไม่ใช่ media key) → exit ไม่เป็น 0 + "failed"
- `td-shell` tests: **5 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: media key 115 action=volume-up target=volume audio-level=55 muted=0 osd=volume/55 visible=1
td-shell: media key 114 action=volume-down target=volume audio-level=45 muted=0 osd=volume/45 visible=1
td-shell: media key 113 action=volume-mute target=volume audio-level=50 muted=1 osd=volume/50 visible=1
td-shell: media key 225 action=brightness-up target=brightness audio-level=-1 muted=0 osd=brightness/75 visible=1
td-shell: media key 0 failed (-1)
```

- รัน `td-shell` tests 5 ครั้ง: 5 PASS ทุกครั้ง
- ไม่มีการเขียนฮาร์ดแวร์ (ไม่ส่ง `--ctl`)
- `make verify`: exit 0, 18 modules, **142 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **142/142 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 60 — clipboard history panel ใน td-shell)

Model `td_clipui` (slice 31) มีอยู่และมี unit test แต่ไม่มีโปรแกรมไหนใช้; slice นี้
ต่อมันเข้ากับ `td-shell` เป็นโหมด panel/dump ที่ทดสอบ end-to-end ได้

- `td-shell/src/main.c`:
  - โหมด `--clipboard-dump`: อ่านบรรทัดจาก stdin เป็นข้อความที่คัดลอก (เว้นบรรทัดว่าง)
    → `td_clipui_publish("text/plain", line)` (newest-first, dedupe)
  - พิมพ์ `clipboard count=N`, แต่ละ entry (`clip i pinned=P label=...`)
    ผ่าน `td_clipui_label`, แล้ว select index 0 + `td_clipui_activate`
    → `clip selected=0 paste=...`
- `td-shell/tests/test-shell-clipboard.c` (ใหม่, exec จริง + pipe stdin):
  - `alpha\nbeta\nalpha\n` → count=2, clip 0 = alpha, clip 1 = beta,
    selected=0 paste=alpha (dedupe ย้าย alpha ขึ้นบนสุด)
  - input ว่าง → count=0, selected=-1
- `td-shell` tests: **6 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: clipboard count=2
td-shell: clip 0 pinned=0 label=alpha
td-shell: clip 1 pinned=0 label=beta
td-shell: clip selected=0 paste=alpha
td-shell: clipboard count=0
td-shell: clip selected=-1 paste=
```

- รัน `td-shell` tests 5 ครั้ง: 6 PASS ทุกครั้ง
- ยังไม่มี clipboard UI วาดจริง / ไม่ได้อ่านจาก store ของ compositor (ใช้ stdin เป็นแหล่งข้อมูล)
- `make verify`: exit 0, 18 modules, **143 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **143/143 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 61 — Control Center model ใน td-shell)

Model `td_cc` (Super+A: open/close, quick toggles, sliders, power modal) มี unit
test อยู่แล้วแต่ไม่มีโปรแกรมไหนโฮสต์; slice นี้ต่อมันเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--control-center`
  - `control_center_demo()`: สร้าง cc → พิมพ์ state เริ่มต้น → `td_cc_toggle_open`
    (Super+A) → เปิด wifi/bluetooth/dark-mode, ตั้ง volume=80, brightness=40 →
    `td_cc_open_power` → `td_cc_close`
  - `cc_print()`: บรรทัดเดียวต่อ step: open/page + toggle ทุกตัว + slider ทั้งสอง
- `td-shell/tests/test-shell-cc.c` (ใหม่, exec จริง):
  - initial: open=0 page=main, toggles 0, volume=50 brightness=70
  - open: open=1
  - adjusted: wifi/bluetooth/dark-mode=1, volume=80 brightness=40
  - power: page=power
  - closed: open=0 page=main (toggle คงอยู่)
- `td-shell` tests: **7 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: cc initial    open=0 page=main wifi=0 bluetooth=0 dark-mode=0 do-not-disturb=0 airplane=0 volume=50 brightness=70
td-shell: cc open       open=1 page=main wifi=0 bluetooth=0 dark-mode=0 do-not-disturb=0 airplane=0 volume=50 brightness=70
td-shell: cc adjusted   open=1 page=main wifi=1 bluetooth=1 dark-mode=1 do-not-disturb=0 airplane=0 volume=80 brightness=40
td-shell: cc power      open=1 page=power wifi=1 bluetooth=1 dark-mode=1 do-not-disturb=0 airplane=0 volume=80 brightness=40
td-shell: cc closed     open=0 page=main wifi=1 bluetooth=1 dark-mode=1 do-not-disturb=0 airplane=0 volume=80 brightness=40
```

- รัน `td-shell` tests 5 ครั้ง: 7 PASS ทุกครั้ง
- ยังไม่มีการวาด CC จริง/ไม่ได้ผูก config store (ใช้ default ของ model)
- `make verify`: exit 0, 18 modules, **144 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **144/144 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 62 — calendar model ใน td-shell)

Model `td_calendar` (top-bar month grid) มี unit test แต่ไม่มีโปรแกรมโฮสต์; slice นี้
ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--calendar [--year Y --month M]` (default 1970-01)
  - `calendar_demo()`: `td_calendar_set_month` → พิมพ์หัว
    `calendar <Month> <Year> rows=N` + แถว `Su Mo Tu We Th Fr Sa` + ตาราง
    `td_calendar_rows` แถว ผ่าน `td_calendar_cell` (ช่องว่าง = padding)
- `td-shell/tests/test-shell-calendar.c` (ใหม่, exec จริง):
  - 2026-12 → December 2026 rows=5, มี "27 28 29 30 31"
  - 2024-02 → February 2024, มี 29 (leap)
  - 2023-02 → ไม่มี 29 (non-leap)
  - 2026-13 → exit ไม่เป็น 0 + "bad calendar month"
- `td-shell` tests: **8 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: calendar December 2026 rows=5
Su Mo Tu We Th Fr Sa
       1  2  3  4  5
 6  7  8  9 10 11 12
13 14 15 16 17 18 19
20 21 22 23 24 25 26
27 28 29 30 31
```

- รัน `td-shell` tests 5 ครั้ง: 8 PASS ทุกครั้ง
- ยังไม่มีการวาด popover จริง/ยังไม่ผูกกับนาฬิกา Bangkok สด
- `make verify`: exit 0, 18 modules, **145 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **145/145 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 63 — app-grid search ใน td-shell)

Model ค้นหาแอป (`td_apps` + `td_appgrid` + `td_apps_filter`) มี unit test แต่ไม่มี
โปรแกรมโฮสต์; slice นี้ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--apps-search QUERY [--allowlist FILE]`
  - seed 8 แอป TM* (id/name/exec), เพิ่มผ่าน `td_apps_add`
  - ถ้ามี `--allowlist`: อ่านไฟล์ → `td_appgrid_parse` (`mode = allowlist`, `allow = id`)
  - `td_apps_filter(apps, grid, query, ...)`: substring แบบ case-insensitive บน
    id+name, เรียงตามลำดับการลงทะเบียน
  - พิมพ์ `apps query="..." allow=all|allowlist count=N` + `app <idx> id=.. name=..`
- `td-shell/tests/test-shell-apps.c` (ใหม่, exec จริง + temp allowlist):
  - `tm` → count=8, app 0 tmc … app 7 tmb
  - `TMC` → count=1 (case-insensitive)
  - `zzz` → count=0
  - allowlist {tmc,tmv} + query ว่าง → allow=allowlist count=2 (tmc, tmv)
  - allowlist ผิด (`mode = nope`) → exit ไม่เป็น 0 + "bad allowlist"
- `td-shell` tests: **9 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: apps query="tm" allow=all count=8
td-shell: app 0 id=tmc name=TMC
td-shell: app 1 id=tmf name=TMF
...
td-shell: app 7 id=tmb name=TMB
td-shell: apps query="" allow=allowlist count=2
td-shell: app 0 id=tmc name=TMC
td-shell: app 6 id=tmv name=TMV
```

- รัน `td-shell` tests 5 ครั้ง: 9 PASS ทุกครั้ง
- ยังไม่มีการวาด grid จริง/ไม่ได้อ่าน `.desktop` จากระบบ (seed list คงที่)
- `make verify`: exit 0, 18 modules, **146 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **146/146 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 64 — MPRIS player panel ใน td-shell)

Model MPRIS panel (`td_mpris_player` + `td_mpris_registry`) มี unit test แต่ไม่มี
โปรแกรมโฮสต์; slice นี้ต่อเข้า `td-shell` (ยังเป็น pure model ไม่แตะ D-Bus)

- `td-shell/src/main.c`:
  - โหมด `--mpris-panel`
  - `mpris_panel_demo()`: registry 2 player (`spotify`, `firefox`)
    - spotify: title/album/artist×2, playing, loop=track, shuffle=1, volume=70,
      pos=30 s, length=180 s
    - firefox: title "Video", paused (default volume=100, length=-1)
  - `td_mpris_registry_set_active` สลับ spotify→firefox→spotify
  - pause (pos คงที่) → play + tick 5 s (→35 s) → seek +10 s (→45 s)
  - `mpris_print_player()` พิมพ์ `status/loop/shuffle/volume/pos/length/label`
- `td-shell/tests/test-shell-mpris.c` (ใหม่, exec จริง): ตรวจ players=2,
  label "Artist A, Artist B - Song", firefox defaults, active switch, และ
  pos 30000000 → 35000000 → 45000000
- `td-shell` tests: **10 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: mpris players=2
td-shell: mpris player 0 spotify status=playing loop=track shuffle=1 volume=70 pos=30000000/180000000 label=Artist A, Artist B - Song
td-shell: mpris player 1 firefox status=paused loop=none shuffle=0 volume=100 pos=0/-1 label=Video
td-shell: mpris active=spotify
td-shell: mpris active=firefox
td-shell: mpris active=spotify
td-shell: mpris player 0 spotify status=paused loop=track shuffle=1 volume=70 pos=30000000/180000000 label=Artist A, Artist B - Song
td-shell: mpris player 0 spotify status=playing loop=track shuffle=1 volume=70 pos=35000000/180000000 label=Artist A, Artist B - Song
td-shell: mpris player 0 spotify status=playing loop=track shuffle=1 volume=70 pos=45000000/180000000 label=Artist A, Artist B - Song
```

- รัน `td-shell` tests 5 ครั้ง: 10 PASS ทุกครั้ง
- ยังไม่ผูก D-Bus `org.mpris.MediaPlayer2` จริง/ไม่มี panel UI วาด
- `make verify`: exit 0, 18 modules, **147 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **147/147 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 65 — shell chrome/Overview model ใน td-shell)

Model `td_shellstate` (Super → Overview, top-bar visibility, backdrop blur,
thumbnails) มี unit test แต่ไม่มีโปรแกรมโฮสต์; slice นี้ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--shell-state`
  - `shell_state_demo()`: initial (closed) → `td_shellstate_toggle_overview`
    (Super เปิด) → toggle (ปิด) → `td_shellstate_set_overview(1)`
  - `shellstate_print()`: `overview/topbar/blur/thumbs` ต่อ step
- `td-shell/tests/test-shell-state.c` (ใหม่, exec จริง):
  - initial: overview=0 topbar=0 blur=0 thumbs=0
  - open: overview=1 topbar=1 blur=60 thumbs=0
  - closed: กลับเป็น 0 ทั้งหมด
  - set: overview=1 topbar=1 blur=60
- `td-shell` tests: **11 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: shell initial overview=0 topbar=0 blur=0 thumbs=0
td-shell: shell open    overview=1 topbar=1 blur=60 thumbs=0
td-shell: shell closed  overview=0 topbar=0 blur=0 thumbs=0
td-shell: shell set     overview=1 topbar=1 blur=60 thumbs=0
```

- รัน `td-shell` tests 5 ครั้ง: 11 PASS ทุกครั้ง
- ยังไม่มีการวาด Overview จริง/ยังไม่ผูก scene graph
- `make verify`: exit 0, 18 modules, **148 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **148/148 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 66 — theme resolver ใน td-shell)

Model ธีม (`td_theme_default` + `td_theme_control`) มี unit test แต่ไม่มีโปรแกรม
โฮสต์; slice นี้ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--theme`
  - `theme_demo()`: `td_theme_default()` → พิมพ์ `flat/radius/border/shadows/
    animations` + token ที่สำคัญ (panel/menu/accent/text/muted/error/on-accent)
  - `theme_print_control()`: resolve สีผ่าน `td_theme_control` สำหรับ
    button normal/hover/selected, toggle selected, power-row normal
- `td-shell/tests/test-shell-theme.c` (ใหม่, exec จริง): ตรวจ flat=1 radius=0,
  token สีตรง spec (0xRRGGBBAA), และ control ที่ selected/power-row ใช้ accent
  + on-accent (000000ff)
- `td-shell` tests: **12 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: theme flat=1 radius=0 border=1 shadows=0 animations=0
td-shell: theme token panel=101010ff
td-shell: theme token accent=ff8a1eff
td-shell: theme token on-accent=000000ff
td-shell: theme control button normal fill=171717ff border=2c2c32ff text=f1f1f4ff
td-shell: theme control button selected fill=ff8a1eff border=ff8a1eff text=000000ff
td-shell: theme control power-row normal fill=ff8a1eff border=ff8a1eff text=000000ff
```

- รัน `td-shell` tests 5 ครั้ง: 12 PASS ทุกครั้ง
- ยังไม่มีการวาดด้วยสีเหล่านี้จริง (เป็น resolver/dump เท่านั้น)
- `make verify`: exit 0, 18 modules, **149 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **149/149 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 67 — wallpaper registry ใน td-shell)

Model wallpaper (`td_wallpapers` + pick/assign/decode-limit) มี unit test แต่ไม่มี
โปรแกรมโฮสต์; slice นี้ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--wallpapers`
  - `wallpapers_demo()`: parse JSON ฝังตัว 3 รายการ (stills desktop/dark still,
    lock-anim lock/dark animated 1280×720, desk-light desktop/light still)
  - พิมพ์ entry ทั้งหมด; `td_wallpapers_pick(desktop,dark)` → 0;
    `td_wallpapers_assign(0, 2)`; `td_wallpapers_for_monitor` ของ monitor 0 → 2,
    monitor 1 → 0
  - `td_wallpapers_add` animated 1920×1080 → `TD_ERR_INVALID` (เกิน limit)
  - `td_wallpaper_within_decode_limit`: animated 1280×720=1, 1280×721=0,
    still 3840×2160=1
- `td-shell/tests/test-shell-wallpapers.c` (ใหม่, exec จริง): ตรวจ count=3,
  entry/mode/scheme/kind/size, pick/assign/for-monitor, add=rc -1, limits
- `td-shell` tests: **13 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: wp count=3
td-shell: wp 0 name=stills path=/w/stills.png mode=desktop scheme=dark kind=still 1920x1080
td-shell: wp pick desktop/dark -> 0
td-shell: wp assign monitor 0 -> index 2 rc=0
td-shell: wp for-monitor 0 desktop/dark -> 2
td-shell: wp for-monitor 1 desktop/dark -> 0
td-shell: wp add animated 1920x1080 rc=-1
td-shell: wp limit animated 1280x720 -> 1
td-shell: wp limit animated 1280x721 -> 0
td-shell: wp limit still 3840x2160 -> 1
```

- รัน `td-shell` tests 5 ครั้ง: 13 PASS ทุกครั้ง
- ยังไม่ decode/แสดงภาพจริง (model/dump เท่านั้น)
- `make verify`: exit 0, 18 modules, **150 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **150/150 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 68 — workspace transition ใน td-shell)

Model transition (`td_transition_*`) มี unit test แต่ไม่มีโปรแกรมโฮสต์; slice นี้
ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--transition`
  - `transition_demo()`: slide-left 200 ms (now=0) sample ที่ t=0/50/100/200 ms,
    แล้ว fade 200 ms (now=1 s) ที่ t=1100/1200 ms, แล้ว start slide-right + stop
  - `trans_sample()`: `td_transition_progress` (permille + animating),
    `td_transition_slide_offsets(width=1920)`, `td_transition_fade_alphas`
- `td-shell/tests/test-shell-transition.c` (ใหม่, exec จริง): ตรวจ permille
  0/250/500/1000, slide x_out/x_in (−480/1440 ฯลฯ), fade a_out/a_in
  (255/0 → 127/127 → 0/255), after-finish kind=0, stop clears
- `td-shell` tests: **14 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: transition start kind=2 dur=200000000 active=1
td-shell: transition t=0 kind=2 anim=1 permille=0 x_out=0 x_in=1920 a_out=255 a_in=0
td-shell: transition t=50000000 kind=2 anim=1 permille=250 x_out=-480 x_in=1440 a_out=191 a_in=63
td-shell: transition t=100000000 kind=2 anim=1 permille=500 x_out=-960 x_in=960 a_out=127 a_in=127
td-shell: transition t=200000000 kind=2 anim=0 permille=1000 x_out=-1920 x_in=0 a_out=0 a_in=255
td-shell: transition after-finish kind=0 active=0
td-shell: transition t=1100000000 kind=1 anim=1 permille=500 x_out=0 x_in=0 a_out=127 a_in=127
td-shell: transition t=1200000000 kind=1 anim=0 permille=1000 x_out=0 x_in=0 a_out=0 a_in=255
td-shell: transition before-stop kind=3 active=1
td-shell: transition after-stop kind=0 active=0
```

- รัน `td-shell` tests 5 ครั้ง: 14 PASS ทุกครั้ง
- ยังไม่มีการวาดจริง/ยังไม่ผูก frame clock ของ compositor
- `make verify`: exit 0, 18 modules, **151 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **151/151 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 69 — decoration + app-grid layout ใน td-shell)

Model `td_decor_*` (client-side decoration geometry) และ `td_grid_*` (app-grid
layout + hit-test) มี unit test แต่ไม่มีโปรแกรมโฮสต์; slice นี้ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--decor` (`decor_demo()`): `td_decor_default_style()` (border=1
    title=28 button=20) + validity; `td_decor_content_rect`/`frame_rect`
    round-trip บน frame {100,50,800,600} → content {101,78,798,571};
    `td_decor_button_rect` close/maximize/minimize (879/859/839, y=54);
    `td_decor_hit` title/content/close/border/none; frame แคบเกิน → `-4`;
    button สูงกว่า title → `-1`
  - โหมด `--grid` (`grid_demo()`): area 1000×700, cell 100×120, gap 20, count 12
    → columns=8 rows=2; cell 0/1/5/8 rects; `td_grid_hit` ในเซลล์/ใน gap/นอก
    area; area แคบกว่า cell → columns=1
- `td-shell/tests/test-shell-decor.c`, `test-shell-grid.c` (ใหม่, exec จริง)
- `td-shell` tests: **16 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: decor default border=1 title=28 button=20 valid=1
td-shell: decor content x=101 y=78 w=798 h=571
td-shell: decor frame x=100 y=50 w=800 h=600
td-shell: decor button close x=879 y=54 w=20 h=20
td-shell: decor button maximize x=859 y=54 w=20 h=20
td-shell: decor button minimize x=839 y=54 w=20 h=20
td-shell: decor hit 110,60 -> title
td-shell: decor hit 110,100 -> content
td-shell: decor hit 889,64 -> close
td-shell: decor hit 100,640 -> border
td-shell: decor hit 0,0 -> none
td-shell: decor narrow buttons rc=-4
td-shell: decor invalid button-in-title rc=-1
td-shell: grid count=12 columns=8 rows=2
td-shell: grid cell 0 x=30 y=220 w=100 h=120
td-shell: grid cell 1 x=150 y=220 w=100 h=120
td-shell: grid cell 5 x=630 y=220 w=100 h=120
td-shell: grid cell 8 x=30 y=360 w=100 h=120
td-shell: grid hit 35,225 -> 0
td-shell: grid hit 150,220 -> 1
td-shell: grid hit 130,260 -> -1
td-shell: grid hit 10,10 -> -1
td-shell: grid narrow columns=1
```

- รัน `td-shell` tests 5 ครั้ง: 16 PASS ทุกครั้ง
- ยังไม่มีการวาด decoration/grid จริง/ไม่ผูก WM จริง
- `make verify`: exit 0, 18 modules, **153 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **153/153 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 70 — frame-pacing clock ใน td-shell)

Model frame clock (`td_frame_clock_*`) มี unit test แต่ไม่มีโปรแกรมโฮสต์; slice นี้
ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--frame-clock`
  - `frame_clock_demo()`: `td_frame_clock_interval_from_hz(60)` = 16666666;
    `start(0)` → deadline 16666666; `should_draw(0,damage=1)` → 0 (เร็วไป);
    `should_draw(16666666,damage=1)` → 1; `present(16666666)` → deadline
    33333332 presented=1; `should_draw(33333332,damage=0)` → 0 พร้อม skip 1
    deadline → 49999998; หลัง stall `should_draw(133333328,damage=1)` → 1 และ
    `present(133333328)` re-base deadline → 149999994 (ไม่มี catch-up burst)
- `td-shell/tests/test-shell-frame.c` (ใหม่, exec จริง)
- `td-shell` tests: **17 PASS**

หมายเหตุ: เมื่อ print จะเก็บ return ของ `should_draw` ลงตัวแปรก่อน เนื่องจากลำดับ
การ evaluate argument ของ `printf` ไม่กำหนด (เดิมพิมพ์ค่า pre-call)

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: frame interval hz60=16666666
td-shell: frame start deadline=16666666
td-shell: frame draw t=0 damage=1 -> 0
td-shell: frame draw t=16666666 damage=1 -> 1
td-shell: frame present t=16666666 deadline=33333332 presented=1
td-shell: frame draw t=33333332 damage=0 -> 0 skipped=1 deadline=49999998
td-shell: frame draw t=133333328 damage=1 -> 1
td-shell: frame present t=133333328 deadline=149999994 presented=2
td-shell: frame totals presented=2 skipped=1
```

- รัน `td-shell` tests 5 ครั้ง: 17 PASS ทุกครั้ง
- ยังไม่ผูก vblank จริง/ยังไม่เชื่อม damage ของ scene จริง
- `make verify`: exit 0, 18 modules, **154 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **154/154 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 71 — control widgets ใน td-shell)

Model button/toggle/slider/list (`td-widgets.c`) มี unit test แต่ไม่มีโปรแกรมโฮสต์;
slice นี้ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--controls`
  - button: normal(0) → hover(1) → press(2) → release-inside activated=1 state=1;
    release-outside activated=0 state=0; set_enabled(0) → disabled(3) enabled=0
  - toggle: hit ครึ่งเปิด (hit-edge=0), click สลับ on 1→0, click นอกเป็น no-op
  - slider: `set_value(200)` clamp → 100; `value_at 0/100/200` → 0/50/100;
    `set_from_x(150)` → 75; `thumb_rect` x=141 w=12 (travel = w−12)
  - list: rows=10 row_h=30 visible=3; row0 {0,0,300,30}; row3 {0,90,300,10}
    (clip); row4 → `-4`
- `td-shell/tests/test-shell-controls.c` (ใหม่, exec จริง)
- `td-shell` tests: **18 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: controls button normal state=0 enabled=1
td-shell: controls button hover state=1
td-shell: controls button press state=2
td-shell: controls button release inside activated=1 state=1
td-shell: controls button release outside activated=0 state=0
td-shell: controls button disabled state=3 enabled=0
td-shell: controls toggle on=0 hit-inside=1 hit-edge=0
td-shell: controls toggle click1 on=1
td-shell: controls toggle click2 on=0
td-shell: controls toggle click-outside on=0
td-shell: controls slider clamp200 -> 100
td-shell: controls slider value=40
td-shell: controls slider value_at 0/100/200 -> 0/50/100
td-shell: controls slider set_from_x 150 -> 75
td-shell: controls slider thumb x=141 w=12
td-shell: controls slider hit 10,10 -> 1
td-shell: controls list rows=10 row_h=30 visible=3
td-shell: controls list row0 x=0 y=0 w=300 h=30
td-shell: controls list row3 x=0 y=90 w=300 h=10
td-shell: controls list row4 -> -4
```

- รัน `td-shell` tests 5 ครั้ง: 18 PASS ทุกครั้ง
- ยังไม่มีการวาด widget จริง/ยังไม่ผูก pointer/input event จริง
- `make verify`: exit 0, 18 modules, **155 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **155/155 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 72 — monitor-layout model ใน td-shell)

Model `td_monitor_*` มี unit test แต่ไม่มีโปรแกรมโฮสต์; slice นี้ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--monitors`
  - `monitors_demo()`: add 2 จอ (id1 1920×1080 @0,0 scale1; id2 2560×1440
    @1920,0 scale1) → count=2; `get0`/`get1`/`find2`; `find99` → `-4`
  - `td_monitor_at`: (100,100) → id1, (2000,100) → id2, (5000,5000) → `-4`
  - `td_monitor_to_local`: id1 (100,200) → 100,200; id2 (2000,300) → 80,300
  - re-add id1 (1280×720 scale2) → count ยัง 2 (update in place), `get0` แสดงค่าใหม่
  - remove id1 → count=1; remove ซ้ำ → `-4`; add scale=0 → `-1`
- `td-shell/tests/test-shell-monitors.c` (ใหม่, exec จริง)
- `td-shell` tests: **19 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: monitors count=2
td-shell: monitors get0 id=1 x=0 y=0 w=1920 h=1080 scale=1
td-shell: monitors get1 id=2 x=1920 y=0 w=2560 h=1440 scale=1
td-shell: monitors find2 id=2 x=1920 y=0 w=2560 h=1440 scale=1
td-shell: monitors find99 -> -4
td-shell: monitors at 100,100 -> id=1
td-shell: monitors at 2000,100 -> id=2
td-shell: monitors at 5000,5000 -> -4
td-shell: monitors to_local id=1 100,200 -> 100,200
td-shell: monitors to_local id=2 2000,300 -> 80,300
td-shell: monitors re-add count=2
td-shell: monitors get0 id=1 x=0 y=0 w=1280 h=720 scale=2
td-shell: monitors remove1 count=1
td-shell: monitors remove1-again -> -4
td-shell: monitors add bad-scale -> -1
```

- รัน `td-shell` tests 5 ครั้ง: 19 PASS ทุกครั้ง
- ยังไม่ผูก DRM hotplug จริง/ยังไม่เรียง output จริง
- `make verify`: exit 0, 18 modules, **156 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **156/156 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 73 — text entry + Super-tap ใน td-shell)

Model `td_entry_*` (single-line text entry, UTF-8-safe) และ `td_super_tap_*` มี
unit test แต่ไม่มีโปรแกรมโฮสต์; slice นี้ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--entry`
  - `entry_demo()`: rect/focus; insert "abc" (bytes=3 cps=3 caret=3);
    set_caret(1) + insert "é" (2 bytes) → bytes=5 cps=4 caret=3; backspace
    ลบ é ทั้งตัว → "abc" caret=1; delete 'b' → "ac"; move+1 caret=2;
    password → display "**"; plain → "ac"; clear; hit 20,20=1 / 0,0=0
  - Super-tap: press/release ปกติ → tap=1 active=0; press + other + release →
    tap=0 (cancelled)
- `td-shell/tests/test-shell-entry.c` (ใหม่, exec จริง)
- `td-shell` tests: **20 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: entry insert text=abc bytes=3 cps=3 caret=3
td-shell: entry insert-mb bytes=5 cps=4 caret=3
td-shell: entry backspace text=abc bytes=3 cps=3 caret=1
td-shell: entry delete text=ac bytes=2 cps=2 caret=1
td-shell: entry move+1 caret=2
td-shell: entry password display=** is_password=1
td-shell: entry plain display=ac is_password=0
td-shell: entry clear text= bytes=0 cps=0 caret=0
td-shell: entry hit 20,20 -> 1
td-shell: entry hit 0,0 -> 0
td-shell: supertap clean tap=1 active=0
td-shell: supertap cancelled tap=0
```

- รัน `td-shell` tests 5 ครั้ง: 20 PASS ทุกครั้ง
- ยังไม่ผูก keyboard/IME จริง/ยังไม่วาด caret
- `make verify`: exit 0, 18 modules, **157 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **157/157 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 74 — screenshot UI state ใน td-shell)

Model `td_screenshot_*` มี unit test แต่ไม่มีโปรแกรมโฮสต์; slice นี้ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--screenshot`
  - `screenshot_demo()`: full (mode=0, rect เต็มจอ) + drag ถูกเพิกเฉย + confirm
    → active=0; region (mode=1): drag 100,200,500,600 → rect 100,200,400,400,
    reversed ได้ผลเดียวกัน, drag −50..3000 clamp → เต็มจอ; empty (w/h=0) confirm
    → `-1` active ยัง 1; cancel → active=0
  - `td_screenshot_default_name(0)` → "Screenshot from 1970-01-01
    07-00-00.png" (Bangkok UTC+7)
- `td-shell/tests/test-shell-screenshot.c` (ใหม่, exec จริง)
- `td-shell` tests: **21 PASS**

หมายเหตุ: เก็บ return ของ confirm/cancel ลงตัวแปรก่อน print (เหมือน frame clock)
เพราะลำดับ evaluate argument ของ `printf` ไม่กำหนด

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: screenshot begin full active=1 mode=0 rect=0,0,1920,1080
td-shell: screenshot drag-in-full rect=0,0,1920,1080
td-shell: screenshot confirm rc=0 active=0
td-shell: screenshot begin region active=1 mode=1 rect=0,0,1920,1080
td-shell: screenshot drag 100,200,500,600 rect=100,200,400,400
td-shell: screenshot drag-rev rect=100,200,400,400
td-shell: screenshot drag-clamp rect=0,0,1920,1080
td-shell: screenshot empty confirm rc=-1 active=1
td-shell: screenshot cancel rc=0 active=0
td-shell: screenshot name=Screenshot from 1970-01-01 07-00-00.png
```

- รัน `td-shell` tests 5 ครั้ง: 21 PASS ทุกครั้ง
- ยังไม่ capture ภาพจริง/ไม่ผูก pointer drag จริง
- `make verify`: exit 0, 18 modules, **158 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **158/158 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 75 — keymap ใน td-shell)

Model `td_keymap_*` (`td-keymap.c`) มี unit test แต่ไม่มีโปรแกรมโฮสต์; slice นี้ต่อ
เข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--keymap`
  - `td_keymap_default()` → count=6; lookup super+a=control-center, super+c=
    launch-tmc, super+l=lock, print=screenshot, super+pgup=workspace-prev,
    super+pgdn=workspace-next; super+b → none
  - `td_keymap_parse` จาก config:
    - `super+a = control-center`
    - `ctrl+alt+t = launch-tmc` (evdev t=20)
    - `print = screenshot`
    → count=3, remap super+c → none
  - malformed "bogus line" (ไม่มี '=') → `-1` (map เดิมไม่ถูกแตะ)
- `td-shell/tests/test-shell-keymap.c` (ใหม่, exec จริง)
- `td-shell` tests: **22 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: keymap default count=6
td-shell: keymap default super+a -> control-center
td-shell: keymap default super+c -> launch-tmc
td-shell: keymap default super+l -> lock
td-shell: keymap default print -> screenshot
td-shell: keymap default super+pgup -> workspace-prev
td-shell: keymap default super+pgdn -> workspace-next
td-shell: keymap default super+b -> none
td-shell: keymap custom count=3
td-shell: keymap custom super+a -> control-center
td-shell: keymap custom ctrl+alt+t -> launch-tmc
td-shell: keymap custom print -> screenshot
td-shell: keymap custom super+c -> none
td-shell: keymap bad rc=-1
```

- รัน `td-shell` tests 5 ครั้ง: 22 PASS ทุกครั้ง
- ยังไม่ผูก keyboard จริง/ยังไม่ dispatch action เข้า shell
- `make verify`: exit 0, 18 modules, **159 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **159/159 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 76 — workspace-set ใน td-shell)

Model `td_workspace_set` (`td-workspace.c`) มี unit test แต่ไม่มีโปรแกรมโฮสต์;
slice นี้ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--workspace`
  - `workspace_demo()`: scene + set 2 workspace (ws0 active); assign a,b→ws0,
    c→ws1 → ws0=2 ws1=1; `of` a=0 b=0 c=1; a visible=1, c visible=0
  - `td_workspace_switch(1)` → active=1; a visible=0, c visible=1
  - re-assign a→ws1 → ws0=1 ws1=2, `of` a=1
  - `td_workspace_unassign(a)` → 0; ซ้ำ → `-4` (NOTFOUND)
  - switch กลับ index active → 0 (no-op); switch 9 → `-1` (INVALID)
- `td-shell/tests/test-shell-workspace.c` (ใหม่, exec จริง)
- `td-shell` tests: **23 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: workspace count=2 active=0
td-shell: workspace ws0=2 ws1=1
td-shell: workspace of a=0 b=0 c=1
td-shell: workspace a(before) visible=1
td-shell: workspace c(before) visible=0
td-shell: workspace switch1 active=1
td-shell: workspace a(after) visible=0
td-shell: workspace c(after) visible=1
td-shell: workspace ws0=1 ws1=2
td-shell: workspace of a=1
td-shell: workspace unassign a=0
td-shell: workspace unassign a-again=-4
td-shell: workspace switch1-again=0
td-shell: workspace switch9=-1
```

- รัน `td-shell` tests 5 ครั้ง: 23 PASS ทุกครั้ง
- ยังไม่ผูก real damage tracking/ยังไม่ render จริง
- `make verify`: exit 0, 18 modules, **160 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **160/160 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 77 — keyboard-grab ใน td-shell)

Model `td_keygrab` (`td-keygrab.c`) มี unit test แต่ไม่มีโปรแกรมโฮสต์; slice นี้ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--keygrab`
  - `keygrab_demo()`: scene + node win/menu; ก่อน begin: active=0, owner NULL,
    serial=0, route(win) → win
  - `td_keygrab_begin(menu, 5)` → rc=0 active=1 serial=5 owner=menu; route(win) →
    menu
  - `td_keygrab_end(4)` serial เก่า → `-1`, grab ยัง active
  - `td_keygrab_end(5)` → 0 active=0 owner NULL; end ซ้ำ → `-4` (NOTFOUND)
  - route(win) → win (fallback ไป focus)
- `td-shell/tests/test-shell-keygrab.c` (ใหม่, exec จริง)
- `td-shell` tests: **24 PASS**

หมายเหตุ: เก็บ return ของ begin/end ลงตัวแปรก่อน print (evaluation order ของ
`printf` ไม่กำหนด) แล้ว print `route==owner`/`route==focus` แทน pointer ดิบเพื่อ
ให้ผลคงที่

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: keygrab begin active=0 owner-null=1 serial=0
td-shell: keygrab route-before-focused=1
td-shell: keygrab begin rc=0 active=1 serial=5 owner-is-menu=1
td-shell: keygrab route-during-owner=1
td-shell: keygrab end-stale rc=-1 active=1
td-shell: keygrab end rc=0 active=0 owner-null=1
td-shell: keygrab end-again rc=-4
td-shell: keygrab route-after-focused=1
```

- รัน `td-shell` tests 5 ครั้ง: 24 PASS ทุกครั้ง
- ยังไม่ผูก Wayland keyboard grab จริง/ยังไม่ route event จริง
- `make verify`: exit 0, 18 modules, **161 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **161/161 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 78 — cursor + theme + auto-hide ใน td-shell)

Model `td_cursor` / `td_cursor_theme` (`td-cursor.c`) มี unit test แต่ไม่มีโปรแกรมโฮสต์; slice นี้ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--cursor`
  - สร้าง texture 2×2 ARGB8888 จริง (`td_texture_create_shm`) 2 อัน; theme ลงทะเบียน pointer (hotspot 1,1) + text (0,0) → count=2
  - cursor ใหม่: visible=1, shape=default, texture NULL, `rect` → `-4`
  - `lookup pointer` → rc=0 tex ไม่ NULL hx=1 hy=1; `lookup grab` → `-4`
  - `set_shape(pointer)` + `apply_theme` → rc=0, texture เป็น pointer; pos 100,200 → rect 99,199,2,2
  - `set_shape(grab)` + `apply_theme` → `-4` (ไม่มี glyph)
  - `shape_name(pointer)`="pointer"; `shape_valid(COUNT)`=`-1`
  - auto-hide: delay=1000; `activity(0)` visible=1; `tick(500)` visible=1; `tick(1000)` → hidden=1 visible=0; `activity(2000)` visible=1; `set_hide_delay(0)` visible=1 delay=0
- `td-shell/tests/test-shell-cursor.c` (ใหม่, exec จริง)
- `td-shell` tests: **25 PASS**

หมายเหตุ: เก็บ return ของ `apply_theme`/`tick` ลงตัวแปรก่อน print (evaluation order ของ `printf` ไม่กำหนด)

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: cursor fresh visible=1 shape=default texture-null=1
td-shell: cursor rect-no-texture=-4
td-shell: cursor theme set-pointer=0 set-text=0 count=2
td-shell: cursor lookup pointer rc=0 tex-nonnull=1 hx=1 hy=1
td-shell: cursor lookup grab rc=-4
td-shell: cursor apply pointer rc=0 tex-is-pointer=1
td-shell: cursor rect rc=0 pos=100,200 rect=99,199,2,2
td-shell: cursor apply grab rc=-4
td-shell: cursor shape-name pointer=pointer valid(count)=-1
td-shell: cursor hide-delay=1000
td-shell: cursor activity visible=1
td-shell: cursor tick500 visible=1
td-shell: cursor tick1000 hidden=1 visible=0
td-shell: cursor activity2 visible=1
td-shell: cursor hide-off visible=1 delay=0
```

- รัน `td-shell` tests 5 ครั้ง: 25 PASS ทุกครั้ง
- ยังไม่ decode cursor theme จริง/ยังไม่วาด cursor
- `make verify`: exit 0, 18 modules, **162 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **162/162 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 79 — window-management policy ใน td-shell)

Model `td_wm` (`td-wm.c`) มี unit test แต่ไม่มีโปรแกรมโฮสต์; slice นี้ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--wm`
  - `wm_demo()`: scene + node a,b,c (geometry 100,100,800,600 / 300,300,600,400 / 200,200,700,500)
  - default work-area 0,0,1920,1080 gap=0; manage a,b,c + manage a ซ้ำ (idempotent) → count=3
  - focus a,b,c → focused=c; `focus_next` วน MRU [c,b,a]→b แล้ว→a
  - gap=10 + reserve-top=32 → inner 10,42,1900,1028
  - `maximize(c)` → snap=MAX(4) is-max=1, geom 10,42,1900,1028
  - `snap_to(LEFT)` → 10,42,950,1028; `snap_to(RIGHT)` → 960,42,950,1028;
    `restore(c)` → 200,200,700,500 snap=0 is-max=0
  - `minimize(b)` → is-min=1 stack=2, b visible=0; `restore(b)` → is-min=0
    stack=3 focused-b=1
  - `move(a,5000,5000)` → clamp 1110,470,800,600; `resize(a,5000,5000)` →
    10,42,1900,1028
  - `unmanage(a)` → 0; ซ้ำ → `-4` count=2
  - `tile(2)` → placed=2; b 10,42,950,1028; c 960,42,950,1028
- `td-shell/tests/test-shell-wm.c` (ใหม่, exec จริง)
- `td-shell` tests: **26 PASS**

หมายเหตุ: เก็บ return ของ manage/focus_next/maximize/minimize/move/resize ลงตัวแปร
ก่อน print (evaluation order ของ `printf` ไม่กำหนด)

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: wm work-area=0,0,1920,1080 gap=0
td-shell: wm manage a=0 b=0 c=0 again=0 count=3
td-shell: wm focused-c=1
td-shell: wm focus-next1=b 1 stack=3
td-shell: wm focus-next2=a 1
td-shell: wm gap=10 reserve-top=32
td-shell: wm maximize rc=0 snap=4 is-max=1
td-shell: wm max(c) geom=10,42,1900,1028 visible=1
td-shell: wm snap-left(c) geom=10,42,950,1028 visible=1
td-shell: wm snap-right(c) geom=960,42,950,1028 visible=1
td-shell: wm restore(c) geom=200,200,700,500 visible=1
td-shell: wm restore snap=0 is-max=0
td-shell: wm minimize rc=0 is-min=1 stack=2
td-shell: wm min(b) geom=300,300,600,400 visible=0
td-shell: wm unminimize is-min=0 stack=3 focused-b=1
td-shell: wm move-clamp rc=0
td-shell: wm move(a) geom=1110,470,800,600 visible=1
td-shell: wm resize-clamp rc=0
td-shell: wm resize(a) geom=10,42,1900,1028 visible=1
td-shell: wm unmanage a=0 again=-4 count=2
td-shell: wm tile rc=0 placed=2
td-shell: wm tile(b) geom=10,42,950,1028 visible=1
td-shell: wm tile(c) geom=960,42,950,1028 visible=1
```

- รัน `td-shell` tests 5 ครั้ง: 26 PASS ทุกครั้ง
- ยังไม่ผูก input/drag จริง/ยังไม่วาด window
- `make verify`: exit 0, 18 modules, **163 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **163/163 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 80 — alt-tab switcher ใน td-shell)

Model `td_switcher` (`td-switcher.c`) มี unit test แต่ไม่มีโปรแกรมโฮสต์; slice นี้ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--switcher`
  - WM + node a,b,c; focus a,b,c → MRU [c,b,a]
  - ก่อน begin: active=0 count=0 selection=-1 selected NULL
  - `begin` → rc=0 active=1 count=3 selection=1 selected=b (เริ่มที่ตัวก่อนหน้า)
  - `next` → 2; `next` วน → 0; `prev` → 2
  - `at(0)=c at(1)=b at(2)=a`
  - `commit` → คืน a (selection 2) active=0 count=0, WM focus = a
  - begin รอบใหม่ → selection=1; `prev` → 0; `cancel` → active=0 focus ยัง a
  - empty WM: `begin` → `-4` active=0
- `td-shell/tests/test-shell-switcher.c` (ใหม่, exec จริง)
- `td-shell` tests: **27 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: switcher before active=0 count=0 selection=-1 selected-null=1
td-shell: switcher begin rc=0 active=1 count=3 selection=1 selected-b=1
td-shell: switcher next selection=2
td-shell: switcher next-wrap selection=0
td-shell: switcher prev selection=2
td-shell: switcher at0=c 1 at1=b 1 at2=a 1
td-shell: switcher commit returns-a 1 active=0 count=0 wm-focused-a=1
td-shell: switcher begin2 active=1 selection=1
td-shell: switcher prev2 selection=0
td-shell: switcher cancel active=0 wm-focused-a=1
td-shell: switcher empty-begin rc=-4 active=0
```

- รัน `td-shell` tests 5 ครั้ง: 27 PASS ทุกครั้ง
- ยังไม่ผูก key/ปุ่มจริง/ยังไม่วาด switcher overlay
- `make verify`: exit 0, 18 modules, **164 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **164/164 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 81 — pointer grab ใน td-shell)

Model `td_grab` (`td-grab.c`) มี unit test แต่ไม่มีโปรแกรมโฮสต์; slice นี้ต่อเข้า `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--grab`
  - WM + node w (100,100,800,600) ที่ manage แล้ว; ก่อน begin: active=0 kind=0 node NULL
  - `begin(w, MOVE, 200,200)` → rc=0 active=1 kind=1 (MOVE) node=w
  - `motion(300,250)` (Δ100,50) → geom 200,150,800,600
  - `motion(400,350)` (Δ200,150 จากจุดกด) → geom 300,250,800,600
  - `end` → active=0 node NULL; `motion` หลัง end → `-1`
  - `begin(w, RESIZE, 200,200)` → kind=2; `motion(400,300)` (Δ200,100) →
    geom 300,250,1000,700 (clamp กับ work area 1920×1080)
  - begin บน node ที่ไม่ manage → `-4`; kind ผิด (99) → `-1`
- `td-shell/tests/test-shell-grab.c` (ใหม่, exec จริง)
- `td-shell` tests: **28 PASS**

หมายเหตุ: เก็บ return ของ begin/motion/end ลงตัวแปรก่อน print (evaluation order
ของ `printf` ไม่กำหนด)

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: grab before active=0 kind=0 node-null=1
td-shell: grab begin-move rc=0 active=1 kind=1 node-w=1
td-shell: grab motion1 rc=0
td-shell: grab motion1 geom=200,150,800,600
td-shell: grab motion2 rc=0
td-shell: grab motion2 geom=300,250,800,600
td-shell: grab end rc=0 active=0 node-null=1
td-shell: grab motion-after-end rc=-1
td-shell: grab begin-resize rc=0 active=1 kind=2
td-shell: grab resize-motion rc=0
td-shell: grab resize geom=300,250,1000,700
td-shell: grab unmanaged-begin rc=-4
td-shell: grab bad-kind rc=-1
```

- รัน `td-shell` tests 5 ครั้ง: 28 PASS ทุกครั้ง
- ยังไม่ผูก pointer/Wayland grab จริง/ยังไม่ลากจริง
- `make verify`: exit 0, 18 modules, **165 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **165/165 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 82 — OSD model ใน td-shell)

Model `td_osd` (`td-osd.c`) ถูกใช้บางส่วนใน `--media-key` แต่ยังไม่มีโหมดเฉพาะ; slice นี้เพิ่ม `--osd`

- `td-shell/src/main.c`:
  - โหมด `--osd`
  - `osd_demo()`: ค่าเริ่มต้น hidden, kind=volume, level=50, vol=50 bright=70,
    delay=2e9, kind_name(volume)="volume"
  - `show(brightness, 80, 1000)` → rc=0 visible=1 kind=brightness level=80
  - `tick(2000000999)` → ยัง visible=1; `tick(2000001000)` → visible=0 (ครบ 2s)
  - `step(volume, +10, ...)` → 60 visible=1; `step(volume, -100)` → 0 (clamp);
    `step(volume, +500)` → 100 (clamp)
  - `hide` → rc=0 visible=0; ระดับต่อ kind ยังอยู่ vol=100 bright=80
  - `set_delay(0)` + `show(volume,80,5000)` + `tick(5000)` → visible=0 (delay 0)
  - `kind_name(brightness)`="brightness"; `kind_name(COUNT)`=NULL;
    `level_of(COUNT)`=`-1`
- `td-shell/tests/test-shell-osd.c` (ใหม่, exec จริง)
- `td-shell` tests: **29 PASS**

หมายเหตุ: เก็บ return ของ show/step/tick/hide ลงตัวแปรก่อน print (evaluation order
ของ `printf` ไม่กำหนด)

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: osd before visible=0 kind=volume level=50 vol=50 bright=70 delay=2000000000 name-volume=volume
td-shell: osd show-brightness rc=0 visible=1 kind=brightness level=80
td-shell: osd tick-before visible=1
td-shell: osd tick-after visible=0
td-shell: osd step+10 level=60 visible=1
td-shell: osd step-clamp-low level=0
td-shell: osd step-clamp-high level=100
td-shell: osd hide rc=0 visible=0
td-shell: osd levels vol=100 bright=80
td-shell: osd delay0-tick visible=0
td-shell: osd kind-name brightness=brightness bad-null=1
td-shell: osd level-of-bad=-1
```

- รัน `td-shell` tests 5 ครั้ง: 29 PASS ทุกครั้ง
- ยังไม่วาด OSD จริง/ยังไม่ผูกกับ mixer จริงในโหมดนี้
- `make verify`: exit 0, 18 modules, **166 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **166/166 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 83 — MPRIS player model + registry ใน td-shell)

Model `td_mpris_player`/`td_mpris_registry` (`td-mpris.c`) มี unit test และถูกใช้ใน
`--mpris-panel` แต่ยังไม่มีโหมดที่ไล่ capability gates/clamps ตรงๆ; slice นี้เพิ่ม `--mpris`

- `td-shell/src/main.c`:
  - โหมด `--mpris` (`mpris_demo()`)
  - defaults: name='' status=stopped loop=none shuffle=0 volume=100 length=-1 position=0
  - player ที่ยังไม่ตั้งชื่อ: `play` → `-4` (NOTFOUND)
  - player ว่าง: `label` เขียน 0 ไบต์ → ""
  - metadata: name=org.mpris.MediaPlayer2.vlc title=Song album=Album; add Artist1,
    Artist2, Artist1 ซ้ำ (ถูก ignore) → artists=2, label="Artist1, Artist2 - Song",
    `artist(2)=NULL`
  - parse: `PLAYING`→val 2, `Track`→val 1 (case-insensitive), `bogus`→`-1`;
    `status_name(99)`/`loop_name(99)`=NULL
  - playback: length=1e6 pos=0; `play`→playing; `tick(400000)`→pos 400000;
    `pause`+`tick` → pos คงที่; `play`+`tick(700000)` → pos=1000000 status=stopped (EOT)
  - volume: set 150→100, -5→0, 80→80
  - caps: master-off `play`→`-4`; play-cap-off `play`→`-4`; `cap(COUNT)`→`-1`
  - seek: pos=500000; `seek(+200000)`→700000; `seek(-900000)`→clamp 0;
    seek-cap-off → `-4`
  - stop → status=stopped pos=0; `play_pause` จาก stopped→playing→paused
  - registry: add vlc, mpv, vlc ซ้ำ → count=2 add-same=1; set_active(mpv)→active=mpv;
    remove(mpv) → count=1 active=vlc (fallback ตัวแรก); set_active/remove "nope" → `-4`;
    find("nope")=NULL
- `td-shell/tests/test-shell-mpris-model.c` (ใหม่, exec จริง)
- `td-shell` tests: **30 PASS**

หมายเหตุ: เก็บ return ของ play/tick/seek/stop/play_pause/set_active/remove ลงตัวแปร
ก่อน print (evaluation order ของ `printf` ไม่กำหนด)

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: mpris defaults name='' status=stopped loop=none shuffle=0 volume=100 length=-1 position=0
td-shell: mpris play-unnamed rc=-4
td-shell: mpris empty-label written=0 label=''
td-shell: mpris meta name='org.mpris.MediaPlayer2.vlc' title='Song' album='Album' artists=2 a0='Artist1' a1='Artist2' label='Artist1, Artist2 - Song' a2-null=1
td-shell: mpris parse playing rc=0 val=2 loop rc=0 val=1 bad-rc=-1
td-shell: mpris names status-bad-null=1 loop-bad-null=1
td-shell: mpris play rc=0 status=playing
td-shell: mpris tick-play pos=400000 status=playing
td-shell: mpris tick-paused pos=400000 status=paused
td-shell: mpris tick-eot pos=1000000 status=stopped
td-shell: mpris volume hi=100 lo=0 set=80
td-shell: mpris caps master-off=-4 play-off=-4 bad-cap=-1
td-shell: mpris seek rc1=0 pos1=700000 rc2=0 pos2=0
td-shell: mpris seek-cap-off rc=-4
td-shell: mpris stop rc=0 status=stopped pos=0
td-shell: mpris play-pause1 rc=0 status=playing
td-shell: mpris play-pause2 rc=0 status=paused
td-shell: mpris registry count=2 add-same=1
td-shell: mpris registry set-active rc=0 active-mpv=1
td-shell: mpris registry remove rc=0 count=1 active-vlc=1
td-shell: mpris registry set-missing=-4 remove-missing=-4 find-null=1
```

- รัน `td-shell` tests 5 ครั้ง: 30 PASS ทุกครั้ง
- ยังไม่ผูก D-Bus org.mpris.MediaPlayer2 จริง (model เท่านั้น)
- `make verify`: exit 0, 18 modules, **167 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **167/167 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 84 — en/th UI strings ใน td-shell)

Model `td_lang`/`td_string` (`td-i18n.c`) เป็นตาราง 2 ภาษาแบบ pure แต่ไม่มีโปรแกรมโฮสต์;
slice นี้เพิ่ม `--i18n`

- `td-shell/src/main.c`:
  - โหมด `--i18n` (`i18n_demo()`)
  - default=en; `td_lang_code(EN)=en`, `(TH)=th`, `(99)=NULL`
  - parse locale (primary subtag, case-insensitive): `en`→0, `th-TH`→1, `TH`→1,
    `en_US`→0, `th`→1; `fr`/`""`/`e`/`eng` → `-1`
  - spot: EN overview="Overview", control-center="Control Center",
    power-off="Power Off"; TH overview="ภาพรวม", power-off="ปิดเครื่อง"
  - dump ตารางเต็ม EN 17 ตัว และ TH 17 ตัว (ไทยเป็น UTF-8)
  - `nonnull en=17 th=17 count=17`
  - out-of-range: `td_tr(EN, COUNT)=NULL`, `td_tr(99, OVERVIEW)=NULL`
- `td-shell/tests/test-shell-i18n.c` (ใหม่, exec จริง)
- `td-shell` tests: **31 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: i18n default=en code-en=en code-th=th code-bad-null=1
td-shell: i18n parse 'en' rc=0 val=0
td-shell: i18n parse 'th-TH' rc=0 val=1
td-shell: i18n parse 'TH' rc=0 val=1
td-shell: i18n parse 'en_US' rc=0 val=0
td-shell: i18n parse 'th' rc=0 val=1
td-shell: i18n parse 'fr' rc=-1 val=-1
td-shell: i18n parse '' rc=-1 val=-1
td-shell: i18n parse 'e' rc=-1 val=-1
td-shell: i18n parse 'eng' rc=-1 val=-1
td-shell: i18n en overview='Overview' control-center='Control Center' power-off='Power Off'
td-shell: i18n th overview='ภาพรวม' power-off='ปิดเครื่อง'
td-shell: i18n en-table: Overview Control Center Apps Search Wi-Fi Bluetooth Dark Mode Do Not Disturb Airplane Volume Brightness Power Log Out Restart Power Off Cancel Screenshot
td-shell: i18n th-table: ภาพรวม ศูนย์ควบคุม แอป ค้นหา ไวไฟ บลูทูธ โหมดมืด ห้ามรบกวน เครื่องบิน เสียง ความสว่าง พลังงาน ออกจากระบบ รีสตาร์ท ปิดเครื่อง ยกเลิก จับภาพหน้าจอ
td-shell: i18n nonnull en=17 th=17 count=17
td-shell: i18n out-of-range id-null=1 lang-null=1
```

- รัน `td-shell` tests 5 ครั้ง: 31 PASS ทุกครั้ง
- ยังไม่ผูก locale ของระบบ/gettext จริง (ตารางคงที่ตาม plan §5)
- `make verify`: exit 0, 18 modules, **168 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **168/168 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 85 — overlay layout geometry ใน td-shell)

Model `td_layout_*` (`td-layout.c`) คำนวณตำแหน่ง popup/OSD/power modal แบบ pure
แต่ไม่มีโปรแกรมโฮสต์; slice นี้เพิ่ม `--layout`

- `td-shell/src/main.c`:
  - โหมด `--layout` (`layout_demo()` + `layout_print()`)
  - `top_right(1920,32,8,360,480)` → 1552,40,360,480 (x=1920-8-360)
  - `top_right` กว้าง 2000 → x clamp เป็น 0 → 0,40,2000,480
  - `top_right` w=0 / screen_w=0 → `-1`
  - `bottom_center(1920,1080,48,320,96)` → 800,936,320,96
  - `bottom_center` สูง 2000 → y clamp เป็น 0 → 800,0,320,2000
  - `bottom_center` margin=-1 → `-1`
  - `power_modal(1920,1080,3)` → 770,444,380,192 (h=3*56+24)
  - `power_modal(...,0)` → 770,528,380,24
  - `power_modal` rows=-1 / screen_w=0 → `-1`
- `td-shell/tests/test-shell-layout.c` (ใหม่, exec จริง)
- `td-shell` tests: **32 PASS**

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: layout top-right rc=0 rect=1552,40,360,480
td-shell: layout top-right-clamp rc=0 rect=0,40,2000,480
td-shell: layout top-right-bad-w rc=-1
td-shell: layout top-right-bad-screen rc=-1
td-shell: layout bottom-center rc=0 rect=800,936,320,96
td-shell: layout bottom-center-clamp rc=0 rect=800,0,320,2000
td-shell: layout bottom-center-bad-margin rc=-1
td-shell: layout power-modal-3 rc=0 rect=770,444,380,192
td-shell: layout power-modal-0 rc=0 rect=770,528,380,24
td-shell: layout power-modal-bad-rows rc=-1
td-shell: layout power-modal-bad-screen rc=-1
```

- รัน `td-shell` tests 5 ครั้ง: 32 PASS ทุกครั้ง
- ยังไม่วาด popup/OSD/modal จริง (geometry เท่านั้น)
- `make verify`: exit 0, 18 modules, **169 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **169/169 PASS** ไม่มี leak

## หลักฐานที่ทำแล้ว (slice 86 — StatusNotifier tray model ใน td-shell)

Model `td_tray`/`td_tray_menu` (`td-tray.c`) ถูกใช้ใน `td-trayd` แต่ `set_status`/
`count_status`/`index` ยังไม่มีโปรแกรมโฮสต์; slice นี้เพิ่ม `--tray` ใน `td-shell`

- `td-shell/src/main.c`:
  - โหมด `--tray` (`tray_demo()` + `tray_print_item()`/`tray_print_menu()`)
  - register app1 (active), app2 (passive), app3 (needs-attention) → count=3;
    index app1=0 app2=1 app3=2 missing=-1; counts active=1 passive=1 needs=1
  - เมนู app1: "Open" (id -1), "Mute" (id 42, checkmark state 0), separator
  - re-register app1 → rc=0 count=3, title เปลี่ยนเป็น "App One v2", เมนูยังอยู่
  - context menu app1 = 4 รายการ (Open | Mute | separator | Close app)
  - set_status app2→needs (0); "nope"→(-4); app1→99 (-1);
    counts2 active=1 passive=0 needs=2
  - activate(0)=app1; activate(9)=NULL
  - remove app2=0, ซ้ำ=-4, count=2; เมนูของ app2 ที่ถูกถอด=NULL;
    add "nope"=-4; context index 99=-4
  - status name active/needs-attention, name(99)=NULL, parse "NEEDS-ATTENTION"→0/2,
    parse "bogus"→-1
- `td-shell/tests/test-shell-tray.c` (ใหม่, exec จริง)
- `td-shell` tests: **33 PASS**

หมายเหตุ: เก็บ return ของ register/context/set_status/remove/add ลงตัวแปรก่อน print
(evaluation order ของ `printf` ไม่กำหนด)

หลักฐาน fixture (รันซ้ำได้):

```
td-shell: tray count=3
td-shell: tray item0 id=app1 icon=app1-icon title=App One status=active
td-shell: tray item1 id=app2 icon=app2-icon title=App Two status=passive
td-shell: tray item2 id=app3 icon=chat title=Chat status=needs-attention
td-shell: tray index app1=0 app2=1 app3=2 missing=-1
td-shell: tray counts active=1 passive=1 needs=1
td-shell: tray dup rc=0 count=3
td-shell: tray item0 id=app1 icon=app1-icon title=App One v2 status=active
td-shell: tray menu-app1 count=3
td-shell: tray menu-app1 [0] label=Open id=-1 toggle=0/-1
td-shell: tray menu-app1 [1] label=Mute id=42 toggle=1/0
td-shell: tray menu-app1 [2] separator
td-shell: tray context rc=0
td-shell: tray context-app1 count=4
td-shell: tray context-app1 [0] label=Open id=-1 toggle=0/-1
td-shell: tray context-app1 [1] label=Mute id=42 toggle=1/0
td-shell: tray context-app1 [2] separator
td-shell: tray context-app1 [3] label=Close app id=-1 toggle=0/-1
td-shell: tray set-status app2=0 missing=-4 bad=-1
td-shell: tray counts2 active=1 passive=0 needs=2
td-shell: tray activate0=app1 oob-null=1
td-shell: tray remove app2=0 again=-4 count=2
td-shell: tray item-menu-removed-null=1 add-missing=-4 context-oob=-4
td-shell: tray status-name active=active needs=needs-attention name-bad-null=1 parse-needs=0/2 parse-bad=-1
```

- รัน `td-shell` tests 5 ครั้ง: 33 PASS ทุกครั้ง
- ยังไม่ผูก D-Bus watcher/ไอคอนจริง (model เท่านั้น; watcher อยู่ใน td-trayd)
- `make verify`: exit 0, 18 modules, **170 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **170/170 PASS** ไม่มี leak

## ผลส่งมอบ (Deliverables)
- `td-portal` + `td-trayd` + `libtd-audio`
- ชุดทดสอบ audio + tray + portal

## เกณฑ์ผ่าน (Definition of Done)

- [~] เปิดไฟล์ผ่าน file dialog จาก Chromium/TMB ได้ — `td-portal --serve` ถือ `org.freedesktop.portal.Desktop`; FileChooser.OpenFile ส่ง request ให้ shell, shell แสดง overlay เลือกไฟล์ (Enter/คลิก/Esc) แล้วเขียน response, portal ส่ง `Request.Response` กลับ (QEMU `PASS portal-dialog/select/response`); มี multi-select (`multiple=true` → Response หลาย uri), browse เข้า/ออกไดเรกทอรี (`..`, โฟลเดอร์ย่อย) และ **file-type filters** (option `filters` แบบ `a(sa{sv})` → glob ถูกกรองใน dialog) แล้ว
- [~] tray แสดงไอคอนแอปที่รองรับ + เมนู "ปิดแอป" ทำงาน — `td-trayd --serve` ถือ `org.kde.StatusNotifierWatcher`, publish item specs และรับคำสั่งจาก panel; `td-shell` วาด tray tiles บน top bar และคลิกซ้าย→Activate, คลิกขวา→ContextMenu ผ่าน command file (QEMU `PASS tray-state/tray-activate`); มี popup menu วาดเอง (Activate/Close) แล้ว; **2026-12-16 (D15):** เมนูคลิกขวาของ tray เหลือ **Close อย่างเดียว** ตามคำสั่งผู้ใช้; `td-trayd` ยังมี codec DBusMenu/Event ไว้ใช้ภายในและ publish แถวเมนู (`/run/tmos/tray/menu`) แต่ shell ไม่แสดงรายการเหล่านั้น; ไอคอนใช้ symbolic จาก icon-name ที่แอปส่งมา (ไม่มีแพ็กเกจ icon theme); **2026-12-16 (D15):** tray tile ใช้ **ไอคอนของแอปเอง** (ตัวอักษรแรกของชื่อแอป) — ไม่แปลงชื่อเป็น wifi/แบต/ฯลฯ; `td-trayd` publish `spec|id|icon|title|status`; ไอคอนไฟล์จริง (PNG/SVG) ยังไม่ทำเพราะไม่อนุมัติแพ็กเกจธีม
- [~] เล่นเสียงได้ (playback), ปรับ volume (media keys + OSD) — media keys จริง (volume up/down/mute/brightness) → mixer model → OSD ลอยล่างกลาง แสดงระดับและ bar (QEMU `PASS audio-osd/audio-mute`); **2026-12-15: เพิ่ม playback จริงแล้ว (QEMU ผ่าน)** — `td-trayd --audio-play` probe `/dev/snd`, เปิด playback PCM ตัวแรก, เขียนโทน 440 Hz S16_LE ผ่าน `libtd-audio`, publish `/run/tmos/audio/playback`; QEMU ใช้ `-device AC97` (HDA probe codec ไม่ได้กับ kernel นี้) + stage `snd_intel8x0`/`snd-ac97-codec`/`ac97_bus`; gate `audio-output` ผ่าน: `audio: play pcm=/dev/snd/pcmC0D0p frames=4800 rc=0` (`docs/td/evidence/qemu-audio-workspace-2026-12-15.log`, 72/72); ยังไม่ทดสอบเสียงออกลำโพงจริงบน AMD/Intel
- [x] clipboard คัดลอก/วางข้ามแอปได้ — fixture `libtd-wayland/tests/test-wayland-data-device.c`: source หนึ่งตัว + data device สองตัว (สอง client) ผ่าน `wl_data_device_manager` จริง, `wl_data_source.send` ส่งข้อมูลถึงปลายทาง + server store tee; QEMU gate ครอบ clipboard history (`clipboard-state/open/select/persist`) และ compositor publish/รับ `/run/tmos/clipboard/{history,cmd}`; ยังไม่ได้เปิดแอปภายนอกสองตัวพร้อมกันใน QEMU
- [~] MPRIS ควบคุมจาก panel ได้ — td-trayd publish สถานะ player (`/run/tmos/mpris/state`) และรับคำสั่ง `/run/tmos/mpris/cmd`; td-shell แสดงจุดสถานะ+ชื่อเพลงบน top bar และคลิก = play/pause (QEMU `PASS mpris-state/toggle/paused`); **2026-12-16: real discovery แล้ว** — `td-trayd --discover-mpris` เรียก `org.freedesktop.DBus.ListNames`, กรอง `org.mpris.MediaPlayer2.*`, อ่าน `Properties.GetAll` ของแต่ละ player, เพิ่ม/ถอดตาม `NameOwnerChanged`; fixture ใหม่ `test-trayd-mpris-discover` ผ่าน (mock bus: discover name + players=1 + active); session plan เปิด `--discover-mpris` และ QEMU gate มี `mpris-discover` (กำลังรันยืนยัน)
- [ ] ไม่มี FD/process รั่วเมื่อแอปเปิด-ปิด

## การทดสอบ/หลักฐาน (Tests & evidence)

- fixture: portal request/response, tray D-Bus, mixer parsing
- hardware: เสียงจริงบน AMD/Intel (บันทึกอุปกรณ์)

## ความเสี่ยง (Risks)

| ความเสี่ยง | บรรเทา |
|---|---|
| ALSA เองครอบคลุม device น้อย | เริ่ม PCM พื้นฐาน + mixer, ขยายตามเครื่องจริง |
| portal ขาด interface ที่ Chromium ต้องใช้ | ทำตามที่แอปเรียกจริง (log) |
