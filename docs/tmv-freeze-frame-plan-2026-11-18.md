# แผนเพิ่มฟีเจอร์ตรึงภาพ (Freeze Frame) ใน TMV

วันที่: 2026-11-18
สถานะ: **ลงโค้ด + bundle + image build ผ่าน — รอทดสอบใน QEMU/เครื่องจริง**

## 1) เป้าหมาย

เพิ่มปุ่ม "ตรึงภาพ / Freeze" ใน TMV ให้ทำงานคล้าย CapCut:

- เลือกตำแหน่ง playhead บนคลิปวิดีโอ
- กด Freeze
- TMV สร้างภาพนิ่งจากเฟรมนั้น
- แทรกภาพนิ่งเป็นคลิปใหม่บน timeline ตามระยะเวลาที่กำหนด
- คลิปเดิมถูกแบ่งเป็น "ก่อน freeze" และ "หลัง freeze"
- คลิปหลัง freeze ถูกเลื่อนออกไปตามระยะเวลา freeze (ripple ภายใน track เดียวกัน)
- ผู้ใช้แก้ระยะเวลา freeze ได้ภายหลัง
- Undo/Redo ทำงานเป็นขั้นเดียว
- Preview และ Export ใช้ภาพนิ่งเดิมทุกเฟรม

ค่าเริ่มต้นที่เสนอ: **3 วินาที** (ปรับได้ 1–5 วินาทีในเฟสแรก)

## 2) ข้อเท็จจริงจากโค้ดปัจจุบัน

- TMV เก็บ timeline เป็น clip ใน `public/model.js`
  - `sourceIn`, `sourceOut`, `timelineStart`
  - `type`: `video` / `image` / `audio` / `text`
- คลิปภาพนิ่งรองรับอยู่แล้ว (`type:'image'`)
  - preview/export ใช้ `-loop 1 -framerate 60`
- มีฟังก์ชัน split อยู่แล้วใน `public/editor.js`
  - ตัด clip ที่ playhead เป็นสองส่วน
  - คัดลอก transform/keyframes ไปฝั่งหลัง
- `registerMedia()` ใน `server.js` รองรับ `.png/.jpg/.webp`
  - แต่กำหนด `duration=5` ให้ภาพนิ่งทุกไฟล์
- Preview frame cache ใช้ FFmpeg ดึงเฟรม ณ เวลาใน timeline
- Export ใช้ `makeRender()` + `exportArgs()` เดียวกับ preview

## 3) UX ที่เสนอ

### ปุ่ม

- เพิ่มปุ่ม `Freeze` ใน toolbar ของ clip ที่เลือก
  หรือใน inspector ใต้ `Split`
- Keyboard shortcut: `F` (ถ้าไม่ชนกับ shortcut เดิม)

### เงื่อนไขการใช้งาน

เปิดใช้เมื่อ:
- playhead อยู่ภายในคลิปวิดีโอหรือภาพนิ่ง
- track ไม่ locked
- ไม่ได้กำลังเล่น
- คลิปไม่ใช่ `text`/`audio`
- playhead ไม่ตรงขอบ clip พอดี (ต้องมีความยาวเหลือทั้งสองฝั่ง)

ถ้าไม่เข้าเงื่อนไข ให้ปุ่ม disabled พร้อม tooltip

### หลังกด Freeze

- สร้างภาพนิ่งและแทรกคลิป
- เลือกคลิป freeze ใหม่
- แสดง badge `FREEZE`
- inspector แสดงช่อง `Freeze duration` แก้ไขได้
- ถ้าระยะเวลาเปลี่ยน ให้ ripple คลิปที่อยู่หลังจากนั้นใหม่

## 4) สถาปัตยกรรม

แบ่งเป็น 2 ส่วนชัดเจน:

### 4.1 Server: สร้างภาพนิ่งจากเฟรม

เพิ่ม endpoint:

```text
POST /api/projects/:id/freeze-frame
body: { mediaId, sourceTime }
```

ข้อกำหนด:
- `mediaId` ต้องอยู่ใน project เท่านั้น
- `sourceTime` เป็นวินาที, clamp กับ duration ของ media
- ใช้ FFmpeg ดึงเฟรมเดียว:

```bash
ffmpeg -ss <sourceTime> -i <media.file> \
  -frames:v 1 -an \
  -vf "scale=1920:1080:force_original_aspect_ratio=decrease,pad=..." \
  -f image2 -vcodec png -y <new>.png
```

- บันทึกใน `project.paths.media`
- เรียก `registerMedia(project, filename, "Freeze …")`
- คืน `publicMedia()` เหมือน import
- ไม่รับ path/คำสั่งจาก client
- ใช้ `execFile` ไม่ผ่าน shell
- ลบไฟล์ถ้า FFmpeg ล้ม

หมายเหตุ: ภาพที่ได้ควรเป็นเฟรมต้นฉบับ ไม่ใช่ภาพ preview ขนาดเล็ก
เพื่อคุณภาพตอน export

