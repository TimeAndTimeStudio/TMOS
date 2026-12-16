# TD Phase M4 — Shell UI (ธีม apps + Control Center)

สถานะ: กำลังทำ (slice 2 = real top-bar panel + clock/indicators; slice 16 — theme tokens "apps" 4.6.1 + Control Center state 4.6.3 + app-grid allowlist model + shell chrome state/นาฬิกา 12h Asia/Bangkok + OSD เสียง/ความสว่าง + keymap/Super-tap + screenshot UI + widget set (button/toggle/slider/list/popup/entry) + calendar month grid + app-grid layout/search + theme control colours + overlay layout + en/th UI strings + app registry/launch, pure model ใน `libtd-widget`)
อ้างอิง: แผนหลักข้อ 4.6 (สเปกหน้าตา) · [README เฟส](README.md) · ต่อจาก [M3](M3-scene-wm.md)

## เป้าหมาย (Goal)

สร้าง shell ที่ **หน้าตาเหมือน GNOME + extension ปัจจุบัน** ตามสเปกข้อ 4.6.1–4.6.3 และเปิดแอป TM* จาก app grid ได้

## ขอบเขต (In scope)

- `td-shell` เป็น Wayland client (layer-shell) + scene ของตัวเอง
- **Theme tokens** ตามตาราง 4.6.1 (radius 0, โทน `#101010`/`#171717`/`#1a1a1e`, accent `#ff8a1e`, ไม่มีเงา, Kanit)
- **Top bar** ซ่อนปกติ แสดงตอน Overview, ไม่มีปุ่ม Activities (4.6.2)
- **Overview**: เปิดด้วย Super, blur radius 60, ซ่อน workspace thumbnails
- **App grid + dash**: อ่าน allowlist `/etc/tmos/app-grid.conf` (`mode=allowlist|all`)
- **Control Center (Super+A)** 4.6.3: quick toggles, slider เสียง/ความสว่าง, Wi-Fi (NM), dark-mode toggle, clock tile (กดไม่ได้), power modal แยก 380px
- **OSD** เสียง/ความสว่าง (โทน apps)
- **Screenshot UI** (Print) เหลี่ยม accent ส้ม

## ไม่รวม (Out of scope)

- config store/settings daemon (M5) — ใช้ค่าคงที่ชั่วคราวได้
- lock/greeter (M6), tray/portal/audio (M7)
- ระบบแจ้งเตือน (ไม่มี — MOD2)

## สิ่งที่ต้องมีก่อน (Prerequisites)

- M3 ผ่าน (layer-shell/scene/decoration)
- `libtd-text` render Kanit ได้ (en/th)

## งาน (Tasks)

- [~] widget set: button, toggle, slider, list, entry, popup, modal ตามธีม apps — model ครบชุด: button/toggle/slider/list + popup/modal (`td-widgets.c`) + entry พร้อม caret แบบ UTF-8 (`td-entry.c`); สีตามธีมจาก `td_theme_control` (`td-theme.c`); ยังไม่มีการวาด widget
- [~] top bar + clock/calendar (12h, Asia/Bangkok) — **panel จริงแล้ว** (`td-shell --panel`: layar-shell TOP + exclusive, วาดพื้นธีม/จุดสถานะ/นาฬิกา bitmap 12h UTC+7; ดู slice 1–2); state + clock model (`libtd-widget/src/td-shellstate.c`: Overview/top-bar visibility 4.6.2, blur 60, thumbnails hidden; `td_clock_*` 12h Bangkok + civil date/month name) + calendar month grid (`libtd-widget/src/td-calendar.c`); ยังไม่มีการวาด top bar/calendar widget
- [~] Overview scene + blur 60 + ซ่อน thumbnails — state 4.6.2 (`td_shellstate_*`: สลับ Overview, top bar โผล่เฉพาะตอนเปิด, blur 60, thumbnails ซ่อน); ยังไม่มี scene/blur จริง
- [~] app grid + dash + search + allowlist จาก `app-grid.conf` — allowlist model (`libtd-widget/src/td-appgrid.c`: parse `mode=allowlist|all` + `allow`, `td_appgrid_allows`) + layout/search model (`libtd-widget/src/td-grid.c`: `td_str_icontains` + `td_grid` centred cell grid + hit) + registry/launch (`libtd-widget/src/td-apps.c`: register/lookup/filter/exec); ยังไม่มี UI/grid/search widget จริง
- [~] Control Center + power modal — state model (`libtd-widget/src/td-cc.c`: Super+A toggle open/close, quick toggles, volume/brightness sliders, แยก power page); ยังไม่มี UI/การวาด
- [~] OSD + Screenshot UI — OSD state (`libtd-widget/src/td-osd.c`); screenshot UI state (`td-screenshot.c`: full/region, drag/clamp, default filename Bangkok); ยังไม่มีการวาด OSD/screenshot และยังไม่ capture จริง
- [~] keybinding Super (overview) และ Super+A (Control Center) — keymap + Super-tap (`libtd-widget/src/td-keymap.c`: `td_keymap_default` Super+A→CC, Super+L→lock, Print→screenshot; `td_super_tap` tap→overview); ยังไม่ผูกกับ event จริง
- [x] **UI อังกฤษเท่านั้น (D14, 2026-12-16)** — ไม่มีปุ่มสลับภาษาใน Settings, ไม่วาดข้อความไทย; ภาษาไทยเหลือเฉพาะ keyboard layout; ตาราง `td-i18n` ยังอยู่ในไลบรารีแต่ UI ไม่เรียก (เดิม plan N2 = en/th สลับได้ ถูกแทนที่)
- [ ] เทียบภาพกับ GNOME จริงทีละหน้าจอ

## ผลส่งมอบ (Deliverables)

- `td-shell` ที่ใช้งานได้จริงตามสเปก
- visual snapshot สำหรับเทียบ (แต่ละหน้าจอ)

## เกณฑ์ผ่าน (Definition of Done)

- [ ] ธีมตรงข้อ 4.6.1 (radius 0, palette, ไม่มีเงา) — ตรวจด้วยภาพเทียบ
- [ ] top bar ซ่อน/แสดงตาม Overview ถูกต้อง
- [x] Super/Super+A ทำงาน — Super tap เปิด/ปิด Overview, Super+A toggle Control Center ผ่าน keymap ที่อ่านจาก config; พิสูจน์ใน QEMU full image (`PASS shortcut-overview`, `PASS shortcut-control-center`, `docs/td/evidence/qemu-shortcuts-2026-12-15.log`)
- [ ] เปิดแอป TM* จาก app grid ได้
- [~] plaintext ภาษาอังกฤษแสดงถูก — Thai UI ถูกถอดตาม D14 (เหลือเฉพาะ keyboard layout) จึงไม่ต้องใช้ฟอนต์ไทยบนจอ

### หลักฐานที่ทำแล้ว (slice 16 — app registry + launch)

เพิ่มทะเบียนแอป + มุมมองที่กรองแล้ว + คำสั่ง launch (ตาม 4.6: เปิดแอป TM* จาก app
grid) เป็น pure model — ผูกกับ allowlist (slice 3) และ search (slice 12)

- `libtd-widget/src/td-apps.c` (ใหม่) + API ใน `td-widget.h`: `td_apps` +
  `create/destroy/clear`, `td_apps_add` (id จำเป็น; name/exec ได้ NULL, id ซ้ำ =
  แทนที่), `count`, `id_at`/`name_at`/`exec_at`, `find` (index หรือ -1),
  `name` (คืนชื่อ, ถ้าว่างคืน id), `td_apps_filter` (กรองด้วย allowlist + query,
  เขียน index ลง buffer + total count), `td_apps_launch` (คืน exec หรือ NULL)
- `libtd-widget/tests/test-apps.c` (ใหม่): add/lookup/replace, name fallback,
  filter (all/query/allowlist/max เล็กกว่า), launch + no-exec, clear และ
  validation ครบ
- รัน `libtd-widget` tests 5 ครั้ง: 28 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **90 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **90/90 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มีการโหลด `.desktop` จริง, ไม่ได้ spawn process จริง (ทำโดย
compositor), ยังไม่มีการวาดไอคอน/ชื่อ

