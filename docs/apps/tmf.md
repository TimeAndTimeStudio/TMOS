# TMF — Time Mini File

อัปเดต 2026-11-19 · พอร์ต **8651** · bundle: `output/apps/TMF/tmf-1.0.0`

## แอปนี้คืออะไร

File manager: browse/operations/delete/progress/seek, open-with, disk policy. UI เป็นเว็บ dark `#0e0e11` (TMF CSP ใช้ `'unsafe-inline'` ไม่ต้อง hash)

## โฟลเดอร์และหน้าที่

| พาธ | หน้าที่ |
|---|---|
| `src/index.js` | entry/server |
| `src/core/`, `src/files/` | ตรรกะ core และ file operations |
| `src/disks.js`, `src/disk-actions/`, `src/disk-policy.js`, `src/disk-worker.js`, `src/install-disk-policy.js` | ตรรกะดิสก์, policy และการติดตั้ง policy |
| `src/server/` | server layer |
| `web/` | UI (index + subpages, dark) |
| `portal/` | assets/portal (เปิดไฟล์/ผู้ถือสิทธิ์) |
| `run-tmf.sh` | สตาร์ต server แล้วเปิด binary, พอร์ต 8651 |
| `install.sh`, `install-policy.sh`, `install-deps.sh` | ติดตั้ง runtime/policy สำหรับระบบ |
| `tests/` | regression เฉพาะ TMF (`core`, `files`, `rules`, `server`, `web`) |

## วงรอบแก้ → เห็นผล

```bash
# แก้ใน src/ หรือ web/ แล้ว:
node --test App/TMF/tests/*.cjs tests/*.cjs      # เฉพาะแอป + ชุดกลาง
TMOS_DATA_ROOT=$HOME/Documents/EDIT/TMOS-data bash App/TMF/update.sh   # restage bundle
# รีสตาร์ต instance ด้วย PID เท่านั้น (ดู developing-apps.md)
```

## Build / Pack / Update / Run

- `pack.sh` — bundle ครั้งแรก; `update.sh` — restage src+web ใหม่; `install-deps.sh` — deps ตอนติดตั้งระบบ
- รันจริง: `run-tmf.sh` ใน bundle (ต้องมี Wayland session)

## Test

`App/TMF/tests/` แยกหมวด (core/files/rules/server/web); ล่าสุดยังต้องตรวจ bundle/runtime จริงและไฟล์จริง รวม cleanup เมื่อปิดแอป

## ข้อควรระวัง/กฎเฉพาะ

- **สร้างพาร์ทิชันใช้ free-space chunk ที่ใหญ่ที่สุด**: `performPartitionAction()` อ่าน `parted print free` ไม่ได้เริ่มหลังพาร์ทิชันสุดท้าย จึงใช้พื้นที่ที่เพิ่งลบจากพาร์ทิชันกลางดิสก์ได้ และ clamp ปลายที่ `diskMiB - 1` ไว้ให้ backup GPT
- **พื้นหลัง dark กัน white-flash**: ทุกหน้า `<head>` ปิดท้ายด้วย `<style>html{background:#0e0e11;color-scheme:dark}</style>` — TMF ตั้ง CSP `'unsafe-inline'` จึงคุมด้วย block ได้ปกติ ห้ามใช้ `style=""` attribute
- ระวัง delete/progress/seek ต้องมี cleanup ครบเมื่อปิดแอป (ดูสถานะใน `docs/apps-and-gnome-status.md`)

ดูกฎร่วมระหว่างแอปที่ [developing-apps.md](../developing-apps.md)
