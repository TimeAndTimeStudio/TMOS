# TMS — Time Mini Stream (screen streaming)

อัปเดต 2026-11-12 · พอร์ต **8654** · bundle: `output/apps/TMS/tms-1.0.0`

## แอปนี้คืออะไร

Screen streaming: จับภาพหน้าจอผ่าน **DRM/KMS** (+ GPU compositor), native preview, audio/RTMP ผ่าน PipeWire, telemetry, overlay/scenes, TTS และ **อัดหน้าจอเป็น H.264 MP4 1920×1080@60**

## โฟลเดอร์และหน้าที่

| พาธ | หน้าที่ |
|---|---|
| `src/index.js` | entry/server |
| `src/kms/` | DRM/KMS capture + native bridge |
| `src/media/`, `src/stream/` | pipeline media และ streaming (RTMP) |
| `src/recording/` | อัดหน้าจอ H.264 MP4 (copy video + remux, VA-API fallback) |
| `src/audio/` | audio capture (PipeWire) |
| `src/overlay/`, `src/scenes/` | overlay และ scenes |
| `src/tts/` | text-to-speech |
| `src/core/`, `src/server/` | core + server |
| `web/` | UI |
| `scripts/build-kms-media.sh` | build KMS/media components |
| `scripts/check-native-bridge.sh` | ตรวจ native bridge |
| `scripts/update-scrcpy-for-image.mjs` | อัปเดต scrcpy สำหรับ image assembly |
| `run-tms.sh` | สตาร์ต server แล้วเปิด binary, พอร์ต 8654 |
| `tests/` | regression เฉพาะแอป (core/helpers/kms/media/overlay/scenes/server/stream/tts) |

## วงรอบแก้ → เห็นผล

```bash
# แก้ใน src/ หรือ web/ แล้ว:
node --test $(find App/TMS/tests -name '*.test.js')
TMOS_DATA_ROOT=$HOME/Documents/EDIT/TMOS-data bash App/TMS/update.sh
# รีสตาร์ต instance ด้วย PID เท่านั้น
```

## Build / Pack / Update / Run

- `build.sh` / `pack.sh` / `update.sh` ตาม convention; runtime/media ตรวจด้วย `scripts/check-ffmpeg-runtime.sh`, `check-native-bridge.sh`
- รันจริง `run-tms.sh`

## Test / Acceptance

- Unit/fixture test แยกหมวดตาม subsystem — ไม่แทนผลฮาร์ดแวร์จริง
- **ข้อกำหนดการยอมรับ (acceptance) อยู่ที่ [HANDOFF.md](../../HANDOFF.md)**: ต้องทดสอบ AMD/Intel real-hardware สำหรับ KMS, latency/FPS, lock/unlock, stream และ shutdown lifecycle — ยังค้างอยู่

ดูกฎร่วมระหว่างแอปที่ [developing-apps.md](../developing-apps.md)
