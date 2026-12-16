# Font audit: TMOS ทั้งระบบ

วันที่: 2026-11-16
สถานะ: **audit เดิม + อัปเดตผลการแก้ (2026-11-16)**

> เป้าหมายใหม่ (2026-11-16): Kanit ทั้งระบบ + TMOS Mono (JetBrains Mono) +
> GNOME/ระบบอังกฤษเท่านั้น + ตัดฟอนต์อื่นทั้งหมด
> → ลงมือและ build แล้วใน `TMOS-KANIT-ONLY-PLAN.md` (image 2026-11-17 07:04)
>
> **ผลหลังแก้:** GNOME UI = Kanit 11 / titlebar Kanit Bold 11 /
> monospace = JetBrains Mono 11; locale = `C.UTF-8` + `LANGUAGE=en`;
> ฟอนต์ที่ติดตั้งเหลือ `Kanit` + `JetBrains Mono` เท่านั้น

---

## 1) GNOME / ระบบ

ค่าที่ล็อกไว้ใน `runtime/config/gnome/usr/share/glib-2.0/schemas/zz_tmos-noto.gschema.override`

| ส่วน | ฟอนต์ที่ตั้งไว้ |
|---|---|
| GNOME interface (top bar, overview, เมนู, Settings, Files) | `Noto Sans CJK SC 11` |
| Titlebar ของหน้าต่าง GNOME/GTK | `Noto Sans CJK SC Bold 11` |
| Document font | `Noto Sans CJK SC 11` |
| Monospace | `Noto Sans Mono CJK SC 11` |
| GDM / login | ใช้ gschema ชุดเดียวกัน (`gdm-custom.css` ไม่ override font) |
| Ptyxis (terminal) | ใช้ system monospace ตาม default (`use-system-font`) |
| GRUB | `unicode.pf2` (DejaVu) — ไม่มี Thai |
| Plymouth | ไม่มีข้อความ/ฟอนต์ (โลโก้ + progress) |
| Installer TTY | ฟอนต์ kernel console — ไม่มี Thai |

### Thai มาจากไหน

`Noto Sans CJK SC` **ไม่มี glyph ไทย** → ตัวอักษรไทยถูก fallback
ทีละตัวไปที่ `Noto Sans Thai`

ผลคือหน้าจอ GNOME ที่มีทั้งอังกฤษและไทยจะเป็นฟอนต์ผสม:
- อังกฤษ/ตัวเลข → Noto Sans CJK SC
- ไทย → Noto Sans Thai (คนละตระกูล/คนละ metric)

### แพ็กเกจที่ประกาศไว้

- `google-noto-sans-thai-fonts`
- `google-noto-sans-cjk-fonts`
- `tmos-configure-noto-fonts` บังคับว่าทุก family จาก `fc-list`
  ต้องขึ้นต้นด้วย `Noto Sans` (ถ้ามีฟอนต์อื่นจะ exit 1)

> ยังไม่ได้ยืนยันรายการฟอนต์ที่ติดตั้งจริงบนเครื่อง เพราะการติดตั้ง
> GNOME เกิดตอน run installer ไม่ใช่ตอน build image
> (ใน repo มี RPM ของ Cantarell / Noto Sans VF / URW / Source Code Pro
>  ซึ่งอาจถูกดึงเข้ามา — ควรตรวจ `fc-list` บนเครื่องที่ติดตั้งแล้ว)

---

## 2) แอปพลิเคชัน

| แอป | ฟอนต์ UI | Monospace | หมายเหตุ |
|---|---|---|---|
| **TMB** | `Kanit` (Chromium UI: tab, omnibox, เมนู, custom titlebar, internal pages) | `Noto Sans Mono` → ตกไป `Noto Sans Mono CJK SC` | bundle แค่ `Kanit-Regular.ttf` |
| **TMC** | `Kanit` (webfont) | `ui-monospace, …` | fallback `system-ui` = Kanit เมื่อเปิดใน TMB |
| **TMF** | `Kanit` (webfont) | `var(--mono)` | มีแค่ Regular |
| **TMG** | `Kanit` + `Consolas` (stack) | `monospace` | Consolas ไม่มีบน Linux → ตกไป system mono |
| **TML** | `Kanit` (webfont) | `var(--mono)` | มีแค่ Regular |
| **TMS** | `Kanit` (webfont) | `var(--mono)` | มีแค่ Regular |
| **TMT** | `TMT Noto Mono` + `TMT Noto Thai` | `Noto Sans Mono` (bundled) | bundle `NotoSansMono.ttf`, `NotoSansThai-Regular.ttf` |
| **TMSSH** | `Kanit` (UI) | `TMT Noto Mono` + `TMT Noto Thai` (terminal) | bundle Kanit + Noto Mono/Thai |
| **TMV** | `Kanit` (webfont) | — | มีแค่ Regular |
| **TMA (tm-os CLI)** | ฟอนต์ของ terminal (Ptyxis → system monospace) | `Noto Sans Mono CJK SC` | ไทยตกไป Noto Sans Thai (ไม่ monospace) |