### 4.2 Client: แทรกคลิปและ ripple

หลังได้ media ใหม่:

1. หา clip ที่ playhead อยู่
2. คำนวณ `source = clip.sourceIn + (playhead - clip.timelineStart)`
3. split clip เป็น A และ B (ใช้ logic เดิมของ `split()`)
4. สร้าง image clip:
   - `type:'image'`
   - `sourceId = freezeMedia.id`
   - `sourceIn = 0`
   - `sourceOut = freezeDuration`
   - `timelineStart = playhead`
   - คัดลอก `x,y,width,height,scale,rotation,opacity,blur,
     brightness,contrast,saturation` จาก pose ณ playhead
   - `keyframes: []` (ภาพนิ่งไม่ต้อง animate)
5. เลื่อน B และคลิปทั้งหมดใน track เดียวกันที่ `timelineStart >= playhead`
   ออกไป `freezeDuration`
6. เรียง clip ใน track ตาม `timelineStart`
7. `remember()` ครั้งเดียวก่อนแก้
8. `updateDuration()`, `renderTracks()`, `renderInspector()`, `renderAt()`,
   `scheduleSave()`

## 5) อัลกอริทึมแบบย่อ

```text
freezeAt(playhead, duration):
  clip = clipUnderPlayhead()
  if not allowed(clip): return error

  sourceTime = clip.sourceIn + playhead - clip.timelineStart
  media = requestFreezeFrame(clip.sourceId, sourceTime)

  remember()

  before = splitLeft(clip, playhead)
  after  = splitRight(clip, playhead)

  pose = rect(clip, mediaAt(clip), timeline, playhead)
  freezeClip = {
    id: uid(),
    sourceId: media.id,
    type: 'image',
    sourceIn: 0,
    sourceOut: duration,
    timelineStart: playhead,
    ...pose,
    keyframes: []
  }

  shiftClipsAfter(track, playhead, duration)
  track.clips.push(freezeClip)
  select(freezeClip)
  save()
```

## 6) เสียง (Audio)

เฟสแรกเสนอ:

- แบ่งคลิปวิดีโอเป็น A/B ตามปกติ
- เสียงของ A จบที่จุด freeze
- เสียงของ B เริ่มหลัง freeze
- ช่วง freeze เป็น **ภาพนิ่งไม่มีเสียง**
- ถ้าอยากได้เสียงต่อเนื่อง ให้ผู้ใช้เพิ่ม audio clip เอง

เฟสถัดไป (ถ้าต้องการ):
- freeze แบบ video-only แล้วคง audio ของคลิปเดิมต่อเนื่อง
- ต้องแยก audio track หรือสร้าง audio clip ใหม่จากช่วงเวลาเดิม
- ซับซ้อนกว่าและต้องตัดสินใจว่า audio จะ freeze/loop/continue

## 7) Keyframes และ Transform

- ภาพนิ่งใช้ pose ณ playhead เป็นค่าเริ่มต้น
- ไม่คัดลอก keyframes ไปยัง freeze clip
- คลิป B ยังคง keyframes เดิม (เวลา keyframe เป็น local ไม่ต้องเลื่อน)
- คลิป A ถูก trim ที่ playhead
- ถ้าคลิปมี animation ตำแหน่ง/ขนาด ภาพนิ่งจะหยุดที่ pose นั้น
- Text overlay ที่อยู่นอกคลิปยังเล่นต่อตาม timeline ปกติ

## 8) ระยะเวลาและข้อจำกัดของภาพนิ่ง

ปัจจุบัน `registerMedia()` ให้ภาพนิ่ง duration = 5 วินาที

ทางเลือก:

| ทาง | ผล |
|---|---|
| จำกัด freeze 1–5 วินาที | ใช้โค้ดเดิม ไม่ต้องแก้ media |
| เปลี่ยนภาพนิ่งทุกไฟล์เป็น duration 3600 | ยืดหยุ่นกว่า แต่กระทบพฤติกรรมเดิม |
| ตั้ง duration ของ media ที่สร้างใหม่เป็น max(60, freezeDuration) | เฉพาะ freeze frame |

แผนนี้เสนอ **ทางที่ 3** เพื่อไม่กระทบภาพนิ่งที่ผู้ใช้ import
และรองรับ freeze ที่ยาวกว่า 5 วินาทีในอนาคต

## 9) UI

- ปุ่ม `Freeze` ใน clip toolbar
- ปุ่ม disabled พร้อม tooltip เมื่อใช้ไม่ได้
- ระหว่างรอ FFmpeg: `Creating freeze frame…`
- Error ที่ต้องแสดง:
  - playhead ไม่อยู่ในคลิป
  - คลิปเป็น text/audio
  - track locked
  - FFmpeg ล้ม
  - ดิสก์เต็ม
