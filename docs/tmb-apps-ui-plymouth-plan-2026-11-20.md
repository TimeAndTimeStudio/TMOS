# แผนแก้ TMB / Apps UI และ Plymouth handoff

วันที่: 2026-11-20
สถานะ: **build image 19 สำเร็จ — TMB/TMF/KMS RPM ใหม่เข้า image แล้ว**
ปรับล่าสุด: v4 ลงโค้ด TMF horizontal rail, TMB scrollbar/search patch, GNOME extension password/input/menu

### สถานะลงโค้ด

- TMF: เพิ่ม horizontal rail สำหรับ `table-wrap` และ `partition-table-wrap`
- TMB: patch source สำหรับ track click jump (แนวตั้ง+แนวนอน) และคง search icon ขณะพิมพ์
- GNOME extension: password glyph สี่เหลี่ยม + letter spacing, square menu/entry/dialog button
- TMS KMS: ตรวจเฉพาะ active, CRTC-compatible, non-cursor planes ก่อน export
- ยังไม่ build TMB/image ใหม่

## 1) ขอบเขต

งานนี้ครอบคลุม 7 เรื่อง:

1. TMB: คลิกแถบ scrollbar แล้วเลื่อนไปตำแหน่งนั้นทันที
2. Apps ที่มี scrollbar ให้เล็งแล้วกดได้ ทั้ง **แนวตั้งด้านข้าง** และ **แนวนอนที่มีใน TMF**
3. TMB: ช่องค้นหาหายขณะพิมพ์
4. GNOME extension: ช่องรหัสผ่านเปลี่ยนจากจุดกลมเป็นจุดสี่เหลี่ยม และเพิ่มระยะห่าง
5. GNOME extension: ช่อง input เปลี่ยนมุมโค้งเป็นมุมเหลี่ยมให้ตรงธีม Apps/
6. กดแอปบนหน้าจอไม่ทำงาน — ตรวจใน `/home/timeandtime/TMOSa`
7. Live USB ไม่มีจอดำ แต่เครื่องที่ติดตั้งจริงมีจอดำและ logo TMOS ค้างนาน
8. รีดีไซน์กล่องเมนู ช่องใส่ และปุ่ม **เฉพาะ GNOME extension** โดยใช้ธีมเดียวกับ Apps/

### ยืนยันแล้ว — ขอบเขตชัดเจน

- **งาน password / input corners / menu / input / button ทำเฉพาะ GNOME extension เท่านั้น**
- **ไม่แก้ `html.css` ในงานนี้**
  - `third_party/blink/.../html.css` ใช้เฉพาะกรณีช่องเว็บใน TMB
  - ไม่ใช้กับ GNOME Shell เพราะ GNOME Shell ใช้ St/Clutter ไม่ใช่ HTML
  - ถ้าจะแก้ช่องเว็บ TMB ต้องเป็นงานแยกและยืนยันว่าเป็นช่องเว็บจริง