### หลักฐานที่ทำแล้ว (slice 15 — en/th UI strings)

เพิ่มตาราง string สองภาษา (อังกฤษ/ไทย) ตามแผน §5 — UI ของ TD มีแค่ 2 ภาษานี้
สลับผ่าน Settings ค่าเริ่มต้น en ไม่ใช้ gettext

- `libtd-widget/src/td-i18n.c` (ใหม่) + API ใน `td-widget.h`:
  - `td_lang` (en/th), `td_lang_default` (= en), `td_lang_code` ("en"/"th"),
    `td_lang_parse` (รับ "en", "en_US", "en-US", "en.UTF-8", "th-TH" ฯลฯ โดยดู
    primary subtag, ไม่สนตัวพิมพ์)
  - `td_string` (17 คีย์: overview/control-center/apps/search/wifi/bluetooth/
    dark-mode/dnd/airplane/volume/brightness/power/log-out/restart/power-off/
    cancel/screenshot), `td_tr(lang, id)` (fallback en, NULL เมื่อ lang/id ผิด)
  - `_Static_assert` ตรวจว่าตารางครอบทุก id
- `libtd-widget/tests/test-i18n.c` (ใหม่): default/codes, parse (valid + reject),
  ทุก id มี string ทั้งสองภาษาและต่างกัน, spot checks (Wi-Fi→ไวไฟ, Power Off→
  ปิดเครื่อง, Brightness→ความสว่าง) + validation
- รัน `libtd-widget` tests 5 ครั้ง: 27 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **89 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **89/89 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มีการ render ข้อความด้วยฟอนต์ Kanit จริง, ยังไม่ผูกการสลับภาษา
กับ Settings (M5), ตารางยังเล็กและ hardcode

### หลักฐานที่ทำแล้ว (slice 14 — overlay layout)

เพิ่มโมเดลตำแหน่งของ surface ลอยบนจอ (Control Center/OSD/power modal) ตาม
4.6.2/4.6.3 เป็น pure geometry — ใช้ร่วมกับ `td_popup_rect` (slice 9)

- `libtd-widget/src/td-layout.c` (ใหม่) + API ใน `td-widget.h`:
  - `td_layout_top_right` (Control Center: ใต้ panel + margin จากขอบขวา/บน,
    clamp ไม่ให้หลุดจอ)
  - `td_layout_bottom_center` (OSD: กึ่งกลางล่าง + margin)
  - `td_layout_power_modal` (380px กว้าง [TD_CC_POWER_MODAL_W], สูง = rows*
    TD_CC_POWER_ROW_H + 2*TD_CC_POWER_PAD, กึ่งกลางจอ) + ค่าคงที่
    `TD_CC_POWER_ROW_H=56`, `TD_CC_POWER_PAD=12`
- ตรวจ: top-right (panel 32/0, clamp เมื่อกว้างเกิน), bottom-center (clamp),
  power modal 3 แถว (380×192, กึ่งกลาง), 0 แถว (สูง 24)
- `libtd-widget/tests/test-layout.c` (ใหม่): ทุก helper + clamp + validation ครบ
- รัน `libtd-widget` tests 5 ครั้ง: 26 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **88 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **88/88 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มีการวาด/จองพื้นที่ panel จริง, ยังไม่มี multi-monitor offset,
ยังไม่มี RTL

### หลักฐานที่ทำแล้ว (slice 13 — theme control colours)

เพิ่มตัวแก้สี (colour resolver) ที่แปลง (control, state) → สี fill/border/text จาก
ธีม apps เป็น pure function ให้ layer วาดใช้แหล่งเดียว ตาม 4.6.1/4.6.3

- `libtd-widget/src/td-theme.c` + API ใน `td-widget.h`:
  - `td_ui_state` (normal/hover/pressed/disabled/selected)
  - `td_control` (button/toggle/slider/list-row/cc-tile/cc-slider/power-row/panel)
  - `td_ui_colors` (fill/border/text, canonical 0xRRGGBBAA)
  - `td_theme_control(t, control, state, out)` → TD_OK/TD_ERR_INVALID
- mapping หลัก: button hover=`#26262c`, pressed=`#292929`, selected=accent;
  toggle off=elevated+muted / on=accent+on-accent / pressed=accent-active;
  slider pressed มีขอบ accent, selected = ส่วนที่เติม (accent); list-row selected
  = `#ff7900`; cc-tile/cc-slider ใช้ `#1a1a1e`; power-row ส้ม `#ff8a1e`
  (hover `#ff9f3f`, active `#e26e00`); panel = `#101010`
- `libtd-widget/tests/test-theme.c`: เพิ่มการตรวจ resolver ครบทุก control × state
  ที่สำคัญ + validation (NULL/out-of-range)
- รัน `libtd-widget` tests 5 ครั้ง: 25 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **87 tests** (เพิ่ม assertion ไม่เพิ่มไฟล์),
  `check-deps: OK (21 artifacts, allow-ABI only)`; `make asan`: **87/87 PASS**
  ไม่มี leak

หมายเหตุ: ยังไม่มีการวาดจริง, ยังไม่มี gradient/animation (สเปกห้าม), ยังไม่มี
light theme

### หลักฐานที่ทำแล้ว (slice 12 — app-grid layout + search)

เพิ่มโมเดล layout ของ app grid และ dash (รวมถึง Overview cards) พร้อม search
เป็น pure model — วาง cell ขนาดเท่ากันในพื้นที่สี่เหลี่ยม กึ่งกลางทั้งสองแกน
และค้นหาแบบ substring ไม่สนตัวพิมพ์ (ASCII)

- `libtd-widget/src/td-grid.c` (ใหม่) + API ใน `td-widget.h`:
  - `td_str_icontains` (ค้นหา ASCII ไม่สนตัวพิมพ์, needle ว่าง match ทุกอย่าง)
  - `td_grid` + `create/destroy`, `set_area` (x/y/w/h), `set_cell` (cell_w/
    cell_h/gap), `set_count`, `columns` (คำนวณจาก area/cell/gap, ≥1 เมื่อ valid),
    `rows` (ceil), `count`, `cell_rect` (กึ่งกลางทั้งแกน, `TD_ERR_NOTFOUND` เมื่อ
    i ≥ count), `hit` (คืน index หรือ -1 เมื่ออยู่นอก/gap/cell เกิน count)
- พฤติกรรมสำคัญ: cell กว้างกว่าพื้นที่ → ยังได้ 1 คอลัมน์; hit ในช่องว่าง (gap)
  หรือ margin หรือ trailing empty = -1
- `libtd-widget/tests/test-grid.c` (ใหม่): search (case/substring/empty/NULL/
  near-miss), grid 20 cells (columns=7, rows=3, cell rects กึ่งกลาง 20 px margin,
  hit ในช่อง/gap/ขอบ/trailing empty), single-column case (cell กว้างกว่า area),
  empty grid และ validation ครบ
- รัน `libtd-widget` tests 5 ครั้ง: 25 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **87 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **87/87 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มีการวาด grid cell/ไอคอน/ชื่อแอป, ไม่มี fuzzy/Unicode search,
ไม่มีการโหลด `.desktop` จริง และไม่มี cursor/selection ด้วยคีย์ลูกศร

### หลักฐานที่ทำแล้ว (slice 11 — calendar month grid)

เพิ่มโมเดลปฏิทินเดือนสำหรับ popover บน top bar (4.6.2) เป็น pure model — ตาราง
6x7 ช่อง, ช่องวันเป็นเลขวันของเดือนและช่องว่างเป็น 0, คำนวณด้วยอัลกอริทึม civil-day
ของ Hinnant และเดือน Bangkok มาจากโมเดลนาฬิกา (slice 4)

