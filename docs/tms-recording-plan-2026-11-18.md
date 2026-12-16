# แผนเพิ่มฟีเจอร์อัดหน้าจอใน TMS (1920×1080 @ 60fps H.264 MP4)

วันที่: 2026-11-18
สถานะ: **ลงโค้ดแล้ว — รอทดสอบบนฮาร์ดแวร์จริง** (ไม่เพิ่มแพ็กเกจ; แผน TMV เดิมถูกลบแล้ว)

## 1) เป้าหมาย

เพิ่มปุ่มอัดหน้าจอในแอป TMS โดยใช้ระบบจับภาพเดิม (DRM/KMS + `tms-kms-media`)
ให้ได้ไฟล์:

- 1920×1080 (ค่าคงที่ของ media engine)
- 60/1 fps คงที่
- H.264 ใน MP4 (`yuv420p`, `+faststart`)
- เสียงระบบ + ไมค์ตามสถานะใน UI (ค่าเริ่มต้น: เปิดเสียงระบบ, ไมค์ตามที่ผู้ใช้เปิด)
- บันทึกได้โดยไม่ต้องมี RTMP; fast path copy video โดยไม่ transcode และจะ transcode ครั้งเดียว
  ด้วย VA-API เฉพาะเมื่อ source ไม่ใช่ 60/1 (เช่น 59.94/30/50 Hz)
- หยุด/ปิดแอปกลางทางแล้วไม่มี process ค้าง และไฟล์ชั่วคราวถูกจัดการ

## 2) ระบบเดิมที่ใช้ซ้ำ

- `src/scenes/desktop-capture.js` → `startPublisher()` เรียก
  `tools/tms-kms-media --run <displayId> <fps>` แล้ว pipe Matroska H.264 ออกทาง stdout
- `src/media/tms-kms-media.c` → `h264_vaapi` CBR 4.5 Mbps, 1920×1080, timebase 1/fps,
  mux เป็น Matroska ทาง `pipe:1`
- `src/audio/native-capture.js` → ผสมเสียงระบบ (monitor) + ไมค์ เป็น s16le 48 kHz mono
  ส่งเข้า FFmpeg ทาง fd 3 (pattern เดียวกับ `src/stream/session.js`)
- `src/stream/ffmpeg.js` → pattern `-c:v copy` + AAC 128k
- `/api/desktop/start` เลือกจอและเริ่ม preview; `/api/desktop/stop` หยุด

## 3) สถาปัตยกรรม

```
/api/recording/start
  ├─ desktop.startPublisher({fps:60, destination: recorder.stdin})
  │    └─ tms-kms-media --run <display> 60  →  Matroska H.264 (stdout)
  ├─ native-audio (PCM 48k mono) → fd 3
  └─ ffmpeg recorder:
       -f matroska -i pipe:0  [-f s16le ... -i pipe:3]
       -map 0:v:0 [-map 1:a:0] -c:v copy [-c:a aac -b:a 128k]
       -f matroska .recording-<id>.mkv

/api/recording/stop
  ├─ หยุด capture (SIGTERM → Matroska trailer) + หยุดเสียง
  ├─ รอ FFmpeg ปิดไฟล์ .mkv
  ├─ remux: ffmpeg -i .mkv -map 0 -c copy -movflags +faststart <id>.mp4
  ├─ ffprobe ตรวจ 1920×1080, h264, 60/1, duration > 0
  ├─ ถ้า source ไม่ใช่ 60/1 (เช่น 59.94/30/50 Hz) → transcode ครั้งเดียว
  │    fps=60, h264_vaapi CQP 22 แล้วตรวจซ้ำ
  └─ ลบ .mkv, เขียน sidecar .json
```

### State machine

`idle → starting → recording → finalizing → ready | failed`

- 1 recording ต่อโปรเซส
- เริ่มซ้ำ → 409; หยุดตอน idle → 409
- ระหว่างอัด ห้าม start stream และห้าม start/stop DRM/KMS capture
- ระหว่าง stream ห้ามเริ่มอัด (ใช้ media engine ตัวเดียวกัน)
- shutdown: หยุด capture → ปิด FFmpeg → พยายาม remux ให้จบ

### ที่เก็บไฟล์

- ค่าเริ่มต้น: `~/Videos/TMS` (override ด้วย `TMS_RECORDINGS_DIR`)
- ชื่อ: `TMS-YYYY-MM-DD_HH-MM-SS.mp4`
- ไฟล์ชั่วคราว: `.recording-<id>.mkv` (ลบทิ้งหลัง remux สำเร็จ)
- sidecar: `<id>.json` เก็บ width/height/fps/duration/size/audio

