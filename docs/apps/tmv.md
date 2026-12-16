# TMV — Time Mini Video

อัปเดต 2026-11-18 · พอร์ต **8656** · bundle: `output/apps/TMV/tmv-1.0.0`

## แอปนี้คืออะไร

Video editor: ตัดต่อ 60 FPS, split/trim, **freeze frame (ตรึงภาพ)**, voiceover, mic noise reduction, model animation และ export ผ่าน VA-API

## Freeze frame

- วาง playhead ในคลิปวิดีโอ/ภาพ แล้วกด **Freeze** (หรือ `F`)
- server ดึงเฟรมจริงด้วย FFmpeg เป็น PNG ที่ `POST /api/projects/:id/freeze-frame`
- split คลิปเป็นก่อน/หลัง, แทรกภาพนิ่ง (ค่าเริ่มต้น 3 วินาที) และ ripple คลิปที่อยู่หลังจากนั้นใน track เดียวกัน
- แก้ระยะเวลาใน Inspector (`Freeze duration`) แล้ว ripple ใหม่
- ภาพนิ่งถูกเก็บใน media library; `defaultDuration` ใช้ตอนลากลง timeline และ `duration` 60 วินาทีรองรับการขยาย
- เสียงช่วง freeze จะเงียบ (เสียงตัดตามคลิป A/B)

## โฟลเดอร์และหน้าที่

| พาธ | หน้าที่ |
|---|---|
| `public/` | UI (index.html + client) |
| `server.js` | backend server (พอร์ต 8656) |
| `run-tmv.sh` | สตาร์ต server แล้วเปิด binary |
| `output/`, `uploads/` | พื้นที่ render/uploads เวลาทำงาน |
| `tests/` | `exec-output.test.js`, `freeze-frame.test.js`, `mic-noise-reduction.test.js`, `model-animation.test.js`, `vaapi-export.test.js`, `voiceover.test.js` |

## วงรอบแก้ → เห็นผล

```bash
# แก้ใน public/ หรือ server.js แล้ว:
node --test App/TMV/tests/*.test.js
TMOS_DATA_ROOT=$HOME/Documents/EDIT/TMOS-data bash App/TMV/update.sh
# รีสตาร์ต instance ด้วย PID เท่านั้น
```

## Build / Pack / Update / Run

- `build.sh` / `pack.sh` / `update.sh` ตาม convention; รันจริง `run-tmv.sh`
- ถ้าแก้ `server.js` ต้อง restage src ให้ครบ (update.sh) — ไม่งั้น instance เก่าใช้โค้ดเก่า

## Test

`App/TMV/tests/*.test.js` — ครอบ exec-output, freeze frame (args/clamp/media duration/validation), noise reduction, model animation, VA-API export, voiceover; ยังต้องตรวจการอัดเสียง/export บนฮาร์ดแวร์เป้าหมาย (VA-API)

ดูกฎร่วมระหว่างแอปที่ [developing-apps.md](../developing-apps.md)
