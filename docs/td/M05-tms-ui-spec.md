# M0.5 — TMS screen & feature spec (native C target)

สถานะ: สเปกหน้าจอ/ฟีเจอร์ของ TMS (Time Mini Stream) — ยังไม่เริ่มโค้ด native
อ้างอิง: [M05-app-migration.md](M05-app-migration.md) · ซอร์สเดิม `App/TMS/`
(`web/index.html`, `web/css/style.css`, `web/js/app.js`, `web/js/*`,
`src/*` — KMS capture, scrcpy, ffmpeg/RTMP, recording, overlay, TTS)

TMS คือสตูดิโอสตรีม: จับภาพหน้าจอ DRM/KMS หรือ Android (scrcpy), แสดง preview,
อัด MP4, สตรีม RTMP 30/60 FPS, web overlay, ไมโครโฟน + noise reduction,
เสียงระบบ, และ TikTok-comment TTS (Azure Speech)

---

## 1. Design tokens

| หัวข้อ | ค่า |
|---|---|
| ฟอนต์ | Kanit 400/500/600/700, base 13px/1.5 |
| พื้นหลัง | `--bg #0e0e11`, toolbar `--bg-1 #141417`, panel `#141417` |
| surface | `--bg-2 #1a1a1e`, `--bg-3 #222226` |
| เส้นขอบ | `--border #2c2c32`, soft `#222226` |
| ตัวอักษร | `--text #f1f1f4`, `--muted #9c9ca6` |
| สีเน้น | `--accent #ff8a1e`, dim `#e26e00`, light `#ffc061` |
| อันตราย | `--danger #ff7a6e` |
| มุม | 0 (ทุกอย่าง), scrollbar กว้าง 10px พื้น `--bg-3` |
| mono | `ui-monospace, SFMono-Regular, Consolas, monospace` (ตัวเลข/สถานะ) |

---

## 2. Layout

` .app`: grid 2 แถว `64px minmax(0,1fr)`

### 2.1 Toolbar (64px)
- ช้าย: brand (ไอคอน + “TMS” + คำอธิบาย) — min-width 210px
- กลาง: pill สถานะ (`IDLE`/`LIVE`/`starting`/`error`), TTS status
  (“Stopped · Queue 0 · Played 0 · Failed 0”, จุดสถานะสี)
- ขวา: **TTS Settings**, **Start TTS**, **Start stream** (primary, min-width 130px;
  ตอนไลฟ์เป็นปุ่มแดง “Stop stream”)

### 2.2 Studio layout
`grid-template-columns: minmax(0,1fr) 338px`, gap 18px, padding 20px
(≥1500px → 370px; ≤940px → 300px; ≤720px → คอลัมน์เดียว)

**คอลัมน์ซ้าย (stage):**
- **Screen preview** panel
  - หัว “Screen preview” + meta (“Screen off”/ขนาด/KMS)
  - preview frame aspect 16:9 พื้นดำ + canvas
  - Android layer overlay (canvas, ลาก/ย่อ/ขยาย)
  - web overlay layers (HTML overlay ในกรอบ preview)
- **Stream overview** panel (ซ่อนจนเริ่มสตรีม)
  - Duration, Encoded frame rate (FPS), Encoded video bitrate (kbps),
    Frames encoded
  - Dropped frames, Encoder, Destination
- notice line (status/error)

**คอลัมน์ขวา (controls, scroll):**
1. **Scene**: Source `Screen` / `Android · scrcpy`
   - Screen: DRM/KMS display select + Refresh, Capture screen
   - Screen recording: timer `00:00`, Record screen, hint
     “1920×1080 · 60 fps · H.264 MP4…”
   - Desktop output volume slider 0–200% + captured level meter (dBFS)
   - Android: device select + Refresh, bitrate (50/24/12/8/4 Mbps), Connect,
     Update scrcpy, “Target 60 FPS · Android frames N FPS”
2. **Destination**: Stream URL + Save, frame rate select (30/60), hint
3. **Recordings**: Refresh, list (ชื่อ/ขนาด/เวลา, play/download/delete), empty hint
4. **Web overlays**: “+ Add”, list (ลำดับ, แสดง/ซ่อน), ชื่อ, URL + Load,
   opacity 0–100, Reset crop, ปุ่มขึ้น/ลง/ลบ; hint การลาก/ย่อ/ครอป
5. **Microphone**: Turn on/off, device select, input level meter + gate marker,
   sensitivity 0–400% (default 150%), voice threshold 0–100 + Auto tune,
   close voice focus 0–100 (default 40%), noise reduction switch

**TTS Settings page** (แทน studio เมื่อเปิด):
- TikTok gateway: username, EulerStream API key (password), hint (เริ่ม 10s หลัง Start TTS)
- Azure Speech: key (password), hint (Thai · Premwadee, Southeast Asia),
  reading speed 50–200% (slider log scale)
- Save settings, test text + “Play test”
- TTS status: Stopped/Starting in Ns/Starting/Running/Error

---

## 3. พฤติกรรมหลัก

