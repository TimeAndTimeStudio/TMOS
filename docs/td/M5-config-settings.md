# TD Phase M5 — Config, Settings daemon & Settings app ; 2026-12-15 shell dispatch from config: Super tap/A/C/L จริง, Print/Pg workspace ยัง stub (QEMU 36 checks)

สถานะ: กำลังทำ (slice 1 — shortcut table; slice 2 — typed values + schema; slice 3 — schema version + migration; slice 4 — power/idle/blank/lock policy; slice 5 — keyboard layout en/th + toggle; slice 6 — media keys; slice 7 — settings panel registry; slice 8 — td-settingsd load/dump; slice 9 — td-settings panel list; slice 10 — td-settings config get/set; slice 11 — configurable shortcuts; slice 12 — feature toggles; slice 13 — td-shell reads config; slice 14 — panel reads config (theme/clock/animations); slice 15 — live reload (td_config_reload + watchers; shell picks up edits without restart))
อ้างอิง: แผนหลักข้อ 4.6.6 · [README เฟส](README.md) · ต่อจาก [M4](M4-shell-ui.md)

## เป้าหมาย (Goal)

มีระบบเก็บค่าตั้งค่า + daemon จัดการพฤติกรรมระบบ + แอปตั้งค่า ตามสเปก และพอร์ต shortcut ชุดเดิมครบ

## ขอบเขต (In scope)

- `libtd-config` เวอร์ชันเต็ม: namespace ต่อโมดูล, watch/notify ผ่าน D-Bus ของเรา
- `td-settingsd`: media keys, คีย์บอร์ด en/th (สลับ `grp:ctrl_space_toggle`), power/brightness/idle/blank/lock
- `td-settings` GUI: panels ตาม **4.6.6** (เปิด Wi-Fi/Network, Mouse; ซ่อนส่วนอื่น)
- **Shortcut ชุดเดิม**: `Super+A` (Control Center), `Super+C` (TMC), `Super+L` (lock), `Super+PgUp/PgDn` (สลับ workspace) — **Print/screenshot ถูกถอดออกตาม D13**
- ปรับ `td-shell` ให้อ่านค่าจาก config store แทนค่าคงที่

## ไม่รวม (Out of scope)

- greeter/session/lock (M6), portal/tray/audio (M7)

## สิ่งที่ต้องมีก่อน (Prerequisites)

- M4 ผ่าน (shell ใช้งานได้)

## งาน (Tasks)

- [~] นิยาม schema ต่อโมดูล + migration ของเก่า — schema ต่อโมดูล + typed
  int/bool (`libtd-config/src/td-schema.c`) + schema version + migration
  (`libtd-config/src/td-migrate.c`: `config-version` + `td_config_migrate` +
  `td_config_apply_renames`) เสร็จ; ยังไม่มีการผูก schema ในแต่ละโมดูลจริง
- [~] `td-settingsd`: keyboard layout + shortcuts, power/idle/blank/lock policy —
  policy model เสร็จ (`libtd-config/src/td-power.c`: dim/blank/lock/suspend +
  lock-on-blank, defaults + from config) + keyboard layout en/th + toggle
  (`libtd-config/src/td-kbd.c`: `td_kbd_*` + Ctrl+Space chord) + ไบนารีจริง
  โหลด config/apply defaults/validate/dump (`td-settingsd --dump`); ยังไม่มี
  daemon loop / apply ค่า live
- [~] media keys (เสียง/ความสว่าง) → ผูกกับ OSD (M4) + `libtd-audio` (M7) —
  mapping model เสร็จ (`libtd-config/src/td-media.c`: key→action + target +
  delta + mute); ยังไม่เรียก OSD/เสียงจริง
- [~] `td-settings`: หน้าจอ/เครือข่าย/เสียง/พาวเวอร์/วันที่/ผู้ใช้ (ตามที่เปิด) —
  registry panel เสร็จ (`libtd-config/src/td-panels.c`: id + ค่าเริ่มต้นเปิดแค่
  Wi-Fi/Network + Mouse + override จาก config) + ไบนารีจริงโหมด `--list`
  (build/print panel ที่มองเห็นจาก config) + `--get`/`--set` (อ่าน/เขียนค่า config
  จริงแล้ว save ลงไฟล์); ยังไม่มี GUI จริง
