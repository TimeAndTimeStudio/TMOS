# M0.5 — TMT screen & feature spec (native C target)

สถานะ: สเปกหน้าจอ/ฟีเจอร์ของ TMT — **เริ่มโค้ด native แล้ว (2026-12-13)** ใน
โมดูล `App/TD/modules/td-tmt`: VT core + scrollback/selection + PTY + session
registry + launch queue + loopback JSON API (`--serve`, รวม SSE `/stream`);
ยังไม่มี terminal widget/UI
อ้างอิง: [M05-app-migration.md](M05-app-migration.md) · ซอร์สเดิม `App/TMT/`
(`web/index.html`, `web/css/style.css`, `web/js/app.js`, `web/js/term.js`,
`web/js/glyphs.js`, `src/terminal/*`, `src/server/*`)

TMT เป็น terminal emulator เต็มจอ: PTY + ANSI/VT parser + glyph grid + mouse
reporting + selection/copy + ลิงก์ + alternate screen + scrollback

---

## 1. Design tokens

| หัวข้อ | ค่า |
|---|---|
| พื้นหลัง | `#08090b` (`--term-bg`) |
| ตัวอักษร | `#f2eee8` (`--term-fg`) |
| accent (cursor/selection) | `#ff9100` |
| ฟอนต์ | **TMOS Mono** (JetBrains Mono) 400/500/700, Thai fallback Kanit |
| ขนาด | 15px, cell 9×22 px (`--col-w`/`--row-h`) |
| scrollbar | ซ่อน |
| selection | `rgba(255,145,0,.38)` |

16 สี ANSI (`--t0`…`--t15`):

```
t0 #111214  t1 #ff642d  t2 #a3b554  t3 #ff9f1c
t4 #5686b8  t5 #b9739f  t6 #d9824c  t7 #ece2d6
t8 #6e635a  t9 #ff8c5a  t10 #c3d57b t11 #ffc45e
t12 #8fb4e0 t13 #dfa3c8 t14 #f0a878 t15 #fff6ec
```

---

## 2. Layout

- `#screen` เต็มจอ (`inset: 0`), scroll แนวตั้ง, พื้น `--term-bg`
- `#scrollback` (บน) + `#viewport` (`#rows` + `#cursor`)
- `#probe` ซ่อน ใช้วัด advance ของ glyph “Xg”
- `#overlay` เต็มจอ พื้นดำ 68%, ข้อความขอบ accent ใช้แสดง error/ended
- `#input` textarea โปร่งใส 2×2px ล่างซ้าย (รับคีย์/IME/วาง)
- toast ลิงก์มุมขวาล่าง (ขอบ accent, พื้น `#140e09`)

### Glyph grid
- แต่ละ row เป็น flex; แต่ละ cell `.c` กว้าง 9px (wide `.w2` = 18px)
- ตัวอักษรวาดใน cell; combining mark เกาะ cell ก่อนหน้า; Thai vowel ไม่กิน cell;
  East-Asian wide/emoji กิน 2 cell (spacer)
- box-drawing/block ใช้ SVG (`glyphs.js`) เต็ม cell เพื่อไม่มีช่องว่าง
- background run วาดใต้ตัวอักษร (`backgrounds`/`.bg`) เป็นแถบ
- cursor: บล็อก 9×22 พื้น accent, `mix-blend-mode: difference`, กะพริบ 1.1s

---

## 3. พฤติกรรม terminal (จาก `term.js`)

| หมวด | รายละเอียด |
|---|---|
| เชลล์ | spawn PTY (helper C สร้างครั้งแรกด้วย cc), cwd/command ได้ |
| scrollback | เก็บ line ที่หลุดจอ, จำกัด `maxScrollback`; DOM เก็บ ≤500 rows |
| alternate screen | สลับ main/alt; `\e[?1049h/l`; เคลียร์เมื่อกลับ main |
| cursor | visible/hidden (`\e[?25h/l`), บันทึก/คืนตำแหน่ง (`ESC 7/8`, `s/u`) |
| erase | ED/EL, wipe wide pair ทั้งคู่เมื่อถูกร่องรอย |
| SGR | 16 สี + bold/underline/inverse ฯลฯ (ตาม parser) |
| OSC | title (`OSC 0/2`), hyperlink (`OSC 8`) — เก็บ URL แบบ http(s) เท่านั้น |
| mouse | tracking (`\e[?1000/1002/1003`), SGR (`\e[?1006`) → report cell |
| paste | bracketed paste (`\e[?2004`) ห่อข้อมูลเมื่อเปิด |
| bell | (ถ้ามี) แจ้งเตือน |
| resize | debounce 120ms, ส่ง `cols/rows` ไป server, reflow/trim rows |

---

## 4. Input / interaction

- คีย์ → escape sequence (`mapKey`): ลูกศร, Home/End, PgUp/PgDn, F1–F12,
  Ctrl/Alt combos, Tab/Backspace/Enter, bracketed paste
- IME: `compositionstart/end` กันการส่งระหว่าง composing
- paste: อ่าน `text/plain`, ส่งเป็น bytes (bracketed ถ้าเปิด)
- mouse: down/move/up → ปุ่ม/ลาก (selection หรือ mouse report ตาม mode);
  wheel → scrollback (หรือปุ่ม 4/5 เมื่อ mouse tracking)