- **ไม่แก้ CSS ของ Apps/** — ใช้เฉพาะเป็น reference ธีม
- **แอปไหนซ่อน scrollbar อยู่แล้ว ไม่ต้องแก้** (TML, TMS และแอปอื่นที่ซ่อนตามดีไซน์)
- **scrollbar แนวนอนใน TMF ต้องทำด้วย** (ตารางไฟล์และ Disk Manager)
- TMC/TMF/TMT/TMSSH/TMB แก้ scrollbar แนวตั้ง; TMF เพิ่มแนวนอน
- TMG code editor/docs เป็น scrollbar ภายในกล่อง ไม่ใช่ระดับแอป → ไม่แก้
- TMB native address field เป็นมุมเหลี่ยมอยู่แล้ว
- TMC/TMF/TMS/TMSSH/TMT เป็นมุมเหลี่ยมอยู่แล้ว
- TML ยังมี `--radius-sm` แต่ **อยู่นอก scope งาน extension-only นี้**; ถ้าต้องแก้ให้แยกงาน Apps

ข้อกำหนด: ห้ามแก้โค้ด/แพ็กเกจ/สร้าง image ในขั้นนี้ ให้สรุปแผนและจุดที่ต้องตรวจก่อน

## 2) ข้อ 1 — TMB คลิก scrollbar แล้วเลื่อนทันที

### สภาพปัจจุบัน

TMB ใช้ Chromium native scrollbar ผ่าน `ui/views/controls/scrollbar/scroll_bar.cc`

- `ScrollBar::OnMousePressed()` → `ProcessPressEvent()`
- `ProcessPressEvent()` เลือก `kPrevPage`/`kNextPage` ตามตำแหน่งคลิก
- `TrackClicked()` เรียก `ScrollByAmount()` และ `repeater_.Start()` ทำให้คลิกค้างแล้วเลื่อนทีละหน้า

ไฟล์ที่เกี่ยวข้อง:

```text
/home/timeandtime/chromium-tmb/src/ui/views/controls/scrollbar/scroll_bar.cc
/home/timeandtime/Documents/EDIT/TMOS/App/TMB/scripts/controls_scrollbars_tmb.sh
```

### แนวทางที่เสนอ

เปลี่ยนการคลิก track (ไม่ใช่ thumb) ให้เลื่อน thumb ไปตรงจุดคลิกทันที:

- คำนวณตำแหน่งจาก `event.y()` หรือ `GetMirroredXInView(event.x())`
- เรียก `ScrollToThumbPosition(position, true)` (จัด thumb ให้อยู่กลางจุดคลิก)
- ไม่เรียก `repeater_.Start()` สำหรับ mouse track click
- คงพฤติกรรมเดิมของ thumb drag และ keyboard/PageUp/PageDown
- พิจารณาแยก mouse กับ touch gesture: touch อาจคง page repeat หรือเปลี่ยนเป็น jump ตามผลทดสอบ

### ไฟล์ที่จะแก้ในอนาคต

- เพิ่มสคริปต์ `App/TMB/scripts/scrollbar_jump_tmb.sh` หรือขยาย `controls_scrollbars_tmb.sh`
- เรียกจาก `App/TMB/scripts/finalize_minimal_tmb.sh` หลัง `controls_scrollbars_tmb.sh`
- เพิ่ม test ตรวจว่า source มี `ScrollToThumbPosition` ใน `ProcessPressEvent` และไม่มี `repeater_.Start()` ใน mouse path

## 3) ข้อ 2 — Apps scrollbar แนวตั้ง + แนวนอน (TMF)

### สิ่งที่พบ

- TMC มี custom scrollbar ของตัวเองที่ขวาสุด:
  - `App/TMC/web/css/style.css` `.custom-scrollbar` กว้าง 10px, thumb 6px
  - `App/TMC/web/js/app.js` `setupScrollbar()` คลิก rail แล้วกระโดดอยู่แล้ว
- TMC ซ่อน native scrollbar ของ `.app-list` แต่ยังมี custom rail ที่กดได้
- TMF/TMT/TMSSH ใช้ native scrollbar บางส่วน
- TMB ใช้ native Chromium scrollbar
- **TML/TMS ซ่อน scrollbar ตามดีไซน์ → ไม่แก้ในงานนี้**

ขอบเขตที่ตกลง: แก้ scrollbar ของแอปที่มีให้กดจริง

- **แนวตั้งด้านข้าง**: TMC/TMF/TMT/TMSSH/TMB
- **แนวนอน**: TMF (ตารางไฟล์ `table-wrap` และตารางพาร์ทิชัน `partition-table-wrap`)
- ไม่แก้แอปที่ซ่อน scrollbar อยู่แล้ว (TML/TMS)

### แนวนอนใน TMF

TMF ใช้ native web scrollbar ซึ่งคลิก track แล้วจะเลื่อนทีละหน้าและ intercept จากหน้าเว็บไม่ได้
แผนคือเพิ่ม horizontal rail ของ TMF เอง:

- ซ่อน native horizontal scrollbar เฉพาะ `.table-wrap` และ `.partition-table-wrap`
- คง native vertical scrollbar ไว้
- rail คลิก track แล้วกระโดดทันที
- ลาก thumb ได้
- รองรับ wheel แนวนอนและ keyboard (Home/End/PageUp/PageDown)
- ใช้ร่วมกันทั้งหน้าตารางไฟล์และหน้า Disk Manager

### แนวนอนในแอปอื่น (ตรวจแล้ว)

**horizontal scrollbar ระดับแอป/ด้านล่างของพื้นที่หลัก: มีเฉพาะ TMF**

- TMF: ตารางไฟล์และตารางพาร์ทิชัน

**ไม่ใช่ horizontal scrollbar ระดับแอป → ไม่แก้ในงานนี้:**

- **TMG**: `#code-editor`, syntax overlay และ `pre` ใน docs
  - เป็น scrollbar ภายในกล่อง editor/docs ไม่ได้อยู่ด้านล่างสุดของหน้าต่างแอป
  - เป็นคนละกรณีกับ scrollbar ด้านข้าง/ด้านล่างของพื้นที่หลัก
- **TMB**: หน้าเว็บที่กว้างกว่าหน้าต่างมี native horizontal scrollbar ภายใน content
  - patch TMB ยังทำทั้งสองแกน แต่ไม่ใช่ scrollbar ระดับ UI ของแอป

มี horizontal แต่ **ซ่อน scrollbar ตามดีไซน์ → ไม่แก้**:

- TMV: `#timeline-panel` (`scrollbar-width:none`, `::-webkit-scrollbar display:none`)
- TML: tab bar และ shell (`*::-webkit-scrollbar display:none`)
- TMG: editor tabs (`scrollbar-width:none`)
- TMF: breadcrumb และ chooser filter row (horizontal แต่ scrollbar ถูกซ่อน)
- TMC/TMS/TMT/TMSSH: ไม่มี horizontal scrollbar ที่มองเห็นใน layout ปกติ

ยังไม่ยืนยันว่า “ขยายหน้าแอป” หมายถึง:
- hover ของการ์ดใน TMC (ตอนนี้เปลี่ยนแค่พื้นหลัง/ขอบ ไม่ scale)
- GNOME Shell window preview ตอนเอาเมาส์ไปใกล้ขอบจอ
- TMB tab hover
- หรือแอปอื่นที่มี `:hover` transform

### แนวทางที่เสนอ

1. ทำ inventory เฉพาะแอปที่มี scrollbar ให้ผู้ใช้เห็น/กดได้
2. กำหนด policy กลาง:
   - scrollbar กว้าง 8–10px
   - thumb เป็นสี่เหลี่ยม
   - hit area อย่างน้อย 12px
   - `z-index` สูงกว่า content และ `pointer-events:auto`
   - ไม่มี `:hover` ของ content ที่ทับพื้นที่ scrollbar
3. TMC: เพิ่ม hit area จาก 10px เป็น 12–14px และตรวจว่า rail อยู่เหนือการ์ด
4. TMF แนวตั้ง: ตรวจว่า native scrollbar ไม่ถูก `overflow` หรือ overlay ของแอปบัง
5. TMF แนวนอน: เพิ่ม rail ใน `App/TMF/web/js/hscroll.js` และติดตั้งใน:
   - `index.html` หลัง `#tableWrap`
   - `disks.html` หลัง `.partition-table-wrap`
   - ซ่อน native horizontal เฉพาะสอง container นี้
6. TMT/TMSSH: ตรวจว่า native scrollbar ไม่ถูก overlay บัง
7. ถ้าอาการ “ขยายหน้าแอป” เกิดจาก GNOME Shell overview ไม่ใช่ CSS ของแอป ให้ตรวจ extension `topbar-appgrid@local` และการ scale/hover ของ window preview
8. **ไม่แตะ TML/TMS** เพราะเป็นแอปที่ซ่อน scrollbar ตามดีไซน์

### ต้องขอหลักฐานเพิ่ม

- ภาพหน้าจอหรือวิดีโอตอนเล็ง scrollbar (ถ้าอาการ “ขยายหน้าแอป” ยังเกิด)
- เกิดเฉพาะขอบขวา/ล่าง หรือทุกด้าน

## 4) ข้อ 3 — TMB ช่องค้นหาหายขณะพิมพ์

### ผู้ต้องสงสัยหลัก

`App/TMB/scripts/orange_tmb.sh` ประมาณบรรทัด 159–178:

```text
if (!GetLocationBarModel()->ShouldDisplayURL() ||
    omnibox_controller_->edit_model()->user_input_in_progress()) {
  location_icon_view_->SetVisible(false);
}
```

โค้ดนี้ซ่อน **ไอคอนค้นหา/ไอคอนนำหน้า** เมื่อผู้ใช้เริ่มพิมพ์ ซึ่งอาจเป็นสิ่งที่ผู้ใช้เห็นเป็น “ช่องค้นหาหาย”

จุดอื่นที่เกี่ยวข้อง:

- `App/TMB/scripts/finish_ui_tmb.sh` เปลี่ยน `is_caret_visible` ให้คืน `false` และวาดกรอบบางเอง
- `App/TMB/scripts/minimal_tmb.sh` ตั้ง placeholder `Search or enter address`
- `App/TMB/scripts/fix_omnibox_hover_tmb.cjs` จัดการ hover ของ suggestion row

### แนวทางที่เสนอ

1. ขอภาพ/วิดีโอยืนยันว่าหายทั้งกล่อง หรือเฉพาะไอคอน/placeholder
2. ถ้าคือไอคอน: เปลี่ยน `location_icon_view_->SetVisible(false)` เป็นการคงพื้นที่/ไอคอนไว้ หรือซ่อนเฉพาะเมื่อไม่โฟกัส
3. ถ้าคือทั้งกล่อง: ตรวจ `LocationBarView` visibility, `OmniboxViewViews` focus/caret และ `SetVisible` จากสคริปต์อื่น
4. เพิ่ม regression test ระดับ source ว่าไม่มีการซ่อน `location_icon_view_` ขณะ `user_input_in_progress()` (หรือเงื่อนไขใหม่ที่ตกลง)

## 5) ข้อ 4 — รหัสผ่านจุดสี่เหลี่ยม (GNOME extension เท่านั้น)

### สิ่งที่ยืนยัน

**งานนี้ทำเฉพาะ GNOME extension เท่านั้น**

- ช่องรหัสผ่านที่ต้องแก้คือ UI ของ GNOME extension / GNOME Shell
- ไม่ใช้ Chromium HTML และไม่ใช้ `-webkit-text-security`
- `third_party/blink/.../html.css` **ไม่ถูกแก้ในงานนี้**
- `html.css` ใช้เฉพาะกรณีช่องเว็บใน TMB ซึ่งเป็นงานแยก
- GNOME Shell ใช้ St/Clutter จึงต้องแก้ที่ extension/GNOME Shell

### สภาพปัจจุบันของ GNOME extension

ไฟล์หลัก:

```text
Extension/topbar-appgrid@local/stylesheet.css
Extension/topbar-appgrid@local/extension.js
```

จุดที่เกี่ยวข้อง:

- `.unlock-dialog .login-dialog-prompt-entry` — ช่องรหัสผ่านบน lock screen
  (stylesheet.css ประมาณบรรทัด 662, 717, 733)
- `.login-dialog-prompt-entry` — ช่องรหัสผ่านบน login screen
  (stylesheet.css ประมาณบรรทัด 89–98, 243–250)
- `.prompt-dialog .prompt-dialog-password-entry` — ช่องรหัสผ่านของ polkit/modal
  (stylesheet.css ประมาณบรรทัด 931)
- GNOME Shell สร้างช่องนี้ด้วย `St.PasswordEntry` ซึ่งมี `password-char` และ `password-visible`

### แนวทางที่เสนอ

1. ตรวจชนิดของช่องรหัสผ่านแต่ละจุด:
   - lock screen / unlock dialog → user extension โหลดได้ (`session-modes: unlock-dialog`)
   - GDM login screen → user extension **ไม่โหลด** เพราะไม่มี `gdm` ใน `session-modes`
2. เปลี่ยน `password-char` จาก `•` (U+2022) เป็นอักขระสี่เหลี่ยม เช่น `▪` (U+25AA) หรือ `■` (U+25A0)
   - ถ้า `St.PasswordEntry` ไม่เปิดให้ตั้งผ่าน CSS ต้อง patch/override ใน extension JS
   - ต้องทดสอบว่าอักขระแสดงผลได้ในฟอนต์ Kanit/ระบบ
3. เพิ่มระยะห่างระหว่างจุด:
   - ถ้า St CSS รองรับ `letter-spacing` ให้ใส่ใน stylesheet
   - ถ้าไม่รองรับ ให้ใช้ Pango attribute หรือ patch `St.PasswordEntry`/`ClutterText`
4. ทำเฉพาะ lock screen/unlock dialog ก่อน
   - GDM login screen ต้องแยกงานไปแก้ GDM overlay (`gdm-custom.css`/`loginDialog.js`) ไม่ใช่ user extension
5. **ไม่แก้ `html.css` ในงานนี้**
   - ถ้าภายหลังต้องการให้ช่องเว็บใน TMB เป็นจุดสี่เหลี่ยมด้วย ให้แยกเป็นงาน TMB web
   - งานนั้นจึงค่อยใช้ `-webkit-text-security: square` และ `letter-spacing`

### ไฟล์ที่เกี่ยวข้อง

- `Extension/topbar-appgrid@local/stylesheet.css`
- `Extension/topbar-appgrid@local/extension.js`
- `build/tmos-build-gdm-theme.c` / GDM overlay (ถ้าต้องทำ GDM login ด้วย)
- **ไม่แก้** `third_party/blink/.../html.css` ในงานนี้

## 6) ข้อ 5 — input มุมโค้งเปลี่ยนเป็นมุมเหลี่ยม (GNOME extension เท่านั้น)

### สิ่งที่พบ

- TMC/TMF/TMS/TMSSH/TMT ใช้ `border-radius: 0 !important` ในระดับแอป
- TML ยังใช้ `--radius-sm` / `--radius` หลายจุด เช่น
  - `App/TML/web/css/style.css` บรรทัด 68, 145, 347, 382, 530, 550, 562, 599, ...
- TMB native address field ถูกบังคับ radius 0 แล้วใน `finish_ui_tmb.sh`
- GNOME extension stylesheet ยังมีมุมโค้งในช่องใส่:
  - `.unlock-dialog .login-dialog-prompt-entry` → `border-radius: 12px` (ประมาณบรรทัด 723)
  - `.modal-dialog StEntry`, `.run-dialog-entry`, `.folder-name-entry` → `border-radius: 12px` (ประมาณบรรทัด 1072)
  - `.modal-dialog`, `.run-dialog`, `.app-folder-dialog`, `.prompt-dialog` → `border-radius: 18px` (ประมาณบรรทัด 1048–1057)
  - `.screen-shield-background` / `.tmos-lock-background` → `border-radius: 18px` (ประมาณบรรทัด 627, 660)

### แนวทางที่เสนอ

1. กำหนด token เฉพาะ GNOME extension:
   - `radius-input: 0`
   - `radius-panel: 0`
   - surface/border/hover/text ตามธีม Apps/
2. **GNOME extension เท่านั้น**: เปลี่ยน `border-radius` ของช่องใส่/กล่อง login, lock, modal, run dialog, folder dialog เป็น `0`
   - ระวัง: อย่าเปลี่ยนวงกลม avatar, toggle, หรือปุ่มที่ตั้งใจให้โค้ง
   - แยก selector เฉพาะ `StEntry`, `login-dialog-prompt-entry`, `run-dialog-entry`, `folder-name-entry`, `prompt-dialog-password-entry`
3. **ไม่แก้ CSS ของ Apps/** ในงานนี้
   - TML `--radius-sm` และช่อง input ของ TML อยู่นอก scope
   - ถ้าต้องแก้ ให้แยกเป็นงาน Apps
4. TMB native address field เป็นเหลี่ยมอยู่แล้ว; ไม่แก้ในงานนี้
5. **ไม่แตะ TML/TMS scrollbar** เพราะเป็นแอปที่ซ่อน scrollbar ตามดีไซน์
6. เพิ่ม test ตรวจว่า selector ช่องใส่ของ GNOME extension ไม่มี `border-radius` ที่ไม่ใช่ 0

### ไฟล์ที่เกี่ยวข้อง

- `Extension/topbar-appgrid@local/stylesheet.css`
- `Extension/topbar-appgrid@local/extension.js` (ถ้าต้อง override password entry)
- **ไม่แก้** `App/TML/web/css/style.css` ในงานนี้

## 6.1) ข้อ 5.1 — รีดีไซน์กล่องเมนู ช่องใส่ และปุ่ม (GNOME extension เท่านั้น)

### เป้าหมาย

ทำให้กล่องเมนู ช่องใส่ และปุ่มของ **GNOME extension** ใช้ธีมเดียวกับ Apps/:

- อ้างอิงธีมจาก Apps/ เท่านั้น
- ไม่แก้ CSS ของ Apps ในงานนี้

- พื้นหลัง dark surface
- ขอบ 1px
- มุมเหลี่ยม `border-radius: 0`
- hover/focus เป็น orange
- ข้อความ light
- ไม่มี shadow ฟุ้งหรือ gradient ที่ขัดธีม

### GNOME extension

ไฟล์หลัก: `Extension/topbar-appgrid@local/stylesheet.css`

กลุ่ม selector ที่ต้องตรวจ:

- กล่องเมนู:
  - `.popup-menu-content`
  - `.quick-toggle-menu`
  - `.popup-sub-menu`
  - `.modal-dialog`
  - `.run-dialog`
  - `.app-folder-dialog`
- รายการเมนู:
  - `.popup-menu-item`
  - `.popup-menu-item:hover/focus/active/checked`
- ปุ่ม:
  - `.button`
  - `.icon-button`
  - `.modal-dialog-button`
  - `.quick-toggle`
  - `.quick-toggle-arrow`
  - `.login-dialog-button`
- ช่องใส่:
  - `.login-dialog-prompt-entry`
  - `.unlock-dialog .login-dialog-prompt-entry`
  - `.modal-dialog StEntry`
  - `.run-dialog-entry`
  - `.folder-name-entry`
  - `.prompt-dialog-password-entry`

ข้อควรระวัง: ห้ามเปลี่ยนวงกลม avatar, toggle switch, หรือปุ่มที่ตั้งใจให้โค้งโดยไม่เกี่ยวข้อง

### ธีมอ้างอิงจาก Apps/ (อ่านอย่างเดียว ไม่แก้)

ใช้ค่าธีมจาก Apps/ เป็น reference:

- TMC: `.nav-btn`, `.search`, `.app-card` — dark surface, ขอบ 1px, มุมเหลี่ยม
- TMF: `.file-context-menu`, `.custom-select-menu`, `.modal-input`
- TML: `.dropdown`, `.dropdown-toggle`, `.dropdown-menu`, `.dropdown-item`
- TMS: `.dropdown-trigger`, `.dropdown-menu`, `.input-row input`, `input[type=text]`, `input[type=password]`

**ไม่แก้ไฟล์ CSS ของ Apps ในงานนี้** ใช้เพื่อดูสี/ขอบ/radius/hover เท่านั้น

### แนวทาง

1. กำหนด token เฉพาะ GNOME extension:
   - surface: `#151515` / `#202020`
   - border: `#303030` / `#383838`
   - hover/focus: `#ff7900`
   - text: `#eeeeee`
   - radius: `0`
2. ตรวจ selector ของ GNOME extension ที่ยังมี `border-radius` ไม่ใช่ 0
3. เปลี่ยนเฉพาะกล่องเมนู/ช่องใส่/ปุ่มใน extension
4. ไม่เปลี่ยน layout หรือขนาดโดยไม่จำเป็น
5. รักษา contrast และสถานะ disabled/checked/focus ให้ชัด
6. เพิ่ม test ระดับ source ว่า selector เป้าหมายของ extension ไม่มี radius ที่ไม่ใช่ 0 และมี hover/focus สี orange
7. ห้ามแตะ CSS ของ Apps/ ในรอบนี้

## 7) ข้อ 6 — กดแอปบนหน้าจอไม่ทำงาน (ตรวจ TMOSa)

### ข้อมูลจาก TMOSa

`/home/timeandtime/TMOSa` เป็นระบบติดตั้งจริงบน `/dev/sdd2`:

- Fedora 45, `GPU=intel`, `PROFILE=gnome`, Wi-Fi on, Bluetooth on
- first-boot test: `PASS=20 FAIL=0 WARN=0 SKIP=3`
- GPU: `card1 driver=i915 vendor=0x8086`, render node `/dev/dri/renderD128`
- GNOME Shell 51.1 ทำงานบน i915

Journal รอบ 15:23–15:25:

- TMC ถูกเปิดด้วย Super+C (`gsd-media-keys`)
- TMC app center ทำงานที่ port 8650
- มีการเปิด Chromium scopes หลายตัวเวลา 15:24:10–15:24:29
- ตอน shutdown: `GPU process launch failed` / `GPU process isn't usable` และ TMC ได้ SIGTRAP
- มี warning: `'--ozone-platform=wayland' is not compatible with Vulkan`

### ข้อสันนิษฐาน

- อาการ “กดแอปไม่ได้” อาจไม่ใช่ตัว launcher แต่เป็น **Chromium/CEF GPU process** หรือ overlay ที่รับ pointer แทน
- TMC ปุ่ม `.app-open` เป็น `<button>` และมี click listener ถูกต้อง
- ถ้า service status เป็น `checking`/`unavailable` ปุ่มจะถูก disable (`open.disabled = state !== 'stopped'`) ทำให้กดไม่ติด
- อาจมี transparent actor/overlay จาก extension หรือ window ที่ยังไม่ map

### แผนตรวจ

1. เปิด TMC แล้วถ่ายหน้าจอ/enable `journalctl -f` ขณะคลิกการ์ด
2. ตรวจ `serviceCheckError` และสถานะ `data-state` ของการ์ด
3. ทดสอบ TMB ด้วย `--disable-gpu`/`--disable-vulkan` ชั่วคราวเพื่อแยก GPU process
4. ตรวจว่า pointer event ไปถึง window หรือถูก GNOME Shell/extension บัง
5. ตรวจ `topbar-appgrid@local` ว่าไม่มี actor โปร่งใสค้างนอก overview

## 8) ข้อ 7 — Live USB ไม่มีจอดำ แต่เครื่องจริงมีจอดำ + logo ค้างนาน

### หลักฐานจาก journal ของ TMOSa (boot จริง)

| เวลา (s) | เหตุการณ์ |
|---:|---|
| 0.918 | simpledrm ลงทะเบียน fb0 |
| 1.34 | `plymouth-start.service` เริ่ม |
| 2.46 | i915 โหลดและยึด framebuffer |
| 13.8–15.4 | switch-root เข้า installed system |
| 23.3 | `plymouth-quit-wait.service` เริ่ม |
| 26.14 | `gdm.service` เริ่ม |
| 26.19 | plymouthd ได้ SIGRTMIN+21 (quit) |
| 28.4 | GNOME Shell greeter เริ่ม |
| 32.37 | greeter ลงทะเบียนกับ GDM |
| 32.69 | `plymouth-quit-wait` จบ / graphical.target |

สรุป: splash อยู่ประมาณ 1.3–26.2 วินาที (จึงเห็น logo TMOS นาน)
หลังจาก plymouth quit ประมาณ 26.2 วินาที แต่ greeter วาดจริงประมาณ 32.7 วินาที → **จอดำประมาณ 6.5 วินาที**

### ทำไม live USB ไม่ดำ

- live installer ไม่เริ่ม GDM/Mutter
- Plymouth ถูก quit ตอน `tt-installer` พร้อมวาด text console
- ไม่มี Wayland compositor มา takeover DRM framebuffer

### ทำไมเครื่องจริงดำ

- GDM/Mutter เริ่มและยึด DRM device (`card1`, i915)
- compositor สร้าง surface ใหม่และ reset/clear framebuffer
- `plymouth quit --retain-splash` เก็บเฟรมเดิมได้แค่บน VT เดิม แต่ compositor takeover ล้างทิ้ง
- GNOME Shell greeter ใช้เวลาหลายวินาทีจึงวาดเฟรมแรก

ดังนั้น `10-tmos-retain-splash.conf` เพียงอย่างเดียว **ไม่สามารถปิดจอดำช่วง GDM takeover ได้** (แต่ยังมีประโยชน์กับช่วงก่อน GDM)

### แนวทางที่ต้องประเมิน (ยังไม่เลือก)

1. **ลดเวลา GDM/GNOME Shell startup**
   - วัดว่า 6.5s มาจาก i915 shadow buffer, GDM theme, extension หรือ disk I/O
   - ทดสอบ `MUTTER_DEBUG`/ปิด extension ชั่วคราว
2. **DRM lease / plymouthd-fd-escrow**
   - ตรวจว่า GDM/Mutter 51 รับ DRM fd จาก Plymouth ได้หรือไม่
   - ถ้าได้ จะลด mode reset และ black gap
3. **GDM early frame**
   - ให้ GDM วาด background/logo เดียวกับ Plymouth ทันทีที่ takeover
   - ต้องแก้ GDM theme/overlay ไม่ใช่ user extension
4. **คง splash จน greeter พร้อมจริง**
   - `plymouth-quit-wait` รออยู่แล้ว แต่ compositor ล้าง framebuffer ก่อน
   - อาจต้องใช้ `--retain-splash` ร่วมกับ DRM handoff ไม่ใช่แค่ systemd ordering
5. **GRUB background = splash**
   - ลดดำช่วงก่อน kernel/simpledrm (ไม่ใช่ช่วง GDM)
6. **Forced GPU driver/firmware ใน installed initramfs**
   - ตรวจว่า `i915` + firmware อยู่ใน initramfs จริงบนเครื่องจริง
   - ปัจจุบัน `tt-install-target` mark GPU driver เป็น `system` ไม่ได้ force เข้า initramfs
   - live installer force `amdgpu i915 xe` + firmware จึงต่างกัน

## 9) แผนทดสอบ

### TMB / Apps

- เปิด TMB แล้วคลิก track scrollbar ทั้งแนวตั้งและแนวนอน: ต้องกระโดดทันที
- ทดสอบ thumb drag, wheel, keyboard PageUp/PageDown
- เปิด TMC/TMF/TMT/TMSSH แล้วเลื่อนด้วย scrollbar แนวตั้ง
- TMF: ทดสอบ horizontal rail ทั้งหน้าไฟล์และ Disk Manager
- **ไม่ทดสอบ scrollbar ของ TML/TMS** เพราะเป็นแอปที่ซ่อน scrollbar ตามดีไซน์
- ตรวจว่า hover ไม่บัง/ไม่ขยายจนคลิก scrollbar ไม่ได้
- พิมพ์ค้นหาใน TMB: กล่อง/ไอคอนต้องไม่หาย
- ใส่รหัสผ่านบน lock screen/unlock dialog: เห็นจุดสี่เหลี่ยมและระยะห่าง
- ใส่รหัสผ่านบน GDM login: ถ้าต้องรองรับ ต้องแยกทดสอบ GDM overlay
- ตรวจ input มุมเหลี่ยมใน GNOME extension (login/lock/modal/run/folder)
- ตรวจว่า TMB native address field ยังเป็นมุมเหลี่ยม (ไม่แก้)
- TML input radius ไม่ได้อยู่ใน scope นี้
- ตรวจกล่องเมนู/ปุ่มของ GNOME extension: popup menu, quick settings, modal, run dialog, folder dialog
- ตรวจว่าธีม GNOME extension ตรงกับ Apps/ (สี/ขอบ/มุม/hover) โดยไม่แก้ CSS ของ Apps

### TMOSa app click

- เปิด TMC, คลิกการ์ดทุกใบ, ดู `journalctl -f`
- ตรวจสถานะ service และ disabled state
- ทดสอบ TMB/TMC ด้วย `--disable-gpu` และ `--disable-vulkan`
- ตรวจ pointer event ที่ window/overlay

### Plymouth

- บูตจริง 3 รอบ: ปกติ, `plymouth.debug`, `drm.debug=0x1e`
- เก็บ `journalctl -b -o short-monotonic`
- ถ่ายวิดีโอ 60fps ช่วง UEFI → GRUB → splash → GDM
- วัดช่วงดำและเวลา logo ค้าง
- เปรียบเทียบ live USB กับ installed system

## 10) คำถามที่ต้องยืนยันก่อนลงมือ

1. “ช่องค้นหาหาย” ใน TMB คือ omnibox ทั้งกล่อง หรือเฉพาะไอคอนค้นหา/placeholder?
2. “แอปหลายๆแอป” ที่มี scrollbar ให้แก้คือ TMC/TMF/TMT/TMSSH ตัวไหนเพิ่มเติม? (TMG editor/docs ถูกตัดออกเพราะเป็น scrollbar ภายในกล่อง ไม่ใช่ระดับแอป)
3. รหัสผ่านจุดสี่เหลี่ยมต้องการที่:
   - lock screen/unlock dialog (user extension ทำได้)
   - GDM login screen (ต้องแยก GDM overlay)
   - TMB เว็บ (ต้องใช้ Chromium `html.css`)
   - ทั้งหมด
4. “กดแอปหน้าจอไม่ได้” หมายถึงคลิกการ์ดใน TMC, ไอคอนใน GNOME App Grid, หรือคลิกเนื้อหาใน TMB?
5. Input มุมเหลี่ยมยืนยันว่าทำเฉพาะ GNOME extension ใช่ไหม (ไม่รวม TML และไม่รวมช่องเว็บ TMB)?
6. “ปุ่มใส่” หมายถึงช่อง input (text/password) หรือปุ่มกด (button) หรือทั้งสองอย่าง?
7. กล่องเมนูใน GNOME extension ที่ต้องการรีดีไซน์หมายถึง popup menu, quick settings, modal/run/folder dialog, หรือทั้งหมด?

## 11) ไฟล์อ้างอิง

### TMB

```text
App/TMB/scripts/controls_scrollbars_tmb.sh
App/TMB/scripts/finalize_minimal_tmb.sh
App/TMB/scripts/orange_tmb.sh
App/TMB/scripts/finish_ui_tmb.sh
App/TMB/scripts/minimal_tmb.sh
/home/timeandtime/chromium-tmb/src/ui/views/controls/scrollbar/scroll_bar.cc
/home/timeandtime/chromium-tmb/src/third_party/blink/renderer/core/html/resources/html.css
```

### GNOME extension

```text
Extension/topbar-appgrid@local/stylesheet.css
Extension/topbar-appgrid@local/extension.js
build/tmos-build-gdm-theme.c
runtime/config/gnome/usr/share/tmos/gdm-custom.css
```

### Apps

```text
App/TMC/web/js/app.js
App/TMC/web/css/style.css
App/TML/web/css/style.css
App/TMF/web/css/style.css
App/TMF/web/index.html
App/TMF/web/disks.html
App/TMF/web/js/app.js
App/TMF/web/js/disks.js
App/TMF/web/js/hscroll.js          # planned
App/TMS/web/css/style.css
App/TMT/web/css/style.css
App/TMSSH/web/css/style.css
```

หมายเหตุ: TML/TMS ถูกตัดออกจากงาน scrollbar เพราะซ่อน scrollbar ตามดีไซน์
ส่วนงานรีดีไซน์กล่องเมนู/ช่องใส่/ปุ่ม ทำเฉพาะ GNOME extension; Apps ใช้เป็น reference เท่านั้น

### Plymouth / boot

```text
runtime/config/initrd-overlay/usr/libexec/tt-install-target
build/build-initramfs.sh
runtime/config/live-root/etc/systemd/system/tt-installer.service
runtime/config/plymouth/tmos/tmos.script
docs/plymouth-status.md
```

### TMOSa

```text
/home/timeandtime/TMOSa/etc/tmos/install.conf
/home/timeandtime/TMOSa/var/log/journal
/home/timeandtime/TMOSa/var/test/log/latest.log
/home/timeandtime/TMOSa/usr/share/gnome-shell/extensions/topbar-appgrid@local
```