### ขีดจำกัด

- ความยาวสูงสุด 60 นาที (หยุดอัตโนมัติ)
- ดิสก์ว่างต่ำกว่า 2 GiB → หยุดอัตโนมัติพร้อม error
- ตรวจทุก 5 วินาที

## 4) API

| method | path | ผล |
|---|---|---|
| POST | `/api/recording/start` | เริ่มอัด คืน status |
| POST | `/api/recording/stop` | หยุด + remux + ตรวจไฟล์ |
| GET | `/api/recording` | status ล่าสุด |
| GET | `/api/recordings` | รายการไฟล์ |
| GET | `/api/recordings/:id/file` | เล่น/ดาวน์โหลด (รองรับ Range) |
| DELETE | `/api/recordings/:id` | ลบไฟล์ + sidecar |

body ของ start: `audio`, `desktopVolume`, `micEnabled`, `micDevice`,
`micVolume`, `micGate`, `noiseSuppression` (ค่าอื่นปฏิเสธ)

## 5) UI

- ปุ่ม `Record screen` ใต้ปุ่ม Capture screen
- ระหว่างอัด: ปุ่มเป็น Stop, แสดงเวลา `MM:SS`, ข้อความ `1920×1080 · 60 fps`
- ปิด Start stream / Capture screen ระหว่างอัด
- หลังหยุด: แจ้งพาธไฟล์ + refresh รายการ
- panel `Recordings`: ชื่อ, เวลา, ขนาด, ปุ่ม Play/Delete
- error ที่ต้องแสดง: ยังไม่เริ่ม capture, stream กำลังทำงาน, media engine ล้ม,
  FFmpeg/remux ล้ม, ไฟล์ไม่ผ่าน ffprobe, ดิสก์เต็ม, เสียงระบบไม่พร้อม

## 6) เทสต์

เพิ่ม `tests/recording/`:

1. `buildRecorderArgs()`: matroska input, `-c:v copy`, AAC เมื่อเปิดเสียง, output `.mkv`
2. `buildRemuxArgs()`: `-c copy`, `+faststart`, MP4
3. `validateRecordingProbe()`: ผ่านเฉพาะ 1920×1080, h264, 60/1; ปฏิเสธ 30/1, 1280×720, VP9
4. state machine: start ซ้ำ 409, stop ตอน idle 409, start→stop→ready
5. ความล้มเหลว: FFmpeg/capture ล้ม → state failed และไฟล์ชั่วคราวถูกลบ
6. path traversal: id ที่มี `/` หรือ `..` ถูกปฏิเสธ
7. conflict: stream บิซี่ / recording บิซี่

รัน: `node --test tests/recording/*.test.js` และ regression เดิม

## 7) ข้อจำกัดที่รู้ล่วงหน้า

- บิตเรตคงที่ 4.5 Mbps ตาม media engine เดิม (phase 2: เพิ่มตัวเลือกบิตเรต/คุณภาพ)
- อัดพร้อมไลฟ์สตรีมไม่ได้ในเฟสนี้ (phase 2: tee ไป RTMP + ไฟล์)
- cursor ขึ้นกับว่า KMS compositor รวม cursor plane; ต้องตรวจบนฮาร์ดแวร์จริง
- ต้องเริ่ม Capture screen และเลือกจอก่อนกดอัด
- ยังต้องทดสอบบน AMD/Intel จริง (polkit, lock/unlock, frame pacing)
- ถ้า source ไม่ใช่ 60/1 จะเสียเวลา transcode ตอนหยุด (one extra VA-API encode)

## 8) สถานะทดสอบ

- `node --test $(find App/TMS/tests -name '*.test.js')` → **163/163 ผ่าน**
- ยังไม่ได้รันบนเครื่องจริงเพราะ environment พัฒนาไม่มี `tms-kms-media`/broker ที่ build แล้ว
- ต้องทดสอบ: อัด 15 วินาทีบน 60Hz, ตรวจ `ffprobe` 1920×1080@60/1,
  ทดสอบ 30Hz เพื่อยืนยัน fallback, กด Deny polkit, ปิดแอประหว่างอัด, ดิสก์เต็ม

## 9) ไฟล์ที่แตะ

- `App/TMS/src/recording/media.js` (ใหม่)
- `App/TMS/src/recording/session.js` (ใหม่)
- `App/TMS/src/server/routes.js`
- `App/TMS/src/index.js`
- `App/TMS/web/index.html`
- `App/TMS/web/js/app.js`
- `App/TMS/web/css/style.css`
- `App/TMS/tests/recording/*.test.js` (ใหม่)
- `docs/tms-recording-plan-2026-11-18.md`
