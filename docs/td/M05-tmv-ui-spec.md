# M0.5 — TMV screen & feature spec (native C target)

สถานะ: สเปกหน้าจอ/ฟีเจอร์ของ TMV (Time Mini Video) — ยังไม่เริ่มโค้ด native
อ้างอิง: [M05-app-migration.md](M05-app-migration.md) · ซอร์สเดิม `App/TMV/`
(`public/index.html`, `public/style.css`, `public/editor.js`, `public/model.js`,
`server.js`; ffmpeg/ffprobe เป็น backend)

TMV เป็นแอปที่ใหญ่และหนักที่สุดในกลุ่ม: เป็น video editor ที่ใช้ FFmpeg render
 preview/export, ตัดต่อ timeline หลาย track, keyframe animation, text overlay,
 voiceover + noise reduction, freeze frame, และ export 60 FPS

---

## 1. Design tokens

| หัวข้อ | ค่า |
|---|---|
| ฟอนต์ | Kanit 400/500/600/700; base 13px |
| พื้นหลัง | `--bg #0d0d0f`, topbar `#111113`, timeline `#121214` |
| พาเนล | `--panel #151518`, surface `#202024`, surface2 `#29292e` |
| เส้นขอบ | `--border #303036` |
| ตัวอักษร | `--text #f3f3f5`, `--muted #96969f`, `--dim #6d6d76` |
| สีเน้น | `--accent #ff7a18`, `--accent2 #ffae60` |
| อันตราย | `--danger #ff6b62` |
| คลิปวิดีโอ | `--video #b85f2f` (gradient `#8d482a → #b95e32`) |
| คลิปเสียง | `--audio #4f7fbd` (gradient `#3c5e91 → #557db4`) |
| มุม | ไม่มี border-radius (ปุ่ม/การ์ดเป็นมุมฉาก) |

---

## 2. โครงหน้าจอ (`#app`, grid 3 แถว)

| แถว | สูง | เนื้อหา |
|---|---|---|
| topbar | 58px | ชื่อโปรเจกต์, Projects/Docs, mic, voiceover, undo/redo, FORMAT, 60 FPS, Export |
| editor workspace | `minmax(240px,1fr)` | media dock 235px · preview · inspector 270px |
| timeline dock | 330px | ruler + tracks |

- `#editor-workspace`: `grid-template-columns: 235px minmax(300px,1fr) 270px`
  (≤1150px → 200px / 235px)
- `#timeline-dock`: grid `52px minmax(0,1fr)` (header + panel), min-height 273px
- Animation view (`#app[data-view=animation]`): topbar 58px + animation page
  (`52px minmax(180px,1fr) minmax(192px,35vh)`), ซ่อน editor/timeline เดิม

### 2.1 Topbar
- ชื่อโปรเจกต์ (input 180px) + ปุ่ม **Projects**
- **Docs** (dialog คู่มือ/คีย์ลัด)
- `<select>` ไมโครโฟน (default “Default mic”)
- **Record voiceover**
- Undo / Redo (icon)
- FORMAT dropdown: `Landscape · 1920 × 1080` / `Portrait · 1080 × 1920`
  (dropdown overlay ใต้ปุ่ม, item ที่เลือกมี `is-active`)
- badge **60 FPS**
- **Export video** (primary)
- ตัวคั่นแนวตั้งระหว่างกลุ่ม

### 2.2 Media dock (ซ้าย)
- หัว: “YOUR PROJECT / Media” + count
- **Import media** (ปุ่มสีส้มเข้ม) + file input (`video/*,audio/*,image/png,jpeg,webp`)
- ช่องค้นหา “Search media…”
- library: grid 2 คอลัมน์, การ์ดมี thumbnail 16:9, ชื่อ + meta, ปุ่มลบมุมขวา
  - audio card แสดงไอคอน note บนพื้น `#1b202b`
  - ระหว่าง import: การ์ด placeholder + progress (upload/conversion/verification %)
    และสถานะ failed (ขอบแดง)
- empty: “Import video, image, or audio to start editing.”

### 2.3 Preview dock (กลาง)
- toolbar: “PLAYER” + ขนาด output (`1920 × 1080`), nav **Edit | Animation**
  (Animation disabled จนเลือกคลิปวิดีโอ/ภาพ/ข้อความ)
- canvas 960×540 (aspect ตาม output), พื้น `#050506`
- selection overlay: กรอบขาว + handle 4 มุม (nw/ne/sw/se) + handle หมุนด้านบน
  (`layer-rotate`), ลากย้าย/ย่อ/ขยาย/หมุน; แสดงเฉพาะเมื่อเลือก clip
- transport: ปุ่ม frame-back, play/pause, frame-forward, timecode `mm:ss.cc / mm:ss.cc`,
  คำใบ้ “← / → · 1 frame”
- empty: “Add media to the timeline to see your edit.”

