# แผน: ตัววาด HTML/CSS และรัน JS สำหรับ App/ เขียนเองด้วย C (GPL-3.0-or-later)

วันที่: 2026-12-16
สถานะ: P1–P5 เสร็จตามขอบเขตที่ทดสอบได้ — 2026-12-19
P2: percent width (pixel), overflow clipping (pixel), flex row, position
relative/absolute (pixel tests). P3: element click dispatch test. P4: host
render gate + QEMU `WEBVIEW-OK`. P5: App/TMA → App/TMB.
หลักฐาน P4 บางส่วน: `docs/td/evidence/td-webview-2026-12-19.md`
(original TMC page + `/api/apps` renders in `td-web-view`)
ที่มา: คำสั่งผู้ใช้ — TMOS ต้องมี engine ของตัวเองสำหรับ UI ใน `App/` ทั้งหมด
(HTML/CSS/JS เท่าที่แอปใช้จริง) เขียนด้วย C ไม่ใช้โค้ดของบุคคลที่สาม
และเริ่ม push ขึ้น GitHub เพื่อ backup (GPL-3.0-or-later)

## 1) ขอบเขต

- เป้าหมาย: แทนที่ TMA/TMB content shell (Chromium/V8) สำหรับ UI ของแอป TM*
  ด้วย engine C ของเราเอง ที่รองรับเฉพาะสิ่งที่ `App/*/web|public` ใช้จริง
- ไม่ทำ: browser เต็มรูปแบบ, network stack ของ Chromium, extensions, DRM
  (TMB/DRM ยังใช้ Chromium ตามเดิมจนกว่าจะมีแผนแยก)
- ภาษา: C17, `-Wall -Wextra -Werror`, ไม่มี dependency ภายนอกนอกจาก libc +
  Wayland + Vulkan ที่มีอยู่แล้ว
- License: **GPL-3.0-or-later** สำหรับ contributed code ของ TMOS

## 2) หลักการ

1. **Inventory ก่อน**: สแกน `App/*/web` และ `App/*/public` เพื่อสรุป tag,
   CSS property, JS API ที่ใช้จริง (ทำเป็น report อัตโนมัติ)
2. **ทำทีละชั้น**: HTML parser → DOM → CSS cascade/layout → paint → JS
3. **JS เป็น subset**: lexer/parser/interpreter ของ ES5-lite + DOM API ที่แอปใช้
   (ไม่ทำ JIT, ไม่ทำ full ECMAScript)
4. **ทดสอบด้วย fixture ของแอปจริง**: โหลดหน้า TMC/TMT ฯลฯ แล้วเทียบภาพ/พฤติกรรม
5. **ไม่แตะแอปที่ยังไม่พร้อม**: คง Chromium (TMB) ไว้จนกว่า engine ผ่านเกณฑ์

## 3) Milestones

### P0 — Inventory & harness (1–2 วัน)
- สคริปต์สแกน HTML/CSS/JS ของ `App/*` → `docs/td/engine-inventory.md`
- fixture runner: โหลดไฟล์ HTML เข้า engine แล้วเก็บภาพ/ลог
- ตั้ง repo + LICENSE + CI พื้นฐาน

### P1 — HTML + DOM (3–5 วัน) — **กำลังทำ**
- [x] tokenizer: tags/attributes/text/comment/doctype, raw text
      (`script`/`style`), void elements
- [x] entity decode (`&amp;` `&#65;` `&#x1F600;` ฯลฯ)
- [x] DOM tree + query `id`/`class`/`tag` + `text` aggregation
- [x] tests `tests/test-web.c` (token/DOM/entity) ผ่านใน `make test`
- [x] `<link>`/`<script>` loader จาก asset dir (ไม่ต่อ network) —
      `td-web-load.c`: รวม external+inline CSS เป็น sheet เดียว, เก็บ script ตามลำดับ,
      รองรับ path แบบ `/css/style.css` โดยอ้างจากไดเรกทอรีเพจ, กัน `..`
- [x] โหลดหน้าจริงได้: TMC `index.html` → CSS 72 rules, JS 12,692 bytes, layout 885px
- [ ] innerHTML/textContent setter (ต้องมี JS ก่อน)

### P2 — CSS + layout + paint (5–8 วัน) — **core เสร็จ**
- [x] parser: rules/comments/@media skip, comma lists, `!important`
- [x] selector: tag/class/id/universal + descendant; pseudo/attribute ถือว่าไม่แมตช์
- [x] cascade (specificity + important + source order) และ inline declarations
- [x] computed style: display/color/background/font-size/margin/padding/border/
      width/height/line-height (`px`, `em`, `rem`, `pt`)
- [x] block layout + text runs + box model + background/border paint ผ่าน
      `td_web_painter` (callback: fill_rect/draw_text)
- [x] tests: `test_layout()` (recording painter), narrow viewport
- [ ] flex จริง (ตอนนี้ treat เป็น block), `position`, `overflow`, `%` widths
- [ ] ต่อ glyph จริงจาก libtd-text (ตอนนี้ผู้เรียกเป็นคนวาดข้อความ)