| ฟีเจอร์ | รายละเอียด |
|---|---|
| Screen capture | เลือก DRM/KMS display, `POST /api/desktop/start`; preview frame; stop |
| Recording | เริ่มได้หลัง capture; `POST /api/recording/start` → MP4 (H.264, 60fps); poll สถานะ, timer; list/download/delete |
| Stream | ต้องมี video source + RTMP URL; `POST /api/stream/start` → ffmpeg → RTMP; poll `/api/stream` ทุก ~1s; stats |
| Android | scrcpy device list/connect/update/stop; overlay ลาก/ย่อ; bitrate |
| Mic | enumerate devices, start/stop, meter RMS→dBFS, sensitivity/gate/near-voice, noise reduction (TMS DSP), auto tune |
| Desktop audio | volume 0–200%, captured level meter |
| Web overlays | add/remove/reorder/enable, URL load, opacity, drag/resize/crop (Shift คงสัดส่วน, Ctrl ครอป) |
| TTS | ตั้งค่า key/username/rate, start/stop gateway, queue status, play-next audio, test, events |
| Quality | 30/60 FPS มีผลทั้ง capture/android/overlay/preview/RTMP; เปลี่ยนก่อนเริ่มสตรีม |
| Persistence | config (RTMP URL, quality, mic, TTS settings) เก็บฝั่ง server, owner-only |

---

## 4. Backend / API surface

| กลุ่ม | Endpoints |
|---|---|
| health/config | `GET /api/health`, `GET/PATCH /api/config` |
| TTS | `GET/PATCH /api/tts`, `POST /api/tts/start|stop|test|play-next|complete`, `POST /events` |
| Android | `GET /api/android`, `GET /api/android/devices`, `POST /api/android/start|update|stop`, `PATCH /api/android` |
| Desktop | `GET /api/desktop`, `GET /api/desktop/displays`, `POST /api/desktop/start|stop` |
| Recording | `GET /api/recording`, `POST /api/recording/start|stop`, `GET /api/recordings`, `GET/DELETE /api/recordings/:id[/file]` |
| Overlay | `GET/POST /api/overlay`, `POST /api/overlay/add|reorder`, `DELETE /api/overlay/:id` |
| Stream/audio | `GET /api/stream`, `GET /api/audio/status|sources`, `POST /api/audio/monitor/start|stop`, `POST /api/audio/microphone|volume`, `POST /api/stream/start|stop` |

Backend เดิมพึ่ง: DRM/KMS capture, `scrcpy`, `ffmpeg` (RTMP/H.264/VAAPI?),
ALSA/Pulse (mic/desktop), Azure Speech + EulerStream (TTS), และ browser overlay
(Chromium) — ทุกตัวเป็น external/OS dependency

---

## 5. การ map ไปเป็น native C + ช่องว่าง

| องค์ประกอบ | native |
|---|---|
| toolbar/panels/controls | `td_scene` + widget |
| preview frame | texture จาก KMS dumb buffer หรือ decoder |
| meters | วาด rect ตามระดับ RMS |
| overlay layers | ต้องมี web renderer (เดิม Chromium) — หนักมาก |
| Android scene | ต้องมี scrcpy client/video decode |
| capture/record/stream | ใช้ DRM/KMS + FFmpeg (process ภายนอก) |
| mic DSP | พอร์ต denoiser/gate/near-voice เป็น C (pure DSP, test ได้) |
| TTS | HTTP/WebSocket client (Azure/EulerStream) — ต้องมี TLS/WS |

ช่องว่างใหญ่: **web overlay** (HTML), **scrcpy** (H.264 decode), **FFmpeg**,
**TLS/WebSocket** สำหรับ TTS — บางส่วนอาจต้องคง helper ภายนอก

> TMS เป็นแอปที่พึ่ง external process/OS มากที่สุด; การย้าย UI ทำได้ แต่ feature
> หลังบ้าน (overlay/scrcpy/TTS) ต้องมีแผนแยกต่อ feature

---

## 6. Feature checklist

- [x] Screen capture (DRM/KMS) + preview + stop
- [x] Android source (scrcpy): device/bitrate/connect/update, draggable overlay
- [x] Screen recording (MP4) + recordings list/play/download/delete
- [x] RTMP stream 30/60 FPS + stats (fps/kbps/frames/dropped/encoder)
- [x] Desktop audio monitor/volume + mic meter/sensitivity/gate/near-voice/NS
- [x] Web overlays (add/load/opacity/move/resize/crop/reorder)
- [x] TTS settings + gateway + queue + play-next + test
- [ ] ภาพเปรียบเทียบ UI เดิม vs native (ต้องมี native ก่อน)

---

## 9. ความคืบหน้า native (2026-12-13)

โมดูล `App/TD/modules/td-tms` (prog, dep `libtd-core`) — pure models:

| ส่วน | สถานะ | ที่อยู่ |
|---|---|---|
| RTMP URL + VAAPI device + stream config | ✅ ported | `td_tms_rtmp_normalize` / `_vaapi_device_valid` / `_stream_config_valid` |
| capture/publisher/recorder/remux/transcode argv | ✅ ported | `td_tms_*_args` |
| Android scene settings + scrcpy argv | ✅ ported | `td_tms_phone_*` / `_scrcpy_args` |
| overlay validation | ✅ ported | `td_tms_overlay_valid` |
| recording probe rules | ✅ ported | `td_tms_recording_valid` |
| capture/audio workers + FFmpeg/scrcpy execution | ⬜ | ต้องมี hardware/approval |
| TTS + HTTP API + UI | ⬜ | ต้องมี engine + หน้าต่าง TUI-style (`td-tms --ui`) |