### TMB โดยละเอียด

- patch `ui/gfx/platform_font_skia.cc` → `family = "Kanit"` (UI ทุกจุด)
- patch `chrome_command_line_pref_store.cc` → `webkit.webprefs.fonts.*`
  - standard/sans/fantasy/cursive/math = `Kanit`
  - fixed = `Noto Sans Mono`
  - serif = `Noto Serif`
  - Thai: standard/sans = `Kanit`, serif = `Noto Serif Thai`, fixed = `Noto Sans Mono`
- `fonts.conf` ของ TMB รวม `/etc/fonts/fonts.conf` + โฟลเดอร์ `fonts/` ของตัวเอง
- titlebar: TMB เป็น Wayland-only และ `custom_frame_pref_default = true`
  → Chromium วาด titlebar เอง → ใช้ Kanit (ไม่ใช่ GNOME)
- หน้า New Tab / flags ใช้ `'Kanit', 'Noto Sans CJK SC'`
- **bundle มีแค่ `Kanit-Regular.ttf`**

---

## 3) ทำไม TMB ดู "ไม่ค่อยเหมือน"

| สาเหตุ | ผล |
|---|---|
| มีแค่ Regular | weight 500/600/700 ถูก synthetic bold โดย Skia → หนาเทียม ไม่เหมือน Kanit Medium/SemiBold จริง |
| หน้า Settings/เว็บใช้ `font-weight: 500` | เห็นชัดว่า headline ต่างจากฟอนต์จริง |
| ขนาด 11–13px + hinting | tab/omnibox บางและคมกว่าตัวอย่างKanitขนาดใหญ่ |
| CJK/emoji | ตกไป Noto Sans CJK / Noto Color Emoji |
| `Noto Serif` / `Noto Serif Thai` ไม่ได้ติดตั้งในระบบ | ถ้ามีหน้าใช้ serif จะ fallback เงียบ ๆ |

**แก้ให้ตรงได้ (ยังไม่ทำ):** เพิ่ม `Kanit-Medium.ttf`, `Kanit-SemiBold.ttf`,
`Kanit-Bold.ttf` จาก `App/TMV/public/fonts/kanit/` (หรือ upstream)
เข้า bundle ของ TMB + ประกาศ `@font-face` ให้ครบ weight

---

## 4) ข้อสังเกตที่ควรตัดสินใจ (ยังไม่แก้)

1. **GNOME ฟอนต์ผสม**: ถ้าต้องการให้ไทย/อังกฤษหน้าตาเดียวกัน ควรตั้ง
   `font-name` เป็น `Noto Sans Thai` (แต่ Latin จะเปลี่ยน) หรือเพิ่ม
   `Noto Sans` (Latin) แล้ววาง fallback ให้ตรง — ต้องทดสอบทั้งระบบ
2. **Monospace ไทยไม่ monospace**: `Noto Sans Mono CJK SC` ไม่มีไทย
   → terminal ที่มีข้อความไทยจะ align เพี้ยน (fallback เป็นสัดส่วน)
3. **Cantarell อาจถูกติดตั้ง** จาก `default-fonts-core-sans` →
   `tmos-configure-noto-fonts` จะ fail ถ้า family ไม่ขึ้นต้น `Noto Sans`
   ควรตรวจ `fc-list` บนเครื่องจริงก่อนสรุป
4. **TMB bundle Regular เดียว** ทำให้ UI ดูต่างจากงานออกแบบ → ควรเพิ่ม weight