- `libtd-widget/src/td-calendar.c` (ใหม่) + API ใน `td-widget.h`: `td_calendar` +
  `create/destroy` (เริ่ม January 1970), `set_month` (month 1..12), `set_from_unix`
  (เดือน Bangkok ผ่าน `td_clock_date_bangkok`), `year`/`month`,
  `next_month`/`prev_month` (wrap ธ.ค.↔ม.ค.), helper ไม่มี state
  `td_calendar_days_in_month` (leap year), `td_calendar_first_weekday`
  (0=อาทิตย์..6=เสาร์), `td_calendar_cell` (วัน 1..31 หรือ 0 padding),
  `td_calendar_rows` (5 หรือ 6 แถว)
- ตรวจ: leap year (2024) / ปกติ (2023) / div-by-400 (2000) / div-by-100 (1900);
  ม.ค. 2022 เริ่มวันเสาร์ = 6 แถว; ม.ค. 2026 เริ่มพฤหัส = 5 แถว; ก.พ. 2024 (leap)
  29 วัน; wrap ธ.ค. 2026 ↔ ม.ค. 2027
- `libtd-widget/tests/test-calendar.c` (ใหม่): days-in-month/leap, first-weekday,
  6x7 grid + padding (ม.ค. 2026/2022, ก.พ. 2024), month navigation + wrap,
  set-from-unix (2026-12-11), และ validation ครบ
- รัน `libtd-widget` tests 5 ครั้ง: 24 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **86 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **86/86 PASS** ไม่มี leak
- แก้บั๊กที่ ASan จับได้ใน `td-entry.c` (slice 10): buffer ใหม่จาก `realloc` ไม่ได้
  zeroed ทำให้ insert ครั้งแรกคัดไบต์ terminator ที่ไม่ init — ใส่ `e->text[0]='\0'`
  ก่อน shift

หมายเหตุ: ยังไม่มีการวาดปฏิทิน/highlight วันนี้, ไม่มี locale en/th, ไม่มี
event จริง

### หลักฐานที่ทำแล้ว (slice 10 — widget set: entry / UTF-8 caret)

เพิ่ม entry (ช่องข้อความบรรทัดเดียว) เป็น pure model สำหรับ search/login/polkit —
caret เลื่อนเป็น code point แบบ UTF-8 (backspace ไม่ตัดกลางตัวอักษรหลายไบต์) และ
mask รหัสผ่านได้

- `libtd-widget/src/td-entry.c` (ใหม่) + API ใน `td-widget.h`: `td_entry` +
  `create/destroy`, `set_rect`/`rect`/`hit`, `set_focus`/`focused`,
  `insert` (UTF-8 ที่ caret, caret เลื่อนตาม), `backspace`/`delete` (ลบทั้ง code
  point), `move_caret` (เป็น code point), `set_caret` (clamp + snap ลงขอบเขต),
  `caret`, `text`, `length` (ไบต์), `codepoints`, `clear`, `set_password`/
  `is_password`, `display` (รหัสผ่าน = `*` ต่อ code point)
- `libtd-widget/tests/test-entry.c` (ใหม่): ASCII edit (insert/backspace/delete/
  no-op/clamp), UTF-8 (ก = 3 ไบต์ 1 code point, backspace ลบทั้งตัว, mixed "aกb",
  snap caret), password mask + buffer เล็กไป, และ validation ครบ
- รัน `libtd-widget` tests 5 ครั้ง: 23 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **85 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **85/85 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มีการวาด entry/caret จริง, ยังไม่ผูกคีย์บอร์ด/IME, ไม่มี selection,
clipboard หรือ wrap (จะทำตอนผูก shell/event loop)

### หลักฐานที่ทำแล้ว (slice 9 — widget set: list + popup/modal)

เพิ่ม list (แถวสูงเท่ากัน) และการวาง popup/modal ลงใน `td-widgets.c` ต่อจาก
button/toggle/slider

- list: `td_list` + `create/destroy`, `set_rect`/`rect`, `set_rows` (count+row_h),
  `rows`, `row_h`, `visible_rows` (floor), `row_rect` (clip แถวสุดท้ายท้าย list,
  `TD_ERR_NOTFOUND` เมื่อเกินขอบเขต/หลุดจอ), `hit_row` (คืน index หรือ -1)
- popup/modal: `td_popup_rect` (จัดกลาง parent), ค่าคงที่ `TD_CC_POWER_MODAL_W=380`
  (power modal กว้าง 380px ตาม 4.6.3)
- `libtd-widget/tests/test-widgets.c`: เพิ่ม `test_list` (visible/clip/hit/over-
  bounds + validation) และ `test_popup` (centering odd remainder, 380px, validation)
- รัน `libtd-widget` tests 5 ครั้ง: 22 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **84 tests** (เพิ่ม assertion ไม่เพิ่มไฟล์),
  `check-deps: OK (21 artifacts, allow-ABI only)`; `make asan`: **84/84 PASS**
  ไม่มี leak

หมายเหตุ: ยังไม่มี entry widget และยังไม่มีการวาด list/popup ด้วยธีม

### หลักฐานที่ทำแล้ว (slice 8 — widget set: button/toggle/slider)

โมเดล widget พื้นฐานสำหรับ shell controls ตามธีม apps (เหลี่ยม ไม่มีเงา) เป็น pure
geometry + interaction — hit-test เป็น half-open (ขวา/ล่างไม่รวม) ตรงกับพิกัด pointer

- `libtd-widget/src/td-widgets.c` (ใหม่) + API ใน `td-widget.h`:
  - `td_rect_contains` (hit-test)
  - button: `td_button` + `create/destroy`, `set_rect`/`rect`, `set_enabled`/`enabled`,
    `set_hover`, `state_of` (`td_button_state` NORMAL/HOVER/PRESSED/DISABLED),
    `press`, `release` (คืน 1 เมื่อ activate: PRESSED + ปล่อยในปุ่ม)
  - toggle: `td_toggle` + `create/destroy`, `set_rect`/`rect`, `set_on`/`on`,
    `hit`, `click` (สลับเมื่อโดน, คืนสถานะใหม่)
  - slider (0..100 เหลี่ยม): `td_slider` + `create/destroy`, `set_rect`/`rect`,
    `set_value`/`value` (clamp), `value_at` (x→ค่าปัดเศษ), `set_from_x`,
    `thumb_rect` (travel ภายใน [x, x+w-thumb]), `hit`; `TD_SLIDER_THUMB_W=12`
- พฤติกรรมสำคัญ: hover ไม่ยกเลิก press; press ในปุ่ม-ปล่อยนอก = ไม่ activate;
  ปุ่ม disabled รับไม่ได้ทั้ง press/hover; toggle/slider clamp; thumb หดเมื่อ track
  แคบกว่า thumb
- `libtd-widget/tests/test-widgets.c` (ใหม่): rect contains (ขอบ inclusive/
  exclusive, zero, NULL), button (hover/press/release/disabled/enable + validation),
  toggle (hit/click/outside/set_on), slider (mapping/border/clamp/thumb/track แคบ/
  hit) + validation ครบ
- รัน `libtd-widget` tests 5 ครั้ง: 22 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **84 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **84/84 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี list/entry/popup/modal, ยังไม่มีการวาด widget ด้วยธีม (มีแต่
geometry/state), ยังไม่ผูก pointer event จริง และยังไม่รวม typography/label

### หลักฐานที่ทำแล้ว (slice 7 — screenshot UI state)

โมเดล UI จับภาพหน้าจอ (Print) ตาม 4.6.6 เป็น pure state — จับทั้งจอหรือเลือกเป็น
region ที่ลากเอง (rect normalize + clamp กับจอ) โทน apps เหลี่ยม accent ส้ม

- `libtd-widget/src/td-screenshot.c` (ใหม่) + API ใน `td-widget.h`:
  `td_shot_mode` (full/region), `td_screenshot` + `create/destroy`,
  `td_screenshot_begin` (w/h/mode), `td_screenshot_drag` (normalize+clamp),
  `td_screenshot_active`, `td_screenshot_mode`, `td_screenshot_rect`,
  `td_screenshot_confirm` (empty → `TD_ERR_INVALID` และยัง active), `cancel`,
  `td_screenshot_default_name` (ชื่อไฟล์เวลา Bangkok ผ่านโมเดลนาฬิกา slice 4)
