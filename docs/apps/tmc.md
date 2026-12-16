# TMC — App Center

อัปเดต 2026-11-12 · พอร์ต **8650** · bundle: `output/apps/TMC/tmc-1.0.0`

## แอปนี้คืออะไร

App Center ของ TMOS: ตั้งค่า wallpaper, ดูสถานะ server แอป, จัดการ dnf/package sources และเปิดแอปอื่น เปิดเป็นหลายหน้าต่างได้ (managed nav + หน้าต่างแบบ singleton กำหนดเอง)

## โฟลเดอร์และหน้าที่

| พาธ | หน้าที่ |
|---|---|
| `src/index.js` | HTTP server + CSP + routing หน้า sub-page (wallpaper/servers/dnf) |
| `src/mirrors.js` | อ่าน config mirror: `TMOS_MIRRORS_JSON` → `config/mirrors.json` → `/etc/tmos/mirrors.json` (preset เท่านั้น) |
| `src/wallpaper.js`, `src/services.js`, `src/app-process.cjs` | backend ตั้ง wallpaper, สถานะแอป, จัดการ process |
| `web/` | UI: `index.html`, `wallpaper.html`, `servers.html`, `dnf.html` + CSS (dark) |
| `scripts/stage-runtime.cjs` | stage runtime เข้า bundle (เรียกโดย update.sh) |
| `run-tmc.sh` | สตาร์ต server `node src/index.js` รอ `http://127.0.0.1:8650/api/apps` แล้วเปิด binary แอป |

## วงรอบแก้ → เห็นผล

```bash
# แก้ใน src/ หรือ web/ แล้ว:
node --test tests/test-tmc-*.cjs            # ชุดกลาง + เฉพาะ TMC
TMOS_DATA_ROOT=$HOME/Documents/EDIT/TMOS-data bash App/TMC/update.sh   # restage bundle
# รีสตาร์ต instance ที่รันอยู่ด้วย PID เท่านั้น (ดู developing-apps.md ห้าม pkill -f)
```

## Build / Pack / Update / Run

- `build.sh` — deps/runtime; `pack.sh` — สร้าง bundle ครั้งแรก; `update.sh` — restage src+web ใหม่ลง bundle ที่มีอยู่ (ปกติใช้ตัวนี้ตอนแก้ไฟล์)
- รันจริง: `run-tmc.sh` ใน bundle (ต้องมี Wayland session)

## Test

ชุดกลาง `node --test tests/*.cjs` (ครอบ `test-tmc-*.cjs`); GUI จริงยังต้องตรวจบน desktop ที่ติดตั้ง (เปลี่ยน wallpaper, lifecycle, สถานะ server)

## ข้อควรระวัง/กฎเฉพาะ (สำคัญ)

| กฎ | รายละเอียด |
|---|---|
| **ไม่มี emoji ใน web** | HTML/CSS/JS ของ TMC ห้ามมีอีโมจิ ใช้ข้อความ/สัญลักษณ์ล้วน |
| **CSP แบบเข้ม** | `src/index.js` ตั้ง `style-src 'self' 'sha256-D9vx7F2VwawoWN5dfE81UD5DTQah4OAEhu4WFaPNV20='` — **hash นี้คือของ `<style>html{background:#101010;color-scheme:dark}</style>` เท่านั้น**. ถ้าแก้เนื้อหา `<style>` block ต้องคำนวณ hash ใหม่และอัปเดตใน `src/index.js` (CSP3 hash ใช้กับ `<style>` block ได้ ไม่ใช้กับ `style=""` attribute) |
| **พื้นหลัง dark กัน white-flash** | ทุกหน้า `<head>` ปิดท้ายด้วย `<style>html{background:#101010;color-scheme:dark}</style>` — ห้ามใช้ `style=""` inline |
| **dnf path ไม่ wrap** | `.dnf-heading code` ต้อง `white-space:nowrap` + สี `#9cc5ff` แบบไม่กล่อง (พาธ repo อยู่บรรทัดเดียว) |
| **wallpaper Copy button** | ถูกลบแล้ว — อย่าใส่กลับ |
| **หน้าต่าง/การนำทาง** | nav buttons + singleton windows; อย่าเพิ่มปุ่ม back บนหน้า sub-page |
| **mirror = preset เท่านั้น** | UI เลือก mirror จาก `config/mirrors.json` (official/huawei/freedif) — ห้ามช่องกรอก URL เอง |

ดูกฎร่วมระหว่างแอปที่ [developing-apps.md](../developing-apps.md)