- [~] ผูก shortcut ทั้งหมดผ่าน config — ตาราง default ครบทั้ง 6 (Super+A / Super+C /
  Super+L / Print / Super+PgUp / Super+PgDn) + `td_chord_parse` + `td_keymap_parse`
  (pure model ใน `libtd-widget`) + โมเดล configurable (`libtd-config/src/td-shortcuts.c`:
  `shortcut-<action>` override + serialize เป็น `chord = action` ให้ keymap) +
  `td-settings --shortcuts` พิสูจน์ว่า text ขับ keymap จริง; ยังไม่ผูก `td-shell`
  ให้ใช้ค่าตอนรันจริง
- [~] เปิด/ปิดฟีเจอร์ตามค่าที่บันทึก — โมเดล feature toggle เสร็จ
  (`libtd-config/src/td-features.c`: `animations`/`overview-blur`/`topbar-hidden`/
  `notifications` + defaults + `td_features_from_config`); ยังไม่ให้ shell/
  compositor อ่านตอนรันจริง

## หลักฐานที่ทำแล้ว (slice 15 — live config reload)

- `libtd-config`: `td_config_reload(cfg, path, &changed)` อ่านไฟล์ลง store
  ชั่วคราวแล้ว diff เฉพาะส่วนต่าง: key ที่เพิ่ม/เปลี่ยน → `td_config_set`,
  key ที่หาย → `td_config_unset` (watcher จึงยิงเฉพาะ key ที่เปลี่ยนจริง);
  ไฟล์เสีย/ไม่มี → คืน error และไม่แตะ store; `changed` บอกจำนวน key
- `td-shell --panel`: ลงทะเบียน `td_config_watch(g_cfg, NULL, …)` และ stat
  ไฟล์ทุก ~400 ms (mtime ns + size); เมื่อเปลี่ยน → reload + apply
  (สี panel/clock/animations) + repaint ทันที + log
  `config: reload changed=N last=<key>`
- แก้บั๊กที่พบระหว่างทาง: บล็อก repaint ของ status line ใน panel ไม่เคยถูก
  ใส่จริง (slice 16 แสดง status เฉพาะใน Overview) — ตอนนี้ panel วาด
  `opened/failed` และ repaint เมื่อ config เปลี่ยนด้วยสวิตช์เดียวกัน
- เทสต์: `libtd-config/test-config-watch` (watch all/เฉพาะ key, reload diff
  เพิ่ม/เปลี่ยน/ลบ, ไฟล์หายไม่แตะ store, unwatch);
  `td-shell/test-shell-panel` เพิ่ม rewrite config ระหว่าง panel รัน →
  pixel พื้นหลังเปลี่ยนเป็น `0x304050FF` โดยไม่ restart
- fixture: `libtd-config` 10 PASS, `td-shell` 36 PASS ×5;
  `make verify` exit 0: 27 modules, **234 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m5-reload.log`):
  `config: path=/etc/tmos/td-shell.conf panel-color=#101820 …`,
  `config: reload changed=1 last=theme.panel-color`, `status: opened BETA`,
  `chromium gate: PASS (… shell config store + live reload)`, `latency PASS`,
  `hotplug PASS`, `integration PASS (fds stable)`

หมายเหตุ: polling ทุก 400 ms (ไม่ใช้ inotify) และ reload ทั้งไฟล์ (ไฟล์เล็ก);
ค่าใหม่มีผลกับ panel/clock/blink เท่านั้น

## หลักฐานที่ทำแล้ว (slice 14 — td-shell --panel อ่าน config store)

- `td-shell --panel`: โหลด config store ตอน start (`TD_SHELL_CONFIG` หรือ
  `$XDG_CONFIG_HOME/tmos/td-shell.conf` หรือ `/etc/tmos/td-shell.conf`)
  แล้วใช้ค่า:
  - `theme.panel-color` (`#RRGGBB`, `0xRRGGBB`, `0xAARRGGBB`) แทนสีจาก `--color`
  - `clock.24h` (bool) + `clock.utc-offset-min` (int, clamp ±1440) สำหรับนาฬิกา
  - feature `animations` เปิด/ปิด caret blink (default off ตาม td_features)
  - log `config: path=... panel-color=... clock24h=N utc-offset-min=N animations=N`