- region เริ่มเป็นทั้งจอ; drag กลับทาง normalize เหมือนกัน; ลากเกินขอบถูก clamp;
  เลือกพื้นที่ 0 จะ confirm ไม่ผ่าน; full mode ไม่สนใจ drag
- `libtd-widget/tests/test-screenshot.c` (ใหม่): full lifecycle, region drag/
  normalize/clamp, zero-area, confirm-after-fix, cancel, no-op drag เมื่อ inactive,
  default filename (07:00:00 และ 08:34:12 Bangkok), buffer เล็กไป, และ validation ครบ
- รัน `libtd-widget` tests 5 ครั้ง: 21 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **83 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **83/83 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มีการวาด overlay เลือกพื้นที่/กรอบส้ม จริง, ไม่ได้ capture พิกเซล
หรือเขียนไฟล์ PNG จริง (ต้องรอ compositor + encoder) และยังไม่ผูก Print key จริง

### หลักฐานที่ทำแล้ว (slice 6 — keymap + Super-tap)

โมเดลการผูกคีย์ของ shell ตาม 4.6.2/4.6.3 เป็น pure model — Super+A เปิด
Control Center, Super+L ล็อก, Print จับภาพ และ "Super tap" (กด-ปล่อย Super
โดยไม่มีปุ่มอื่นคั่น) สลับ Overview

- `libtd-widget/src/td-keymap.c` (ใหม่) + API ใน `td-widget.h`:
  - `td_mod` (SHIFT/CTRL/ALT/SUPER), keycode evdev (`TD_KEY_*`), `td_action`
    (none/overview-toggle/control-center/lock/screenshot), `td_keymap` +
    `create`/`default`/`destroy`, `td_keymap_add` (ผูก/แทนที่), `td_keymap_lookup`
    (ตรงทั้ง mods+keycode), `td_keymap_count`, `td_action_name`
  - `td_super_tap` + `create`/`destroy`, `press`, `other` (ปุ่มอื่นกดคั่น → ไม่ใช่
    tap), `release` (คืน 1=เป็น tap, 0=ไม่ใช่), `active`
- ใช้ keycode แบบ evdev (ตาม `libtd-input`) ไม่ใช่ XKB keysym
- `libtd-widget/tests/test-keymap.c` (ใหม่): default 3 binding, lookup ตรงเป๊ะ
  (mods/keycode ผิด = none), add/replace, empty map, action names, และ super-tap
  (tap, tap ซ้ำ, chord, release ไม่มี press, cancelled แล้วสะอาด) + validation ครบ
- รัน `libtd-widget` tests 5 ครั้ง: 20 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **82 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **82/82 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก map นี้กับ event ของ libtd-input/seat จริง, ไม่มีคีย์บอร์ด
ต่อพ่วงจริง และยังไม่มีแนวคิด "key repeat"/pressed-state global (ทำตอนผูก event loop)

### หลักฐานที่ทำแล้ว (slice 5 — OSD เสียง/ความสว่าง)

โมเดล OSD (on-screen display) สำหรับการเปลี่ยนเสียง/ความสว่างตาม 4.6 เป็น pure
state — แสดงชั่วคราวแล้ว auto-hide หลัง delay, level ต่อ kind แยกกัน

- `libtd-widget/src/td-osd.c` (ใหม่) + API ใน `td-widget.h`:
  `td_osd_kind` (volume/brightness), `td_osd` + `create/destroy`,
  `td_osd_show` (kind/level/now), `td_osd_step` (ปรับ level ±, clamp, คืนค่าใหม่),
  `td_osd_hide`, `td_osd_visible`, `td_osd_kind_of`, `td_osd_level`,
  `td_osd_level_of`, `td_osd_set_delay`/`td_osd_delay`, `td_osd_tick`,
  `td_osd_kind_name`
- ค่าเริ่มต้น: ซ่อน, volume 50, brightness 70, delay 2s; level clamp 0..100;
  show/step รีเซ็ต timer; `tick` ซ่อนเมื่อครบ delay (นาฬิกาไม่เดินไปข้างหน้า = ไม่ซ่อน)
- `libtd-widget/tests/test-osd.c` (ใหม่): default, show + clamp, level แยกต่อ
  kind, timer (ก่อน/ครบ delay, รีเซ็ตเมื่อ show ใหม่, clock ไม่เดิน), delay ที่ตั้งเอง,
  step (clamp, per-kind), hide, names, และ validation ครบ
- รัน `libtd-widget` tests 5 ครั้ง: 19 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **81 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **81/81 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มีการวาด OSD จริง (มีแต่ state), ยังไม่ผูกปุ่มเสียง/ความสว่างจริง,
ไม่มี screenshot UI (Print) และไม่มีตัวควบคุมเสียง/ความสว่างจริง (M7/audio+backlight)

### หลักฐานที่ทำแล้ว (slice 4 — shell chrome state + นาฬิกา 12h Asia/Bangkok)

โมเดล shell chrome ตาม 4.6.2 (top bar ซ่อนปกติ/โผล่ตอน Overview, ไม่มีปุ่ม
Activities, blur 60, ซ่อน workspace thumbnails) พร้อมนาฬิกา top bar แบบ 12 ชั่วโมง
เขตเวลา Asia/Bangkok (UTC+7 ไม่มี DST) เป็น pure model — ไม่พึ่ง locale/strftime
จึง deterministic และทดสอบได้ไม่มีจอ

- `libtd-widget/src/td-shellstate.c` (ใหม่) + API ใน `td-widget.h`:
  - `td_shellstate` + `create/destroy`, `td_shellstate_toggle_overview` (Super),
    `set_overview`, `overview_open`, `topbar_visible`, `blur_radius` (60 ตอนเปิด,
    0 ตอนปิด), `thumbnails_visible` (0 ตามสเปก)
  - clock: `td_clock_hm12` ("h:mm AM/PM"), `td_clock_bangkok_hm`,
    `td_clock_format_bangkok`, `td_clock_date_bangkok` (ปี/เดือน/วัน + weekday
    0=อาทิตย์), `td_clock_month_name`
- คำนวณวันที่ด้วย Hinnant civil-from-days; ตรวจสอบข้ามปีและ leap day
- `libtd-widget/tests/test-shellstate.c` (ใหม่): overview/top-bar/blur/thumbnails,
  clock format (เที่ยงคืน/เที่ยงวัน/PM, buffer สั้นไป), Bangkok conversion +
  format, civil date (epoch 1970-01-01 พฤหัส, 2026-12-11 ศุกร์, ข้ามปี 2027-01-01,
  leap day 2024-02-29), month names, และ validation ครบ
- พบ/แก้บั๊ก: เทสต์ใหม่ของผมเองใน slice 1–4 เดิม `main` คืน 0 เสมอ ทำให้
  `g_failures` ถูกกลืน (harness ดูแค่ exit code) — แก้ให้คืน 1 เมื่อมี failure
  (แก้ test-theme/test-cc/test-appgrid/test-shellstate) แล้ว rerun ยืนยันยังผ่านจริง
- รัน `libtd-widget` tests 5 ครั้ง: 18 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **80 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **80/80 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มีการวาด top bar/Overview/calendar widget จริง (มีแค่ state +
formatter), ไม่มี timezone database (Asia/Bangkok hardcode +7h), และยังไม่ผูก
ปุ่ม Super/Super+A จริง

### หลักฐานที่ทำแล้ว (slice 3 — app-grid allowlist model)

โมเดลการกรองแอปสำหรับ app grid/dash ตาม `/etc/tmos/app-grid.conf` (line-oriented
`key = value`) เป็น pure model — parse, query และ filter ได้โดยไม่ต้องมีจอหรือไฟล์
`/etc` จริง (caller อ่านไฟล์เองแล้วส่งข้อความเข้ามา)

- `libtd-widget/src/td-appgrid.c` (ใหม่) + API ใน `td-widget.h`:
  `td_appgrid_mode` (`TD_APPGRID_MODE_ALL`/`ALLOWLIST`), `td_appgrid`,
  `td_appgrid_create/destroy`, `td_appgrid_parse`, `td_appgrid_mode_of`,
  `td_appgrid_allow_count/allow_at`, `td_appgrid_allows`