### P3 — JS engine (7–12 วัน) — **core เสร็จ**
- [x] lexer/parser: var/let/const, function, if/else, while, for, return,
      break/continue, object/array literals, calls, member/index, `?:`
- [x] interpreter: scopes, functions + recursion, arithmetic/compare/logical,
      string concat, assignment (`=`, `+=`, …), `Math.*`, `console.log`
- [x] tests: factorial, loop sums, objects/arrays/`length`, string concat,
      syntax-error reporting
- [ ] DOM API (`document.querySelector`, `textContent`, `classList`,
      `addEventListener`) — P4 host bridge
- [ ] `fetch` loopback + `setTimeout`/`setInterval`/`requestAnimationFrame`
- [ ] arrow functions, template literals, `class`, destructuring

### P4 — Integration & gates (3–5 วัน)
- ตัวรัน `tma-c` (C) แทน Chromium สำหรับแอป TM*: เปิด web dir + loopback API
- gate ใหม่: โหลดหน้า TMC/TMT/TMF แล้ว screenshot + ตรวจ element สำคัญ
- fallback: ถ้า page ใช้ฟีเจอร์นอก subset → ใช้ Chromium ต่อ (log ชัดเจน)

## 4) ความเสี่ยง

| ความเสี่ยง | ระดับ | บรรเทา |
|---|---|---|
| JS subset ไม่พอสำหรับ UI จริง | สูง | inventory + fallback Chromium |
| CSS engine ใหญ่เกิน | สูง | จำกัด property จาก inventory |
| layout/paint ไม่ตรง Chromium | กลาง | pixel diff + ยอมรับ tolerance |
| เวลาพัฒนานาน | สูง | ทำขนานกับงาน TD อื่น, ship ทีละแอป |
| TMB/DRM ต้องใช้ Chromium | สูง | แยกเส้นทาง: TMB คงเดิม |

## 5) Definition of Done (ต่อแอป)

- เปิดหน้าแอปด้วย engine C ได้, ไม่มี Node, ไม่มี Chromium (ยกเว้น TMB)
- ปุ่ม/ฟอร์มหลักทำงาน (สร้าง/บันทึก/สลับหน้า) ผ่าน loopback API เดิม
- screenshot เทียบกับ Chromium อยู่ในเกณฑ์ที่ยอมรับ
- QEMU gate ผ่าน + เอกสารอัปเดต

## 6) GitHub backup

- Remote: `https://github.com/TimeAndTimeStudio/TMOS`
- License: GPL-3.0-or-later (`LICENSE`)
- Push ครั้งแรก: commit ทั้ง repo (ยกเว้น build artifacts, nested `.git`,
  ไฟล์ enorme) แล้ว push `main`
- หมายเหตุ: token ใช้เฉพาะการ push ครั้งนี้ ไม่บันทึกในไฟล์ repo
## 7) P5 — ยุบ TMA → TMB (หลัง P4 ผ่าน)

คำสั่งผู้ใช้ 2026-12-16: *"หลังจากทำตามแผนที่วางล่าสุดเสร็จ ให้ลบ TMA ออกและ
เปลี่ยนชื่อเป็น TMB ในโฟลเดอร์นั้นต้องเหลือแค่ TMB"*
ขอบเขตยืนยันแล้ว: **`App/` — ลบ `App/TMB` แล้วเปลี่ยนชื่อเป็น `App/TMB`**

ทำ **หลัง** engine C ผ่าน DoD ของ P4 เท่านั้น (ห้ามลบก่อน เพราะยังไม่มีตัวแทน):
1. ลบ `App/TMB` (Chromium content-shell framework ที่แอป TM* ใช้อยู่)
2. เปลี่ยนชื่อ/ย้ายเป็น **`App/TMB`** — ใน `App/` เหลือ runtime เดียวชื่อ TMB
3. bundle แอปไม่ต้องพก Chromium ต่อแอปอีก; UI ของแอปใช้ engine C
   (`libtd-web` + renderer) และ TMB เก็บไว้สำหรับงานที่ต้องใช้ Chromium/DRM
4. `output/apps`: TMB เป็น runtime เดียวที่เหลือ (bundle แอปอื่นเหลือ
   C server + web assets + desktop/manifest)
5. อัปเดต `td-full-rootfs.sh`, `tmos-app-stage.c`, `.desktop` และ gate ให้
   สอดคล้อง (ห้ามมีชื่อ TMA เหลือ)

สถานะ: **เสร็จ 2026-12-19** — `App/TMA` → `App/TMB`, `tma.conf` → `tmb.conf`,
reference ใน build/tests แก้แล้ว (TMC update ผ่าน)

## 8) GitHub backup

- Remote: `https://github.com/TimeAndTimeStudio/TMOS` (branch `main`)
- License: **GPL-3.0-or-later** (`LICENSE`)
- Push ทั้ง TMOS (ไม่ใช่แค่ `App/TD`) — 2026-12-16 push สำเร็จ
- ไม่เก็บ PAT ไว้ในไฟล์หรือ remote URL; ใช้เฉพาะตอน push