- แก้บั๊ก: buffer ของ Overview สร้างตอน start-up อย่างเดียว ถ้า configure มาช้า
  buffers เป็น NULL และเปิด Overview ไม่ได้ — ตอนนี้สร้างแบบ lazy
  (`ov_ensure_buffers()` เรียกจาก configure และตอนเปิด)
- เทสต์ `td-shell/test-shell-panel`: รอบแรกใช้ config (`animations=true`) ให้
  blink ยังผ่าน; รอบที่สองรัน panel ใหม่ด้วย `animations=false` +
  `theme.panel-color=#102030` ยืนยัน pixel พื้นหลัง `0x102030FF` และ frame นิ่ง
  1.5 s; เพิ่ม wait ให้ panel วาด/สร้าง layer ครบก่อนคลิก (แก้ race)
- fixture: `td-shell` 36 PASS ×5; `make verify` exit 0: 27 modules,
  **233 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m5-config.log`):
  `config: path=/etc/tmos/td-shell.conf panel-color=#101820 clock24h=1
  utc-offset-min=420 animations=1`, `status: opened BETA`,
  `chromium gate: PASS (… shell config store)`, `latency PASS`,
  `hotplug PASS`, `integration PASS (fds stable)`

หมายเหตุ: ยังไม่มี watch/notify (ต้อง restart shell) และ `
theme.panel-color` ใช้กับ top-bar panel เท่านั้น

## หลักฐานที่ทำแล้ว (slice 13 — td-shell อ่าน config)

ให้ไบนารีจริง `td-shell` โหลด config store แล้ว resolve feature toggle + ตาราง
shortcut, สร้าง keymap ของ `libtd-widget` จากค่าเหล่านั้น (ปิดงาน M5 "ปรับ
`td-shell` ให้อ่านค่าจาก config store แทนค่าคงที่" ที่ระดับ bring-up)

- `td-shell/src/main.c` (เขียนใหม่): schema ใช้ `libtd-config` — `--dump
  [--config P]` = `td_config_new` + `load_or_empty` + `td_features_from_config`
  + `td_shortcuts_from_config` + `td_shortcuts_to_text` → `td_keymap_parse`
  แล้ว print `feature <key>`, `shortcut-<action>`, `keymap-valid`, `keymap-count`
  (exit != 0 เมื่อ chord แยกไม่ได้); `--version`; default = stub line
  (force-link dep: `td_core`/`td_widget`/`td_config`/`td_dbus`)
- `td-shell/tests/test-shell-config.c` (ใหม่): exec ไบนารีจริง
  (`TD_TEST_MODULE_DIR`) ตรวจ: default (4 feature + 6 shortcut + `keymap-valid=true`
  + `keymap-count=6`), override (`animations=true`, `notifications=true`,
  `shortcut-lock=Super+Q`), config หาย (defaults), chord ผิด (`Foo+Bar` →
  `keymap-valid=false` + exit != 0)
- รัน `td-shell` tests 5 ครั้ง: 2 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **103 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **103/103 PASS** ไม่มี leak

หมายเหตุ: shell จริงยังใช้ค่านี้แค่ตอน bring-up/`--dump`; ยังไม่มี panel/overview
ที่วาดด้วยค่าจริง (ต้องมีจอจริง)

## หลักฐานที่ทำแล้ว (slice 12 — feature toggles)

เพิ่มโมเดล feature toggle ที่อ่านค่าที่บันทึกไว้ (ปิดงาน M5 ข้อ "เปิด/ปิดฟีเจอร์
ตามค่าที่บันทึก")

- `libtd-config/src/td-features.c` (ใหม่) + API ใน `td-config.h`:
  - `td_feature` (animations, overview-blur, topbar-hidden, notifications),
    `td_feature_key` ("animations"/"overview-blur"/"topbar-hidden"/
    "notifications"), `td_feature_default` (0/1/1/0 ตามแผน — animations ปิด,
    Overview blur เปิด, top bar ซ่อน, notifications ปิด)
  - `td_features` + `create/destroy`, `td_features_set`/`td_features_enabled`,
    `td_features_from_config` (ค่า parse ไม่ได้ = คงค่าเดิม/default)
- `libtd-config/tests/test-features.c` (ใหม่): keys/defaults, default registry,
  set, validation, from config (override/ผิด/ไม่แตะ/NULL)
- รัน `libtd-config` tests 5 ครั้ง: 9 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **102 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **102/102 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ให้ `td-shell`/`td-compositor` อ่าน toggle ตอนรันจริง (มีแต่โมเดล)

## หลักฐานที่ทำแล้ว (slice 11 — configurable shortcuts)

เพิ่มโมเดล shortcut ที่ตั้งค่าได้ (`shortcut-<action>` ใน config) แล้วพิสูจน์ว่า
ขับ keymap จริงของ `libtd-widget` ผ่านไบนารีจริง `td-settings`

- `libtd-config/src/td-shortcuts.c` (ใหม่) + API ใน `td-config.h`:
  - `td_shortcut` (6: control-center, launch-tmc, lock, screenshot,
    workspace-prev, workspace-next), `td_shortcut_action`,
    `td_shortcut_default_chord` (Super+A / Super+C / Super+L / Print /
    Super+PgUp / Super+PgDn), `td_shortcut_parse`
  - `td_shortcuts` + `create/destroy`, `td_shortcuts_set` (NULL/ว่าง = reset,
    ปฏิเสธ chord ยาวเกิน/มี `=`/newline), `td_shortcuts_chord`,
    `td_shortcuts_from_config` (key `shortcut-<action>`), `td_shortcuts_to_text`
    (serialize เป็น `chord = action\n` สำหรับ `td_keymap_parse`, คืน `TD_ERR_IO`
    เมื่อ buffer เล็กแต่ยังตั้ง `*len`)
- `libtd-config/tests/test-shortcuts.c` (ใหม่): action/default chords, parse,
  override/reset, ปฏิเสธ chord ผิด, serialize (len 136 + buffer เล็ก), from config
  (override/ว่าง/NULL)
- `td-settings/src/main.c`: โหมด `--shortcuts [--config P]` — สร้าง text จาก
  config แล้ว `td_keymap_parse` เข้า keymap จริง, print `shortcut-<action>`, และ
  `keymap-valid`/`keymap-count` (exit != 0 เมื่อ chord แยกไม่ได้)
- `td-settings/tests/test-settings-shortcuts.c` (ใหม่): exec ไบนารีจริง ตรวจ
  default (6 chord, `keymap-valid=true`, `keymap-count=6`), override
  (`Super+Q`/`Super+S`), และ chord ผิด (`Foo+Bar` → `keymap-valid=false` + exit != 0)
- รัน `libtd-config` tests 5 ครั้ง: 8 PASS; `td-settings` tests 5 ครั้ง: 4 PASS
- `make verify`: exit 0, 18 modules, **101 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **101/101 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ให้ `td-shell` อ่าน shortcut จาก config ตอนรันจริง (มีแต่เส้นทาง
config → text → keymap ที่พิสูจน์แล้ว)

## หลักฐานที่ทำแล้ว (slice 10 — td-settings config get/set)

ทำให้ไบนารีจริง `td-settings` อ่าน/เขียนค่า config ได้ (`--get`/`--set`) แล้ว
save ลงไฟล์จริง — เป็น backend ของ Settings

- `td-settings/src/main.c`: เพิ่ม `--get KEY` (print `key = value`, exit 1 เมื่อ
  key ไม่มี) และ `--set KEY VALUE` (ต้องมี `--config`, save ลงไฟล์) โดยใช้
  `td_config_new`/`load_or_empty`/`get`/`set`/`save`; คง `--list`/`--version`
- `td-settings/tests/test-settings-config.c` (ใหม่): exec ไบนารีจริง
  (`TD_TEST_MODULE_DIR`) ตรวจ: `--get` key ที่ไม่มี → exit != 0; `--set` แล้ว
  `--get` ได้ค่าเดิม (round-trip ผ่านไฟล์); เขียนทับค่าเดิมได้; key ที่สองอยู่
  ร่วมกัน; ไฟล์ serialize จริง (`theme = classic`, `animations = false`);
  `--set` ไม่มี `--config` → error
- รัน `td-settings` tests 5 ครั้ง: 3 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **99 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **99/99 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี GUI จริง (วาด panel/ฟอร์ม) — เป็น CLI อ่าน/เขียนค่า config

## หลักฐานที่ทำแล้ว (slice 9 — td-settings panel list)

ทำให้ไบนารีจริง `td-settings` สร้าง registry panel ที่มองเห็น (4.6.6) จาก config แล้ว
print (โหมด `--list`) — end-to-end ผ่านโปรแกรมจริง

- `td-settings/src/main.c` (เขียนใหม่): schema ใช้ registry ของ `libtd-config`
  (`td_panels_*`), `--list [--config P]` = `td_config_new` + `load_or_empty`
  + `td_panels_create` + `td_panels_from_config` แล้ว print `panel = <id>`
  เรียงตาม enum เฉพาะที่มองเห็น; `--version`; default = stub line (force-link
  ทุก dep: `td_core`/`td_widget`/`td_config`/`td_dbus`)
- `td-settings/tests/test-settings-list.c` (ใหม่): exec ไบนารีจริง
  (`TD_TEST_MODULE_DIR`) ตรวจ: default (เห็น wifi-network + mouse, ไม่มี sound/
  applications), override (`panel-sound=true`,`panel-mouse=false` → เห็น
  wifi-network + sound, ไม่มี mouse), config หาย (defaults)
- รัน `td-settings` tests 5 ครั้ง: 2 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **98 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **98/98 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี GUI จริง (วาด panel/ฟอร์ม) — แค่พิมพ์รายการ panel ที่มองเห็น

## หลักฐานที่ทำแล้ว (slice 8 — td-settingsd โหลด config จริง)

ทำให้ไบนารีจริง `td-settingsd` โหลด config store, เติม schema defaults, ดัน
schema version, validate แล้ว print ค่าที่ resolve (โหมด `--dump`) — end-to-end
ผ่านโปรแกรมจริง ไม่ใช่แค่ library harness

- `td-settingsd/src/main.c` (เขียนใหม่): schema 6 field (`keyboard-layout`,
  `idle-dim`/`idle-blank`/`idle-lock`/`idle-suspend`, `idle-lock-on-blank`),
  `--dump [--config P]` = `td_config_new` + `load_or_empty` + `schema_defaults`
  + `get_version` → `TD_CONFIG_VERSION_CURRENT` + `schema_validate` + resolve
  power policy/เลย์เอาต์ แล้ว print; `--version`; default = stub line
  (force-link ทุก dep: `td_core`/`td_config`/`td_dbus`/`td_audio`)
- `td-settingsd/tests/test-settingsd-dump.c` (ใหม่): exec ไบนารีจริง
  (`TD_TEST_MODULE_DIR`) แล้วตรวจ: config override (`keyboard-layout=th`,
  `idle-dim=60` → ค่าอื่นเป็น default `600`/`0`/`false`, `defaults-applied=4`),
  config หาย (defaults ครบ, `defaults-applied=6`), และค่าผิดชนิด
  (`idle-dim=soon` → exit != 0 + `invalid value for idle-dim`)
- รัน `td-settingsd` tests 5 ครั้ง: 2 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **97 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **97/97 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี daemon loop (นับ idle จริง/apply dim/blank/lock live) หรือ
ผูกกับ OSD/GUI

## หลักฐานที่ทำแล้ว (slice 7 — settings panel registry)

เพิ่ม registry panel ของแอป Settings ตาม 4.6.6 (เปิดแค่ Wi-Fi/Network + Mouse,
ซ่อนส่วนอื่น)

- `libtd-config/src/td-panels.c` (ใหม่) + API ใน `td-config.h`:
  - `td_panel` (14 panel: wifi-network, mouse, applications, appearance,
    notifications, sound, privacy, printers, online-accounts, accessibility,
    search, datetime, region-language, wellbeing), `td_panel_id` (id คงที่),
    `td_panel_default_visible` (1 เฉพาะ wifi-network + mouse)
  - `td_panels` + `create/destroy`, `td_panels_set`/`td_panels_visible`,
    `td_panels_list` (panel ที่มองเห็นเรียงตาม enum + count, รองรับ buffer เล็ก),
    `td_panels_from_config` (override key `panel-<id>` = true/false)
- `libtd-config/tests/test-panels.c` (ใหม่): ids/default visibility, default
  registry (เห็น 2), toggle + display order, buffer เล็ก, validation, override
  จาก config (true/false/unparsable/unknown key)
- รัน `libtd-config` tests 5 ครั้ง: 7 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **96 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **96/96 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี GUI panel จริง (Wi-Fi/Mouse) หรือการวาด

## หลักฐานที่ทำแล้ว (slice 6 — media keys)

เพิ่มโมเดลแปลง media key → การกระทำ (เสียง/ความสว่าง) ให้ shell/settingsd ใช้ป้อน
OSD (M4) และต่อ `libtd-audio` (M7) ในภายหลัง

- `libtd-config/src/td-media.c` (ใหม่) + API ใน `td-config.h`:
  - `td_media` (volume up/down/mute, brightness up/down) + evdev code
    `TD_MEDIA_KEY_MUTE`=113/`VOLUMEDOWN`=114/`VOLUMEUP`=115/`BRIGHTNESSDOWN`=224/
    `BRIGHTNESSUP`=225
  - `td_media_from_key` (keycode → action), `td_media_name`,
    `td_media_target_of` (volume/brightness/none — caller map เป็น OSD kind เอง),
    `td_media_delta` (+1/-1/0), `td_media_is_mute`
- `libtd-config/tests/test-media.c` (ใหม่): key→action (รวม 'a' = none), ค่า evdev
  code, names, targets, deltas, mute flag
- รัน `libtd-config` tests 5 ครั้ง: 6 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **95 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **95/95 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูกกับ OSD (`td_osd_step`) จริง หรือปรับระดับเสียง/ความสว่างจริง

## หลักฐานที่ทำแล้ว (slice 5 — keyboard layout en/th + toggle)

เพิ่มโมเดลเลย์เอาต์คีย์บอร์ด en/th + การสลับ (grp:ctrl_space_toggle) ของ
`td-settingsd`

- `libtd-config/src/td-kbd.c` (ใหม่) + API ใน `td-config.h`:
  - `td_kbd_layout` (EN/TH), `td_kbd_layout_name` ("en"/"th"),
    `td_kbd_layout_xkb` ("us"/"th"), `td_kbd_layout_parse` (รับ "en"/"us"/"th"
    หรือ locale เช่น "th-TH"/"en.UTF-8" โดยดู primary subtag)
  - `td_kbd` + `create/destroy`, `td_kbd_active`, `td_kbd_select`,
    `td_kbd_toggle` (คืนเลย์เอาต์ใหม่), `td_kbd_other`
  - chord สลับ `td_kbd_is_toggle(ctrl_down, keycode)` = Ctrl + Space
    (`TD_KBD_TOGGLE_KEYCODE`=57 = KEY_SPACE), `td_kbd_layout_from_config`
    (key `keyboard-layout`, ค่าเริ่มต้น en)
- `libtd-config/tests/test-kbd.c` (ใหม่): names/xkb, parse (valid + reject),
  state machine (select/toggle), chord (Ctrl+Space เท่านั้น), validation,
  from config (default/override/invalid/NULL)
- รัน `libtd-config` tests 5 ครั้ง: 5 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **94 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **94/94 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ตั้ง layout จริงผ่าน libinput/XKB หรือ evdev group จริง

## หลักฐานที่ทำแล้ว (slice 4 — power/idle/blank/lock policy)

เพิ่มโมเดลนโยบายพาวเวอร์/idle/blank/lock ของ `td-settingsd`

- `libtd-config/src/td-power.c` (ใหม่) + API ใน `td-config.h`:
  - `td_power_action` (none/dim/blank/lock/suspend) + `td_power_policy`
    (`dim_sec`/`blank_sec`/`lock_sec`/`suspend_sec`/`lock_on_blank`, 0 = ปิดขั้นนั้น)
  - `td_power_policy_default` (dim 300s, blank 600s, ไม่ lock/suspend),
    `td_power_policy_from_config` (อ่าน `idle-dim`/`idle-blank`/`idle-lock`/
    `idle-suspend`/`idle-lock-on-blank`; ค่าติดลบ = ใช้ default),
    `td_power_at` (คืนขั้นที่ไกลสุดที่ถึงตาม idle_sec), `td_power_action_name`
- `libtd-config/tests/test-power.c` (ใหม่): defaults, timeline ครบทุกขั้น,
  lock-on-blank, ปิดขั้น (0), names, from config (empty/override/ติดลบ/NULL)
- รัน `libtd-config` tests 5 ครั้ง: 4 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **93 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **93/93 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี daemon ที่นับ idle จริง/สั่ง dim/blank/lock/suspend ผ่าน logind,
ยังไม่ผูก keyboard layout (en/th)

## หลักฐานที่ทำแล้ว (slice 3 — schema version + migration)

เพิ่มการ track เวอร์ชัน schema + migration ของค่าเก่าใน `libtd-config`

- `libtd-config/src/td-migrate.c` (ใหม่) + API ใน `td-config.h`:
  - version เก็บใน key สงวน `config-version` (`TD_CONFIG_KEY_VERSION`,
    `TD_CONFIG_VERSION_CURRENT=1`), `td_config_get_version` (unset/parse ไม่ได้
    → 0), `td_config_set_version`
  - `td_config_migration` (`from_version`, `apply`, `user`) +
    `td_config_migrate(cfg, target, migs, n)`: เดินทีละขั้น v→v+1, ต้องมีขั้น
    ครบทุกช่วง ไม่งั้น `TD_ERR_NOTFOUND`; bump version หลังขั้นสำเร็จ (atomic —
    ขั้นล้มเหลวทิ้ง store ที่ version เดิม); downgrade → `TD_ERR_INVALID`
  - `td_config_apply_renames` (helper ใช้ซ้ำได้: rename key ผ่าน
    `td_config_rename`/`td_config_rename_set`, คัดลอกค่าไว้ก่อน set เพื่อกัน
    invalidate, key ต้นทางหาย = ข้าม)
- `libtd-config/tests/test-config-migrate.c` (ใหม่): version default/parse/
  set/reject, migration 2 ขั้น (0→1→2) + renames, no-op เมื่อถึง target,
  downgrade, no-path (`NOTFOUND`), ขั้นล้มเหลว (atomicity), rename helper +
  validation
- รัน `libtd-config` tests 5 ครั้ง: 3 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **92 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **92/92 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี migration จริงของค่าจากเครื่องเดิม (เช่น dconf), ยังไม่
auto-run ตอนโหลด, และยังไม่ผูก schema ในโมดูล

## หลักฐานที่ทำแล้ว (slice 2 — typed values + schema)

เพิ่มค่าชนิดมี type + schema ต่อโมดูลใน `libtd-config` (ตามแผนข้อ 4.6.6 "นิยาม
schema ต่อโมดูล")

- `libtd-config/src/td-schema.c` (ใหม่) + API ใน `td-config.h`:
  - `td_config_parse_int` (base 10, มีเครื่องหมาย, ตัดช่องว่างหัว/ท้าย, ตรวจ
    overflow + junk), `td_config_parse_bool` (true/false, yes/no, on/off, 1/0
    ไม่สนตัวพิมพ์)
  - `td_config_get_int`/`get_bool` (unset หรือ parse ไม่ได้ → ใช้ fallback),
    `td_config_set_int`/`set_bool` (canonical: int ฐาน 10, bool "true"/"false")
  - `td_config_field` (`key`/`type`/`def`) + `td_config_schema`,
    `td_config_schema_defaults` (เติมเฉพาะ key ที่ยังไม่ตั้ง, คืนจำนวนที่เติม),
    `td_config_schema_validate` (ตรวจชนิดของค่าที่ตั้ง, คืน `bad_key` ตัวแรก)
- `libtd-config/tests/test-config-schema.c` (ใหม่): parse int/bool (valid +
  reject + INT_MIN/MAX), typed get/set round-trip, fallback (unset/junk),
  schema defaults (เติมเฉพาะที่ขาด + idempotent), validate (ผ่าน/ผิดชนิด/empty
  schema/NULL key)
- รัน `libtd-config` tests 5 ครั้ง: 2 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **91 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **91/91 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี migration (rename/transform ค่าเก่า) และยังไม่มี watch/notify
ผ่าน D-Bus (ทำใน slice ถัดไป), schema ยังไม่ได้ประกาศในแต่ละโมดูล

## หลักฐานที่ทำแล้ว (slice 1 — shortcut table)

พอร์ต shortcut ชุดเดิมครบทั้ง 6 รายการ (แผน §7 M5) เป็น pure model ใน
`libtd-widget` พร้อมตัวแยกวิเคราะห์ chord/action จาก text

- `libtd-widget/src/td-keymap.c` (ต่อยอดจาก M4 slice 6) + API ใน `td-widget.h`:
  - `td_keymap_default` ผูกครบ 6: `Super+A`→control-center, `Super+C`→launch-tmc,
    `Super+L`→lock, `Print`→screenshot, `Super+PgUp`→workspace-prev,
    `Super+PgDn`→workspace-next + evdev code `TD_KEY_C=46`, `TD_KEY_PGUP=104`,
    `TD_KEY_PGDN=109`
  - action ใหม่ `TD_ACTION_LAUNCH_TMC`, `TD_ACTION_WORKSPACE_NEXT`,
    `TD_ACTION_WORKSPACE_PREV` + `td_action_name`/`td_action_parse`
  - `td_key_parse` (ชื่อคีย์: a–z/0–9/print/pgup/pgdn/super/space/tab/enter/esc,
    ไม่สนตัวพิมพ์), `td_chord_parse` ("super+a", "ctrl+space", "super+shift+s",
    "print"; ปฏิเสธ "+a"/"a+"/"a++b"/"a+b"/modifier เปล่า), `td_keymap_parse`
    (ตาราง `chord = action` แบบ `key = value`, `#` comment, atomic replace)