- หลังสร้าง: selected freeze clip + badge `FREEZE`
- Inspector:
  - `Freeze duration` (1–5s)
  - เปลี่ยนแล้ว ripple
- Media library:
  - แสดงภาพนิ่งที่สร้าง พร้อมชื่อ `Freeze <source> <time>`

## 10) API ที่เสนอ

| method | path | body | ผล |
|---|---|---|---|
| POST | `/api/projects/:id/freeze-frame` | `{mediaId, sourceTime}` | media object ของภาพนิ่ง |
| DELETE | `/api/media/:id` | — | ลบภาพนิ่ง (ของเดิมมีอยู่แล้ว) |

ไม่เพิ่ม endpoint สำหรับแก้ timeline — timeline แก้ฝั่ง client ตาม pattern เดิม

## 11) เทสต์

### Unit (model/editor logic)

1. freeze กลางคลิป → ได้ A + freeze + B
2. ความยาว A/B ถูกต้อง
3. คลิปหลัง freeze ถูกเลื่อนตาม duration
4. ไม่มี clip overlap
5. freeze ที่ขอบ clip → ปฏิเสธ
6. freeze บน text/audio → ปฏิเสธ
7. freeze บน track locked → ปฏิเสธ
8. undo ครั้งเดียวคืน timeline เดิม
9. redo ทำงาน
10. freeze clip ผ่าน `model.validate()`
11. ภาพนิ่ง duration พอสำหรับ freeze

### Server

1. `freeze-frame` สร้าง PNG และ register media
2. mediaId ต่างโปรเจกต์ → 404
3. sourceTime ติดลบ/เกิน duration → clamp
4. FFmpeg ล้ม → ไม่มีไฟล์ค้าง
5. path traversal ถูกปฏิเสธ
6. ภาพนิ่งที่ได้มีความละเอียดตาม source และไม่ใช่ preview ขนาดเล็ก

### Manual

1. freeze ที่ 15s บนวิดีโอ 1080p60
2. preview แสดงภาพนิ่ง 3s
3. export ได้ไฟล์ 1920×1080@60
4. เสียงช่วง freeze เป็นไปตามนโยบาย
5. เปลี่ยน duration แล้ว timeline ขยับถูก
6. undo/redo
7. บันทึก/เปิดโปรเจกต์ใหม่ ภาพนิ่งยังอยู่

## 12) Edge cases

- playhead อยู่ที่ `timelineStart` หรือ `end(clip)` พอดี
- คลิปสั้นกว่า 2 เฟรม
- คลิปภาพนิ่งอยู่แล้ว (freeze ภาพนิ่ง = duplicate + split)
- ภาพนิ่งที่สร้างแล้วถูกลบจาก media library
- project ถูกลบระหว่างสร้างภาพ
- ดิสก์เต็มระหว่าง FFmpeg
- หลาย track ที่มีคลิปซ้อนเวลาเดียวกัน
- export ระหว่างที่ยังสร้างภาพไม่เสร็จ

## 13) เฟสงาน

| เฟส | งาน | เวลา |
|---|---|---|
| 1 | server endpoint + frame extraction + tests | 0.5 วัน |
| 2 | client split/insert/ripple + undo + tests | 1 วัน |
| 3 | UI button/inspector/badge/error | 0.5 วัน |
| 4 | manual test + export/preview | 0.5 วัน |
| 5 (option) | freeze แล้วคงเสียงต่อเนื่อง | 1–2 วัน |

## 14) ไฟล์ที่คาดว่าจะแก้

- `App/TMV/server.js` — endpoint `freeze-frame`
- `App/TMV/public/editor.js` — freeze action, split/ripple, UI
- `App/TMV/public/index.html` — ปุ่ม/tooltip
- `App/TMV/public/style.css` — badge/สถานะ
- `App/TMV/tests/freeze-frame.test.js` (ใหม่)
- `App/TMV/tests/model-freeze.test.js` (ใหม่)
- `docs/tmv-freeze-frame-plan-2026-11-18.md`
- `docs/apps/tmv.md` — เพิ่มฟีเจอร์ในรายการ

## 15) คำถามที่ต้องยืนยัน

1. ค่าเริ่มต้น 3 วินาที และปรับได้ 1–5 วินาที ใช่ไหม
2. ช่วง freeze ควรมีเสียงหรือไม่
   - แผนนี้เสนอ: เงียบ (เสียงตัดตามคลิป)
3. ภาพ freeze ควรเป็นเฟรมของคลิปเดี่ยว หรือภาพรวมทั้ง timeline
   - แผนนี้เสนอ: เฟรมของคลิปเดี่ยว + คง transform ณ playhead
4. ต้องการ ripple เฉพาะ track เดียว หรือทุก track
   - แผนนี้เสนอ: track เดียว
5. ภาพนิ่งที่สร้างควรอยู่ใน media library ให้ลบ/ใช้ซ้ำได้ ใช่ไหม
   - แผนนี้เสนอ: ใช่
