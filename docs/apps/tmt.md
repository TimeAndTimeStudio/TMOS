# TMT — Time Mini Terminal

อัปเดต 2026-11-12 · พอร์ต **8655** · bundle: `output/apps/TMT/tmt-1.0.0`

## แอปนี้คืออะไร

Terminal (web + backend): keyboard/mouse mapping, config, bashrc handling, server กับ terminal backend; มี `bin/` สำหรับ build tools (pty_helper สร้างโดย `build.sh`)

## โฟลเดอร์และหน้าที่

| พาธ | หน้าที่ |
|---|---|
| `src/index.js` | entry/server |
| `src/core/` | core logic (config, keyboard/mouse, terminal) |
| `src/terminal/`, `src/server/` | terminal backend + server |
| `web/` | UI |
| `bin/` | build tools รันไทม์ (เช่น pty_helper) |
| `build.sh` | สร้าง build tools (ต้องมีก่อน pack) |
| `install-deps.sh` | deps |
| `run-tmt.sh` | สตาร์ต server แล้วเปิด binary, พอร์ต 8655 |
| `tests/` | `bashrc.test.js`, `config.test.js`, `core.test.js`, `keyboard.test.js`, `mouse.test.js`, `server.test.js`, `term.test.js`, `terminal.test.js` |
| `validate-web-bundle.cjs` | ตรวจ web bundle หลัง pack |

## วงรอบแก้ → เห็นผล

```bash
# แก้ใน src/ หรือ web/ แล้ว:
node --test App/TMT/tests/*.cjs
TMOS_DATA_ROOT=$HOME/Documents/EDIT/TMOS-data bash App/TMT/update.sh   # ใช้เมื่อ bundle มีอยู่แล้ว
# ต้องรัน bash App/TMT/build.sh ใหม่ถ้าเปลี่ยน pty_helper/build tools แล้วจึง pack/update
# รีสตาร์ต instance ด้วย PID เท่านั้น
```

## Build / Pack / Update / Run

- ขั้นแรก `build.sh` (สร้าง pty_helper), แล้ว `pack.sh`; `update.sh` restage ไฟล์ src/web (ไม่สร้าง binary ใหม่ — ต้องรัน build.sh ก่อนถ้าแก้ C)
- รันจริง `run-tmt.sh`

## Test

`App/TMT/tests/*.test.js` — รัน `node --test`; `validate-web-bundle.cjs` ตรวจ bundle แยก

ดูกฎร่วมระหว่างแอปที่ [developing-apps.md](../developing-apps.md)
