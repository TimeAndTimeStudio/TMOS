# แผน: ตัววาด HTML/CSS และรัน JS สำหรับ App/ เขียนเองด้วย C (GPL-2.0-only)

วันที่: 2026-12-16
สถานะ: เริ่ม (P0)
ที่มา: คำสั่งผู้ใช้ — TMOS ต้องมี engine ของตัวเองสำหรับ UI ใน `App/` ทั้งหมด
(HTML/CSS/JS เท่าที่แอปใช้จริง) เขียนด้วย C ไม่ใช้โค้ดของบุคคลที่สาม
และเริ่ม push ขึ้น GitHub เพื่อ backup (GPL-2.0-only)

## 1) ขอบเขต

- เป้าหมาย: แทนที่ TMA/TMB content shell (Chromium/V8) สำหรับ UI ของแอป TM*
  ด้วย engine C ของเราเอง ที่รองรับเฉพาะสิ่งที่ `App/*/web|public` ใช้จริง
- ไม่ทำ: browser เต็มรูปแบบ, network stack ของ Chromium, extensions, DRM
  (TMB/DRM ยังใช้ Chromium ตามเดิมจนกว่าจะมีแผนแยก)
- ภาษา: C17, `-Wall -Wextra -Werror`, ไม่มี dependency ภายนอกนอกจาก libc +
  Wayland + Vulkan ที่มีอยู่แล้ว
- License: **GPL-2.0-only** สำหรับ contributed code ของ TMOS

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

### P1 — HTML + DOM (3–5 วัน)
- tokenizer/parser (tags ที่ใช้จริง), attribute, text, entity
- DOM tree, query โดย id/class/tag, innerText/innerHTML (subset)
- ตัวอ่าน `<link>`/`<script>` จาก asset dir (ไม่ต่อ network)

### P2 — CSS + layout + paint (5–8 วัน)
- selector: tag/class/id/descendant, pseudo เฉพาะที่ใช้
- property: display/position/flex ที่จำเป็น, color/background/border/font,
  width/height/padding/margin, overflow
- layout block+flex (subset), text ด้วย bitmap font เดิมของ TD
- paint ลง BGRA buffer + integrate กับ wl_shm/Vulkan compositor ของ TD

### P3 — JS engine (7–12 วัน)
- lexer/parser/interpreter: var/let/const, function, if/for/while, object/array,
  string/number, `addEventListener`, `fetch` แบบ local loopback (127.0.0.1)
- DOM API ที่แอปใช้: `document.querySelector`, `getElementById`, `innerHTML`,
  `classList`, `style`, `textContent`
- timer: `setTimeout/setInterval`, `requestAnimationFrame`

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
- License: GPL-2.0-only (`LICENSE`)
- Push ครั้งแรก: commit ทั้ง repo (ยกเว้น build artifacts, nested `.git`,
  ไฟล์ enorme) แล้ว push `main`
- หมายเหตุ: token ใช้เฉพาะการ push ครั้งนี้ ไม่บันทึกในไฟล์ repo