### 2.4 Inspector (ขวา)
- หัว “CLIP CONTROLS / Inspector” + ปุ่มลบคลิป (danger)
- empty: “Select a clip to adjust its timing and sound.”
- เมื่อเลือกคลิป: ชื่อ, field-grid (2 คอลัมน์) ของค่าตัวเลข (ตำแหน่ง x/y, ขนาด,
  rotation, blur, opacity, volume ฯลฯ), ปุ่ม +/- (`number-control`), field error,
  property block + ปุ่ม diamond สำหรับเพิ่ม/ลบ keyframe ที่ playhead
- ข้อความ “Once a property has keyframes…” ตาม Docs

### 2.5 Timeline dock
- header: kicker `EDIT` + “Timeline”, `export-status` (aria-live),
  tools: **Split**, **Freeze**, **Text**, **Track** (+ separator), zoom-out, `80 px/s`, zoom-in
- ruler row: label “TIME” 145px + ruler (mark ทุก 80px ตาม zoom)
- track row สูง 96px: label 145px (ชื่อ track, ปุ่ม mute/lock, ปุ่มเพิ่ม track)
  + lane พื้นมีเส้นกริด
- clip: video gradient ส้ม, audio gradient น้ำเงิน, freeze gradient ฟ้า +
  badge “FREEZE”; storyboard thumbnail (62px) และ waveform (25px, audio 60px);
  handle ซ้าย/ขวาสำหรับ trim; selected = outline ขาว
- playhead: เส้นขาว + grip สามเหลี่ยม (ลากได้), sticky top
- scroll ซ่อน scrollbar (ลาก/ล้อเลื่อน), zoom 24–240 px/s

---

## 3. Animation workspace

- heading: “Back to Edit”, “ANIMATION EDITOR”, ชื่อคลิป
- ซ้าย: list คลิปบน timeline (จัดกลุ่มตาม track)
- กลาง: preview เดียวกับ Edit (slot)
- ขวา: inspector ของ animation
- ล่าง: timeline + keyframe lanes
  - กลุ่ม property: Position (`x`,`y`), Size (`scale`), Rotation, Blur,
    Opacity, Color (`brightness`,`contrast`,`saturation`)
  - แต่ละ lane มี marker เพชร (เพิ่ม/ลบ keyframe), ช่วงคลิป highlight
  - ค่า interpolate แบบ linear ระหว่าง keyframe; ก่อนจุดแรก/หลังจุดสุดท้ายคงค่า
- keyframe เก็บเป็น `clip.keyframes[] = {time, x?, y?, scale?, rotation?, blur?,
  opacity?, brightness?, contrast?, saturation?}` (time เป็นวินาทีในคลิป)

---

## 4. Dialogs

| Dialog | เนื้อหา |
|---|---|
| Projects | สร้างโปรเจกต์ใหม่ (ชื่อ), list (เปิด/ลบ), backdrop มืด |
| Delete project | ยืนยัน + คำเตือนลบ media/cache/exports, Cancel/Delete |
| Docs | คู่มือเริ่มงาน, คีย์ลัด, scroll/zoom, freeze, voiceover, animation |

---

## 5. Keyboard / pointer

| อินพุต | การทำงาน |
|---|---|
| Space | play/pause |
| ← / → | step 1 frame |
| S | split ที่ playhead |
| F | freeze frame ที่ playhead |
| Delete / Backspace | ลบคลิปที่เลือก |
| Ctrl+C / Ctrl+V | copy / paste ที่ playhead (ใช้ track เดิมถ้าได้) |
| Ctrl+Z / Ctrl+Shift+Z | undo / redo |
| Ctrl+wheel | zoom รอบ pointer |
| wheel | scroll แนวนอน |
| Shift+wheel | scroll แนวตั้ง |
| ลาก clip | ย้ายเวลา/track; ลากขอบ = trim; ลากใน preview = transform |

---

## 6. Data model (`public/model.js`, project version 8)

```text
project { version, name, playhead, zoom, timeline }
timeline { outputWidth ∈ {1920,1080}, outputHeight, fps=60, tracks[] }
track { id, type:"media", name, muted, locked, clips[] }
clip {
  id, type: "video"|"image"|"audio"|"text",
  sourceId, sourceIn, sourceOut, timelineStart,
  x, y, width, height, rotation, blur, scale,
  opacity (0..1), volume (0..1.5),
  brightness (−1..1), contrast (0..4), saturation (0..3),
  keyframes[],
  // text only: text, fontSize (8..512)
}
```

กฎ validate: output ต้องเป็น 1920×1080 หรือ 1080×1920 ที่ 60 FPS, track type
`media`, clip id ไม่ซ้ำ, timing อยู่ใน source, คลิปบน track เดียวกันห้ามทับ,
ทุกค่าตัวเลขอยู่ในช่วงที่กำหนด, text ต้องมี text+fontSize

---

## 7. Backend / API surface (ต้องมีใน native)