- `libtd-widget/tests/test-keymap.c` (ต่อยอด): 6 default bindings, exact-chord,
  add/replace, action round-trip, key/chord parse + rejections, keymap_parse
  (valid/replace/malformed-atomic/clear)
- รัน `libtd-widget` tests 5 ครั้ง: 28 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **90 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **90/90 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูกกับ `libtd-config` (store จริง) และยังไม่ส่ง action ไปยัง
compositor; ยังเป็น pure model

## ผลส่งมอบ (Deliverables)

- `td-settingsd` + `td-settings` + schema config
- ตาราง shortcut ↔ ค่า config

## เกณฑ์ผ่าน (Definition of Done)

- [~] shortcut ชุดเดิมทำงานครบ (เทียบกับ `gnome.sh` ปัจจุบัน) — shell อ่าน keymap จาก config store (`shortcut-<action>`) และ dispatch จริง: Super tap→Overview, Super+A→Control Center, Super+C→launch TMC, Super+L→lock, Super+PgUp/PgDn→สลับ workspace ของ compositor; **Print/screenshot ไม่อยู่ในแผน (D13)**; QEMU: `PASS shortcut-overview/control-center`, lock gate, `workspace-switch`
- [~] ค่าตั้งค่าคงอยู่หลัง logout/reboot — Settings UI (`td-settings --ui`) เขียน `/etc/tmos/td-shell.conf` ผ่าน `td-config_save` และ shell live-reload; พิสูจน์ใน QEMU (`animations = false` หลัง Space); ยังไม่ได้ทดสอบ reboot จริง (image สร้างใหม่ทุก gate)
- [ ] Media keys ปรับเสียง/ความสว่าง + OSD ทำงาน
- [~] panels ที่เปิดใช้งานได้จริง (Wi-Fi เชื่อมต่อ, Mouse ปรับได้) — แสดง/toggle panel registry ได้จริงและ persist (`panel-<id>`), แต่ Wi-Fi/Mouse ยังเป็น registry placeholder ไม่มี backend/polkit

## การทดสอบ/หลักฐาน (Tests & evidence)

- unit: config round-trip + migration, shortcut dispatch
- hardware: media keys จริงบน AMD/Intel

## ความเสี่ยง (Risks)

| ความเสี่ยง | บรรเทา |
|---|---|
| schema เปลี่ยนแล้วค่าผู้ใช้หาย | ทำ migration ตั้งแต่วันแรก |
| shortcut ชนกับ client (TMB) | ทดสอบกับ Chromium keymap |