- รองรับ `mode = allowlist|all`, `allow = <app-id>` (ซ้ำได้), บรรทัดว่าง, `#`
  comment (รวมแบบ indent), key ที่ไม่รู้จักถูกเมิน (forward-compatible), CRLF,
  บรรทัดสุดท้ายไม่มี newline, ช่องว่างรอบ key/value ถูกตัด
- default (ไม่มี config) = mode ALL (แสดงทุกแอป); allowlist match เป็น
  case-sensitive
- `parse` เป็น atomic: input ผิด (ไม่มี `=`, mode ไม่รู้จัก, `allow` ว่าง) จะคืน
  `TD_ERR_INVALID` โดยไม่ทิ้ง state ครึ่ง ๆ กลาง ๆ (parse ลง scratch grid แล้ว
  commit เมื่อสำเร็จเท่านั้น) — เทสต์เจอบั๊กนี้จริงตอนแรกแล้วแก้
- `libtd-widget/tests/test-appgrid.c` (ใหม่): default, mode all, parse allowlist
  + entries, comment/blank/unknown/ช่องว่าง, replace-on-reparse, CRLF, no trailing
  newline, empty text, malformed 3 แบบ + atomicity, และ argument validation ครบ
- รัน `libtd-widget` tests 5 ครั้ง: 17 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **79 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **79/79 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี app grid/dash/search UI, ยังไม่มีการอ่านไฟล์
`/etc/tmos/app-grid.conf` จริง หรือ enumeration แอปที่ติดตั้งจาก `.desktop`
(จะทำตอนผูก shell) — model นี้แค่ตอบว่า "ควรแสดงแอป id นี้ไหม"

### หลักฐานที่ทำแล้ว (slice 2 — Control Center state)

เพิ่ม state ของ Control Center (Super+A) ตาม 4.6.3 เป็น pure model — เปิด/ปิด,
หน้า power modal แยก, quick toggles และ slider เสียง/ความสว่าง

- `libtd-widget/src/td-cc.c` (ใหม่) + API ใน `td-widget.h`:
  `td_cc_toggle` (wifi/bluetooth/dark-mode/do-not-disturb/airplane),
  `td_cc_slider` (volume/brightness), `td_cc_page` (main/power), `td_cc` และ
  `td_cc_create/destroy`, `td_cc_toggle_open` (Super+A), `td_cc_open`/`close`,
  `td_cc_is_open`, `td_cc_page_of`, `td_cc_open_power`/`close_power`,
  `td_cc_set_toggle`/`toggle_state`, `td_cc_set_slider`/`slider_value`,
  `td_cc_toggle_name`/`slider_name`
- ค่าเริ่มต้น: ปิด, หน้า main, toggle ปิดทั้งหมด, volume 50, brightness 70
  (ค่าชั่วคราว — M5 จะต่อ config store)
- toggle normalize เป็น 0/1; slider clamp 0..100; `close` ออกจาก power page เสมอ;
  `open_power` เปิด CC ด้วยถ้ายังปิด
- `libtd-widget/tests/test-cc.c` (ใหม่): default, Super+A toggle open/close,
  open/close idempotent, power page lifecycle, toggles + independence, slider
  clamp, names, และ argument validation ครบ
- รัน `libtd-widget` tests 5 ครั้ง: 16 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **77 tests** (theme) → **78 tests**, `check-deps:
  OK (21 artifacts, allow-ABI only)`; `make asan`: **78/78 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี UI/การวาดหรือผูกปุ่มจริง, ไม่มี WiFi/NetworkManager และไม่มี
การเปลี่ยนธีมจริงเมื่อ dark-mode toggle (M5/M7)

## การทดสอบ/หลักฐาน (Tests & evidence)

- ภาพ screenshot เทียบกับ GNOME + extension ปัจจุบัน
- unit: allowlist parsing, control center state, popup lifecycle

### หลักฐานที่ทำแล้ว (slice 1 — theme tokens "apps")

วางรากธีมของ shell/UI ตามสเปก 4.6.1 เป็น pure model ใน `libtd-widget` (ไม่มีจอก็
ทดสอบได้) ให้ widget ทุกตัวดึงสี/มุมจากที่เดียวกัน

- `libtd-widget/src/td-theme.c` (ใหม่) + API ใน `td-widget.h`
  (`td_theme_color` 19 token, `td_theme`, `td_theme_default`, `td_theme_color_name`,
  `td_theme_color_valid`, `td_theme_is_flat`)
- ค่าตรงสเปก: panel `#101010`, menu `#171717`, elevated/cc-surface `#1a1a1e`,
  hover `#26262c`/`#292929`, cc-bg `#0e0e11`, border `#2c2c32`/`#303030`, text
  `#f1f1f4`/`#eee`, muted `#9c9ca6`/`#aaa`, error `#ff8b72`, accent `#ff8a1e`,
  selection `#ff7900`, accent-hover `#ff9f3f`, accent-active `#e26e00`,
  on-accent `#000000`; `radius=0`, `border_width=1`, `shadows=0`, `animations=0`
- สีเก็บเป็น canonical `0xRRGGBBAA` (ตรงกับ `td_vkcomp_frame_pixel` จะได้เอาไปวาดต่อได้)
- `libtd-widget/tests/test-theme.c` (ใหม่): palette ตรงทุก token, ทุก token
  defined+opaque, ชื่อ token, validation, `is_flat` (radius/shadows/animations
  ผิด = 0, NULL = 0)
- รัน `libtd-widget` tests 5 ครั้ง: 15 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **77 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`; `make asan`: **77/77 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี widget/หน้าจอที่ใช้ token เหล่านี้, ไม่มี token ฟอนต์
(Kanit/JetBrains Mono) หรือ spacing/typography ในโมเดลนี้ (จะเพิ่มตอนทำ widget)

## ความเสี่ยง (Risks)

| ความเสี่ยง | บรรเทา |
|---|---|
| ธีม shell ซับซ้อน (selector เยอะ) | สรุปเป็น token + widget มาตรฐาน |
| Thai shaping ใน shell | พึ่ง `libtd-text` (M0/M4 พร้อมกัน) |

### หลักฐานที่ทำแล้ว (slice 15 — idle-stop panel clock + input flush)

- `td-shell --panel`: panel clock หยุด repaint ทุกวินาทีเมื่อเปิด Overview และ
  idle ≥ 5 s (ค่า `last_sec` ค้าง ทำให้กลับมา repaint ทันทีเมื่อมี input);
  event loop เปลี่ยนเป็น `wl_display_prepare_read` + `poll` +
  `wl_display_read_events` + `wl_display_dispatch_pending`
- `libtd-wayland`: input entry points (`seat_key`, `pointer_motion`,
  `pointer_button`) flush clients ก่อนคืนค่า — จำเป็นเพราะ reactor เป็น
  nested epoll ที่ตื่นเมื่อ client มี activity เท่านั้น; ถ้า panel หยุด
  commit แล้วมี input แบบ scripted (ไม่มี fd) event จะค้างไม่ถึง client
- เทสต์: หลัง idle >5 s บันทึก commit count, ปั๊ม 150 รอบ **composite ทุก
  รอบ** (compositor ปล่อย buffer ตอน composite เท่านั้น) แล้วยืนยันว่า count
  ไม่เปลี่ยน; กด Shift แล้ว count ต้องเพิ่มภายใน ~1 s
- fixture: `td-shell` 36 PASS ×5; `make verify` exit 0: 27 modules,
  **231 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m4-clock.log`): `visible=4`,
  `chromium gate: PASS (… real .desktop apps, launched app)`,
  `latency PASS`, `integration PASS (fds stable)`

หมายเหตุ: ตอน idle จะไม่มีการ commit จาก panel เลย แต่ caret/clock กลับมาทันที
เมื่อมี input; ยังไม่มีตัวนับ idle สำหรับจอปิด (blank) — อยู่ใน M5 policy

### หลักฐานที่ทำแล้ว (slice 14 — idle-stop caret blink)