| Endpoint | หน้าที่ |
|---|---|
| `GET /api/health` | `{ok, app:"tmv", version, preview:"ffmpeg"}` |
| `GET /api/microphones` | รายการ mic (ffmpeg/arecord) |
| `GET/POST /api/projects` | list / create |
| `GET/PUT/DELETE /api/projects/:id` | อ่าน/บันทึก(document)/ลบ project |
| `POST /api/projects/:id/voiceover/start|stop` | อัดเสียง + TMS noise reduction → media |
| `POST /api/projects/:id/freeze-frame` | สร้าง still จาก frame |
| `POST /api/projects/:id/preview/cache` | warm cache (202) |
| `GET/POST /api/projects/:id/media` | list / import (multipart, progress headers) |
| `GET /api/projects/:id/imports[/:jobId]` | สถานะ import |
| `GET/DELETE /api/projects/:id/media/:mid[/asset|thumb|storyboard|waveform]` | ไฟล์/cache |
| `GET /api/projects/:id/preview/status` | playing/error |
| `POST …/preview/drag-base|drag-layer|drag-front` | layer drag preview |
| `GET|POST …/preview/frame|stream` | frame JPEG / MJPEG stream |
| `POST …/export` + `GET …/export/:job/status|download` | export MP4 60 FPS |

Backend ใช้ `ffmpeg`/`ffprobe` (VAAPI เมื่อมี), project เก็บใน
`~/.local/share/...` (media/cache/exports), atomic save, จำกัด upload,
ตรวจ project document ก่อน render

---

## 8. การ map ไปเป็น native C + ช่องว่าง

| องค์ประกอบ | native |
|---|---|
| topbar/docks/timeline | `td_scene` + layout คำนวณเอง |
| preview canvas | texture ที่ได้จาก decoder (ต้องมี video/image decode) |
| clip storyboard/waveform | สร้างจาก ffmpeg/ffprobe (process ภายนอก) |
| timeline zoom/scroll | state + clip (วาดเอง) |
| keyframe interpolation | พอร์ต `model.js` เป็น C (pure, test ได้) |
| transform/selection | hit-test + handle (วาด overlay) |
| dialogs | popup/modal (มี `td_popup_rect`/`td_layout_*`) |

ช่องว่างที่ใหญ่ (ต้องตัดสินใจก่อนลงมือ):
1. **Video decode/encode** — ต้องใช้ FFmpeg (LGPL/GPL), ไม่ใช่ ABI ต้องห้าม
   แต่เพิ่ม dependency ภายนอก; ต้องขออนุมัติ/ตรวจ policy
2. **Audio capture + noise reduction** — TMS denoiser เป็น JS; ต้องพอร์ต DSP
   หรือเรียก helper เดิม
3. **Image/text rendering** — ต้องมี image codec + `libtd-text` (Kanit)
4. **Performance** — preview 60 FPS + timeline หลาย track ใน native C
5. **Project storage** — ย้าย JSON schema เดิม (version 8) ไป C

> หมายเหตุ: TMV หนักกว่า TMC มาก หากต้องรักษา preview/export คุณภาพเดิม
> อาจต้องคง FFmpeg เป็น process ภายนอกและพอร์ตเฉพาะ UI/โมเดล timeline

---

## 9. Feature checklist

- [x] Media: import (video/image/audio), search, thumb, delete, progress/error
- [x] Timeline: หลาย track, move/trim/split, freeze, text, zoom/scroll, playhead
- [x] Preview: frame render, play/step, selection transform (move/resize/rotate)
- [x] Inspector: timing/sound/transform/color, keyframe diamonds
- [x] Animation workspace: clip list, per-property keyframe lanes, interpolation
- [x] Projects: create/open/save/delete (auto-save)
- [x] Voiceover + TMS noise reduction
- [x] Export 1920×1080 / 1080×1920 @ 60 FPS
- [ ] ภาพเปรียบเทียบ UI เดิม vs native (ต้องมี native ก่อน)

---

## 9. ความคืบหน้า native (2026-12-13)

โมดูล `App/TD/modules/td-tmv` (prog, dep `libtd-core`) — pure models:

| ส่วน | สถานะ | ที่อยู่ |
|---|---|---|
| geometry 1920×1080 / 1080×1920 @60 | ✅ ported | `td_tmv_size_valid` |
| clip end/duration/timing/overlap | ✅ ported | `td_tmv_clip_*` / `_duration` / `_no_overlap` |
| attribute ranges (opacity/volume/color/scale/text) | ✅ ported | `td_tmv_clip_attrs_valid` / `_text_size_valid` |
| freeze-frame clamps | ✅ ported | `td_tmv_freeze_*` |
| VAAPI export argv | ✅ ported | `td_tmv_export_args` |
| media import/probe + project persistence | ⬜ | ต้องมี ffprobe + store |
| render graph/preview/export jobs | ⬜ | ต้องมี FFmpeg runner |
| HTTP API + UI/timeline | ⬜ | ต้องมี HTTP + `libtd-widget` + video decode |