- selection: ลากเลือกช่วง cell, copy อัตโนมัติ/`execCommand('copy')`,
  `Ctrl+Shift+C`/context menu ถูกแทนที่ด้วย selection
- ลิงก์: hover ขีดเส้นใต้, คลิกเปิด (toast แจ้ง)
- overlay: error/ended → คลิกเพื่อ restart session
- contextmenu ถูกปิด

---

## 5. Backend / API (ต้องมีใน native)

| Endpoint | หน้าที่ |
|---|---|
| `GET /api/health` | name/version/pty availability/sessions |
| `GET /api/config` | config สาธารณะ |
| `POST /api/launch/terminal` | queue คำขอเปิด terminal (cwd, command) |
| `GET /api/launch/claim` | ดึงคำขอที่ค้าง (30s expiry, สูงสุด 50) |
| `POST /api/terminal` | สร้าง session `{cols,rows,cwd}` |
| `GET /api/terminal` | list sessions |
| `GET /api/terminal/:id` | summary |
| `DELETE /api/terminal/:id` | ปิด session |
| `POST /api/terminal/:id/input` | base64 bytes → PTY |
| `POST /api/terminal/:id/resize` | cols 10–1000, rows 5–1000 |
| `GET /api/terminal/:id/stream` | SSE (seq/Last-Event-ID) ส่ง output/exit |

PTY helper: C source เล็ก ๆ compile ด้วย `cc -O2 -std=c11` ครั้งแรก แล้ว cache
(protocol revision 2); ตรวจ `probe.available`/reason

---

## 6. การ map ไปเป็น native C

| องค์ประกอบ | native |
|---|---|
| PTY | `forkpty`/`posix_openpt` (ต้องเพิ่มโมดูล PTY หรือใช้ libc) |
| ANSI/VT parser | พอร์ต `term.js` เป็น C (pure, testable) |
| glyph grid | `libtd-text` + TMOS Mono TTF, cell 9×22, wide/combining |
| box drawing | วาดเส้น/บล็อกเองด้วย primitive (ไม่ต้อง SVG) |
| cursor/selection | overlay rect + blink timer |
| input | อ่าน key events จาก `libtd-input` แปลงเป็น escape sequence |
| mouse reporting | แปลง position → SGR sequence |
| scrollback | ring buffer ของ line |
| session | event loop + PTY fd |

ช่องว่าง/การตัดสินใจ:
1. **PTY** — เขียนใหม่แล้ว (`posix_openpt` + fork, devpts, non-blocking master)
2. **Keyboard map** — ต้องมี keymap evdev → sequence (มี `td-keymap` แต่เป็น
   shell action; ต้องเพิ่มตาราง terminal)
3. **Font metrics** — ต้องวัด advance ของ TMOS Mono ให้ตรง 9px ที่ 15px
4. **SSE/HTTP** — JSON API + `/stream` SSE (seq/Last-Event-ID) พร้อม poll
   multiplex (input/resize ระหว่างเปิด stream) ทำแล้วบน loopback; เหลือ
   in-process transport และ terminal widget
5. **Thai/CJK shaping** — combining/wide ต้องตรงกับ parser

> TMT เหมาะกับการเป็น native มากกว่า TMV: ไม่ต้อง decode วิดีโอ แต่ต้องพอร์ต
> VT parser ให้ครบและวัดฟอนต์ให้ตรง

---

## 7. Feature checklist

- [x] PTY session + cwd/command, launch queue/claim
- [x] ANSI/VT: SGR 16 สี, cursor, erase, alternate screen, scrollback
- [x] Thai combining + East-Asian wide + box drawing
- [x] mouse tracking/SGR, wheel, selection/copy, bracketed paste
- [x] OSC title + hyperlink, link toast
- [x] overlay error/ended + restart, resize debounce
- [ ] ภาพเปรียบเทียบ UI เดิม vs native (ต้องมี native ก่อน)

---

## 9. ความคืบหน้า native (2026-12-13)

โมดูล `App/TD/modules/td-tmt` (prog, dep `libtd-core`) — headless VT model:

| ส่วน | สถานะ | ที่อยู่ |
|---|---|---|
| grid + cursor + main/alt screen | ✅ ported | `td_tmt_vt_*` |
| UTF-8 + width (CJK 2, Thai/ASCII 1, combining 0) | ✅ (combining ยังไม่เกาะ cell) | `td_tmt_codepoint_width` |
| C0/ESC/CSI/OSC parser | ✅ subset | `td_tmt_vt_feed` |
| SGR 16 สี + bold/underline/inverse | ✅ | `td_tmt_vt_cell_at` |
| mouse/paste/cursor DEC modes | ✅ flags | getters |
| scrollback history + selection text | ✅ | `td_tmt_vt_history_*`, `td_tmt_vt_selection_text` |
| copy to clipboard | ⬜ | ต้องมี clipboard module |
| PTY spawn/read/write/resize/wait | ✅ ported | `td_tmt_pty_*` |
| session registry + launch queue | ✅ | `td_tmt_sessions_*`, `td_tmt_launch_*` |
| JSON API + SSE `/stream` | ✅ (base64, seq/Last-Event-ID) | `td_tmt_http_*` |
| resize reflow | ⬜ | ต้องมี reflow |
| glyph grid/UI + mouse replies | ⬜ | `libtd-widget` |