- `td-shell --panel`: `note_activity()` จากทุกคีย์/คลิก/ตอนเปิด Overview;
  caret กระพริบเฉพาะเมื่อ idle < 5 s; เมื่อ idle ≥ 5 s จะหยุดกระพริบและ
  บังคับ caret สว่างหนึ่งครั้ง (repaint ครั้งเดียว) จนมี input ใหม่แล้วกลับมา
  กระพริบต่อ
- เทสต์ `td-shell/test-shell-panel`: กด Shift (นับเป็น activity) → ปั๊ม >5 s
  แล้ววัด frame 1.5 s ต้องนิ่ง (ไม่ blink), กด Shift อีกครั้ง → frame เปลี่ยน
  ภายใน ~1 s (blink กลับมา); ยังตรวจ caret/grid/typing/backspace เดิม
- fixture: `td-shell` 36 PASS ×3; `make verify` exit 0: 27 modules,
  **231 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m4-idle.log`): `visible=4`,
  `chromium gate: PASS (… real .desktop apps, launched app)`,
  `latency PASS`, `integration PASS (fds stable)`

หมายเหตุ: ยังไม่หยุด commit อื่นตอน idle (เช่น panel clock) — caret หยุดแล้ว
แต่ panel clock ยังเดินทุกวินาที (ซ่อนใต้ Overview)

### หลักฐานที่ทำแล้ว (slice 13 — blinking caret + grid navigation)

- `td-shell --panel`: caret กระพริบทุก 500 ms (`g_caret_on`, repaint เฉพาะเมื่อ
  เปิด Overview) และลูกศรเลื่อนแบบ grid: ซ้าย/ขวา ±1, ขึ้น/ลง ±columns
  (columns จาก layout เดียวกับที่วาด, clamp 0..count-1); selection ordinal
  (accent) ยังแสดงมุมขวาของช่องค้นหา
- เทสต์ `td-shell/test-shell-panel`: ใช้ **FNV hash ของบริเวณเลขลำดับ** (ไม่ใช่
  ผลรวมสี เพราะ glyph "2" กับ "4" มีจำนวน pixel เท่ากัน) ตรวจ Right → hash
  เปลี่ยน, Down (+2 คอลัมน์) → เปลี่ยน, Up → กลับค่าเดิม; ตรวจ caret กระพริบ
  เอง (frame เปลี่ยนภายใน ~1 s แล้วกลับ); caret เลื่อนหลังพิมพ์; typing/backspace
  ยังผ่าน; ตรวจแบบ poll composite ไม่ใช้ sleep ตายตัว
- fixture: `td-shell` 36 PASS ×5; `make verify` exit 0: 27 modules,
  **231 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m4-blink.log`): `visible=4`,
  `chromium gate: PASS (… real .desktop apps, launched app)`,
  `latency PASS`, `integration PASS (fds stable)`

หมายเหตุ: caret blink ทำให้เกิด commit ทุก ~500 ms ขณะเปิด Overview (ยอมรับได้
แต่ยังไม่มี power-save/idle-stop) และ navigation ยังไม่ข้ามแถวสุดท้ายแบบ 2D เต็ม

### หลักฐานที่ทำแล้ว (slice 16 — card click, Escape, launch status)

- `td-shell --panel`: คลิกการ์ดใน Overview = เลือกการ์ดนั้น, คลิกการ์ดที่เลือก
  อีกครั้ง = เปิดแอป (ใช้ `td_grid` ชุดเดียวกับที่วาดเพื่อ hit test), คลิกพื้นที่ว่าง
  = ปิด Overview; `Escape` ปิด shell surface บนสุด (Overview → calendar → CC)
- status line: เปิดแอปสำเร็จ → `opened <NAME>` (accent), ล้มเหลว →
  `failed: <NAME>` (แดง) แสดงทั้งใน panel (ซ้ายของนาฬิกา) และใน Overview
  (ใต้ช่องค้นหา) นาน 4 s แล้วหายเอง; log `status: ...`
- `libtd-widget` (`td_apps_spawn`): ตรวจ first word ของ Exec ก่อน fork —
  path หรือ PATH lookup ต้อง executable ไม่งั้นคืน `TD_ERR_NOTFOUND`
  (เดิม fork แล้ว child ตายเงียบ 127) → shell syntax/metacharacters ยังปล่อยให้
  `/bin/sh -c` จัดการเหมือนเดิม
- เทสต์: `td-shell/test-shell-panel` เพิ่มคลิกการ์ด (selection hash เปลี่ยน),
  คลิกซ้ำ (launch ล้มเหลวเพราะ Exec `td-tmgit` ไม่มี → พิกเซลแดง),
  `Escape` ปิด Overview; `libtd-widget/test-apps-desktop` เพิ่ม spawn
  validation (missing path/bare name → NOTFOUND, absolute + PATH hit → OK)
- fixture: `td-shell` 36 PASS ×3; `libtd-widget` 39 PASS;
  `make verify` exit 0: 27 modules, **233 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m4-launch6.log`): `launch: beta`, `status: opened BETA`,
  `chromium gate: PASS (… launch status, spawned app ran)`,
  `latency PASS`, `hotplug PASS`, `integration PASS (fds stable)`

หมายเหตุ: gate ก่อนหน้านี้ถือว่า "launched" จาก log เท่านั้น — ตอนนี้บังคับ
marker ของโปรเซสลูกจริง และเพิ่ม `/bin/sh` + `chmod` เข้า initramfs ของ gate
(ก่อนหน้านี้ทั้งคู่ไม่มี ทำให้ Exec จริงไม่เคยรันใน QEMU)

### หลักฐานที่ทำแล้ว (slice 12 — Overview caret + arrow selection)

- `td-shell --panel`: วาดช่องค้นหา (พื้น/ขอบ) + query text + **caret bar** ที่
  ขยับตามความยาวข้อความ; ลูกศรซ้าย/ขวา/ขึ้น/ลงเลื่อน selection แบบ wrap
  (`g_sel`), รีเซ็ตเป็น 0 เมื่อ filter เปลี่ยน, และวาดเลขลำดับ selection
  (accent, scale 2) มุมขวาของช่องค้นหา; การ์ดที่เลือกใช้ขอบ accent
- เทสต์ `td-shell/test-shell-panel`: ตรวจ caret pixel, กด Right แล้ว
  frame checksum เปลี่ยน (repaint selection), เลขลำดับ/ขอบเปลี่ยน, typing
  `git` ยังกรองเหลือการ์ดเดียว และ backspace คืน 6 การ์ด; ใช้ polling
  composite แทน sleep ตายตัวเพื่อกัน race กับ commit ของ panel
- fixture: `td-shell` 36 PASS ×5; `make verify` exit 0: 27 modules,
  **231 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m4-caret.log`): `visible=4`,
  `chromium gate: PASS (… real .desktop apps, launched app)`,
  `latency PASS`, `integration PASS (fds stable)`

หมายเหตุ: caret ยังไม่กระพริบ และ selection ยังเลื่อนเฉพาะ ±1 (ไม่มี grid
navigation ตามแถว/คอลัมน์)

### หลักฐานที่ทำแล้ว (slice 11 — Overview app launch)

- `libtd-widget/src/td-apps-spawn.c` + API: `td_apps_spawn(exec)` ปฏิเสธ
  NULL/ว่าง/>1024, fork + setsid + stdin /dev/null แล้ว
  `execl("/bin/sh","sh","-c",exec)`; child ล้มไม่กระทบ shell
- `td-shell --panel`: Enter/KP_Enter ใน Overview เรียก
  `td_apps_launch()` ของรายการที่กรองแล้ว → `td_apps_spawn()` และ log
  `launch: <exec>`; `--launch-first` สำหรับ QEMU/เดโม
- เทสต์: `libtd-widget/test-apps-desktop` เพิ่ม spawn จริง (คำสั่งเขียน marker),
  invalid cases; `td-shell/test-shell-overview-launch` (ใหม่) รันไบนารีจริงกับ
  catalog 1 แอปที่ Exec เป็นสคริปต์ → ส่ง Enter ทาง seat → marker ถูกเขียน,
  เนื้อหา "launched"
- fixture: `libtd-widget` 38 PASS, `td-shell` 36 PASS;
  `make verify` exit 0: 27 modules, **231 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m4-launch.log`): `apps: loaded=2 visible=2`,
  `launch:` (จาก `--launch-first`), marker `/tmp/td-launched` ถูกสร้าง,
  `chromium gate: PASS (… real .desktop apps, launched app)`,
  `latency PASS`, `integration PASS (fds stable)`

หมายเหตุ: ยังไม่มี caret/เลือกหลายรายการด้วยลูกศร และ Exec ยังไม่ถูกตัด
field code (`%f` ฯลฯ)

### หลักฐานที่ทำแล้ว (slice 10 — Overview search entry (keyboard))

- `libtd-wayland`: layer ที่ขอ keyboard interactivity (OVERLAY/TOP) ได้รับ
  key ก่อน focused window (`td_wl_layer_keyboard_owner`); overview ตั้ง
  `KEYBOARD_INTERACTIVITY_EXCLUSIVE`
- `td-shell --panel`: bind `wl_keyboard`; แปลง evdev keycode→ตัวอักษร
  (ตาราง A–Z/0–9/space), backspace ลบ, เก็บ query ใน `g_query`, ตั้ง dirty
  flag ให้ poll loop repaint grid ด้วย `td_apps_filter` ลง buffer ที่ถูก
  release (สอง buffer สลับ)
- เทสต์ `td-shell/test-shell-panel` (seed catalog กำหนดแน่นอนด้วย
  `TD_APP_DIR=/nonexistent`): พิมพ์ `g i t` → border การ์ดลดลงเหลือ 1 ใบ,
  backspace 3 ครั้ง → กลับเป็น 6 ใบ (นับ pixel border)
- fixture: `td-shell` 35 PASS ×5; `make verify` exit 0: 27 modules,
  **230 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m4-search.log`): `visible=4`,
  `chromium gate: PASS (… real .desktop apps)`, `latency PASS`,
  `integration PASS (fds stable)`

หมายเหตุ: ยังไม่มี cursor/caret ในช่องค้นหา, ไม่มี Enter-to-launch และ
การพิมพ์ยังไม่ได้ผ่าน IME

### หลักฐานที่ทำแล้ว (slice 9 — real .desktop data + Overview filter)

- `libtd-widget/src/td-apps-desktop.c` (+ API): `td_apps_load_dir()` อ่าน
  `*.desktop` จริง (เฉพาะ `[Desktop Entry]` + `Type=Application`, ข้าม
  `NoDisplay`/`Hidden`, เก็บ Name/Exec, id จากชื่อไฟล์) และ
  `td_appgrid_load_file()` อ่าน config `mode/allow` จากไฟล์
- `td-shell --panel`: โหลดแอปจาก `TD_APP_DIR` (หรือ
  `/usr/share/applications` + `/usr/local/share/applications`), allowlist จาก
  `TD_APPGRID_CONF` (default `/etc/tmos/app-grid.conf`), query จาก
  `TD_APP_QUERY`; กรองด้วย `td_apps_filter()` แล้ววาด grid ตามผล; ถ้าไม่พบ
  catalog เลยจะ seed 6 แอปเดิม; log `apps: loaded=N visible=M`
- เทสต์: `libtd-widget/test-apps-desktop` (parse/no-display/link/outside-section,
  allowlist file/error) และ `td-shell/test-shell-overview-data` รันไบนารีจริง
  3 เคส: 2 แอป, allowlist เหลือ 1, query `BET` เหลือ 1
- fixture: `libtd-widget` 38 PASS, `td-shell` 35 PASS;
  `make verify` exit 0: 27 modules, **230 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m4-apps.log`): panel โหลด `.desktop` จริง 2 ไฟล์
  (`apps: loaded=2 visible=2`), `layer: 4 surface(s), visible=4`,
  `chromium gate: PASS (… real .desktop apps)`, `latency PASS`,
  `integration PASS (fds stable)`

หมายเหตุ: ยังไม่มี search box/keyboard input ใน Overview (ใช้ env/flag และ
API filter) และไม่ผูก exec กับ launch จริง

### หลักฐานที่ทำแล้ว (slice 8 — Overview overlay + app grid)

- `td-shell --panel`: เพิ่ม OVERLAY เต็มจอ (`td-shell-overview`, anchor ทุกด้าน,
  size 0 ทุกด้าน, exclusive 0) สร้างจาก `td_shellstate` (open/close) และ
  `td_apps` + `td_grid` — วาด title `OVERVIEW`, `WORKSPACE 1`, การ์ดแอป
  (border 2px, พื้นการ์ด, อักษรแรกสี accent scale 3, ชื่อแอป bitmap)
- เปิดด้วย `--open-overview` หรือคลิกจุดสถานะที่สอง (x 16–26); คลิกที่
  overview ที่เปิดอยู่ = ปิด (overview กิน pointer เต็มจอ); CC ยังอยู่ที่จุดแรก
- เพิ่ม glyph bitmap: B C E G H K L N O R U V %
- เทสต์ `td-shell/test-shell-panel`: คลิกจุดที่สอง → overview map
  (`visible=2`), composite เจอข้อความขาว + สี accent + border การ์ด,
  คลิกที่ overview → unmap (`visible=1`); ผลไม่กระทบ panel/CC/calendar
- fixture: `td-shell` 34 PASS ×5; `make verify` exit 0: 27 modules,
  **228 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m4-ov.log`): `layer: 4 surface(s), visible=4`
  (panel+calendar+CC+overview), `chromium gate: PASS (… + overview)`,
  `latency PASS`, `integration PASS (fds stable)`

หมายเหตุ: app grid ไม่ผูก .desktop จริง/allowlist และยังไม่มี Overview blur/
thumbnail (state มีอยู่ใน td_shellstate)

### หลักฐานที่ทำแล้ว (slice 7 — Control Center interaction)

- `td-shell --panel`: คลิกแถว toggle (y 44+30·i ±16, x 8–300) →
  `td_cc_set_toggle(!state)`; คลิกแถบ slider (y base+10..+26, x 12–288) →
  `td_cc_set_slider((x-12)*100/276)`; หลังเปลี่ยนจะ repaint CC ด้วย
  **สอง buffers สลับ** (เช็ก `released`) แล้ว attach/commit
- เทสต์ `td-shell/test-shell-panel`: คลิก WIFI → ช่อง toggle เปลี่ยนเป็น accent,
  คลิกซ้ำ → กลับเป็นเทา; คลิก volume bar ที่ ~82% → pixel ที่ 84% ของแถบ
  เปลี่ยนเป็น accent (ก่อนหน้าครึ่งเดียวเป็นเทา); ปิด CC ได้เหมือนเดิม
- fixture: `td-shell` 34 PASS ×5; `make verify` exit 0: 27 modules,
  **228 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m4-ccint.log`): `visible=3`, `chromium gate: PASS (…
  calendar + control center)`, `latency PASS`, `integration PASS (fds stable)`

หมายเหตุ: ยังไม่มี power page/drag slider และไม่ผูกค่ากับ config store (M5)

### หลักฐานที่ทำแล้ว (slice 6 — Control Center overlay)

- `td-shell --panel`: คลิกจุดสถานะ (x 6–26) → `td_cc_toggle_open()` และ map
  OVERLAY layer 320×300 (`td-shell-control-center`, anchor TOP|RIGHT,
  margin ใต้ bar, exclusive 0); `--open-cc` เปิดทันทีสำหรับ QEMU
- วาดด้วย bitmap text: title `CC`, toggle 5 แถว (WIFI/BLUETOOTH/DARK/DND/
  AIRPLANE, สี่เหลี่ยม accent เมื่อเปิด) และ slider VOLUME/BRIGHTNESS
  (`<n>%` + แถบ accent ตามค่า)
- เพิ่ม glyph bitmap: B C E G H K L N O R U V %
- เทสต์ `td-shell/test-shell-panel`: คลิกจุดสถานะ → CC map (`visible=2`),
  composite เจอตัวอักษรขาว + pixel accent, คลิกซ้ำ → unmap (`visible=1`),
  exclusive ยัง 28
- fixture: `td-shell` 34 PASS ×5; `make verify` exit 0: 27 modules,
  **228 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m4-cc.log`): `layer: 3 surface(s), visible=3`
  (panel+calendar+CC), `chromium gate: PASS (… calendar + control center)`,
  `latency PASS`, `integration PASS (fds stable)`

หมายเหตุ: ยังไม่มีการคลิก toggle/slider ใน CC (แสดง state อย่างเดียว) และ
ไม่มี power page

### หลักฐานที่ทำแล้ว (slice 5 — calendar month navigation + today highlight)

- `td-shell --panel`: เก็บ `td_calendar` ไว้ทั้งเดือน; ปุ่ม `<`/`>` ใน popover
  (rect 8–34 / 286–312, y 8–28) เรียก `td_calendar_prev_month/next_month`
  แล้ว repaint ด้วย **สอง popover buffers** (เช็ก `released` ก่อนเขียน);
  ไฮไลต์วันนี้ด้วยสี accent `#ff8a1e`
- `libtd-wayland`: layer pointer focus มี `enter`/`leave` จริงต่อ surface
  (`td_wl_pointer.entered_layer`) ทำให้ client แยกได้ว่าคลิกอยู่บน panel หรือ
  popover; เคลียร์ focus เมื่อ layer ถูกทำลาย/ออกนอก layer
- `td-shell/test-shell-panel`: เปิด popover → คลิก next → checksum ช่วง title
  เปลี่ยน, คลิก prev → กลับเดือนปัจจุบันและสแกนเจอ pixel accent (today),
  จากนั้นคลิกที่ panel เพื่อปิด; exclusive ยัง 28
- fixture: `td-shell` 34 PASS ×5; `make verify` exit 0: 27 modules,
  **228 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m4-cal-nav.log`): `visible=2` (panel+popover),
  `chromium gate: PASS (… calendar popover)`, `latency PASS`,
  `integration PASS (fds stable)`

หมายเหตุ: ยังไม่มี keyboard navigation หรือ animation ของ popover

### หลักฐานที่ทำแล้ว (slice 4 — calendar popover)

- `td-shell --panel`: bind `wl_seat`/`wl_pointer`; เก็บ clock hit rect ตอน paint
  แล้วคลิกที่บริเวณนาฬิกาเพื่อ toggle popover; `--open-calendar` เปิดทันที
  (ใช้ใน QEMU gate)
- popover = layer surface ที่สอง (OVERLAY, anchor TOP|RIGHT, 320×240,
  margin top = bar+4, right 8, exclusive 0); วาด month grid ด้วย
  `td_calendar` + bitmap text (title `YYYY-MM`, S M T W T F S, เลขวัน)
- `libtd-wayland`: pointer routing ส่ง motion/button ให้ client ของ
  TOP/OVERLAY layer ที่อยู่ใต้ pointer (ไม่ raise/ไม่เปลี่ยน focus) — ทำให้
  panel คลิกได้จริง; เพิ่ม `td_wl_server_layer_visible_count()` และแก้
  `layer_mapped` ให้นับเฉพาะ transition (ไม่ใช่ทุก commit)
- เทสต์ `td-shell/test-shell-panel`: จำลองคลิก clock → popover map
  (`visible=2`), composite ตรวจ pixel ตัวอักษร grid, คลิกซ้ำ → unmap
  (`visible=1`); exclusive ยัง 28 (popover ไม่จอง)
- fixture: `libtd-wayland` 38 PASS, `td-shell` 34 PASS;
  `make verify` exit 0: 27 modules, **228 tests**, `check-deps: OK (32 artifacts)`
- QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m4-cal2.log`):
  `layer: 2 surface(s), visible=2, exclusive top=24` และ
  `chromium gate: PASS (… panel work area, calendar popover)`,
  `latency PASS`, `integration PASS (fds stable)`

หมายเหตุ: popover เป็นเดือนปัจจุบัน snapshot (ไม่มี prev/next, ไม่มี highlight
วันนี้) และยังใช้ bitmap font

### หลักฐานที่ทำแล้ว (slice 3 — ticking clock, double-buffered panel)

- `td-shell --panel`: เก็บ mapping ของ buffer ไว้และใช้ **สอง buffer สลับกัน**
  (`panel_buffer_create/paint/destroy` + `wl_buffer.release` listener); เมื่อ
  วินาทีเปลี่ยนจะ paint buffer ที่ compositor คืนมา (`released`) แล้ว
  attach/damage/commit — ไม่แก้ buffer ที่ยังถูกอ่าน; ถ้าอีก buffer ยังไม่ถูก
  release จะข้าม tick นั้น
- `libtd-wayland`: `td_wl_server_release_count()` สำหรับตรวจ release path
- `td-shell/test-shell-panel`: หลัง map แล้วปั๊ม loop ~6s → commit เพิ่ม ≥2,
  release เพิ่ม, layer ยัง mapped, แล้ว composite ตรวจ pixel (dot/clock/พื้น)
  เหมือนเดิม
- fixture: `td-shell` 34 PASS ×5; `make verify` exit 0: 27 modules,
  **228 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m4-tick.log`): `panel up (1280x24, exclusive 24)`,
  `work area: top=24`, `chromium gate: PASS (… panel work area)`,
  `latency gate: PASS`, `cursor: shape 1 (sprite)`,
  `integration gate: PASS (fds stable)`

หมายเหตุ: นาฬิกาเดินรายวินาทีแล้ว แต่ยังไม่มี popover/calendar และยังเป็น
ฟอนต์ bitmap

### หลักฐานที่ทำแล้ว (slice 2 — top-bar widget content)

- `libtd-widget/src/td-bitmap.c` + API ใน `td-widget.h`: ฟอนต์ bitmap 5×7
  (`0-9 : . - A D F I M P T W`), `td_bitmap_text_width`,
  `td_bitmap_text_draw` (BGRA8/clip/scale) และ `td_bitmap_clock_hhmm`
  (UTC offset, 12/24h)
- `td-shell --panel`: ใช้ความกว้างจาก configure (เต็มจอ), วาดพื้นธีม +
  จุดสถานะ accent `#ff8a1e` + neutral และนาฬิกา 12h UTC+7 ชิดขวา
- เทสต์: `libtd-widget/test-bitmap` (glyph pixel/width/clip/clock/invalid),
  `td-shell/test-shell-panel` composite แล้วสแกน pixel เจอ accent dot +
  ตัวอักษรขาว + พื้นหลังธีม
- fixture: `libtd-widget` 37 PASS, `td-shell` 34 PASS;
  `make verify` exit 0: **228 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m4-widgets.log`): `td-shell: panel up (1280x24,
  exclusive 24)`, `work area: top=24`, `chromium gate: PASS (… panel work
  area)`, `latency PASS`, `cursor: shape 1 (sprite)`, `integration PASS`

หมายเหตุ: นาฬิกาเป็น snapshot (ยังไม่ tick รายวินาที) และเป็น bitmap ไม่ใช่ Kanit

### หลักฐานที่ทำแล้ว (slice 1 — top bar panel + work area)

- `td-shell --panel` เป็น Wayland client จริง (TOP layer, exclusive = ความสูง,
  สีธีม) ปิดสะอาดด้วย SIGTERM/SIGINT; `td-shell/module.conf` เพิ่ม
  `pkgconfig = wayland-client`
- `libtd-wayland`: `td_wl_server_set_work_area/_work_area` — หน้าต่างใหม่เริ่ม
  ใต้ panel (work area + cascade); `td-compositor --serve` รวม exclusive zone,
  ตั้ง work area และ log `work area: top=…`
- แก้บั๊ก scaled SHM blit ใน `td_vkcomp` (src extent ต้องแมปตามสเกล ไม่ใช่ dst
  size) + regression `test-vkcomp` 32×24→1280×24 12 รอบ
- เทสต์: `test-wayland-work-area` (y=24), `test-shell-panel` (mapped,
  exclusive, pixel content); QEMU gate มี panel + Chromium พร้อมกันผ่าน
