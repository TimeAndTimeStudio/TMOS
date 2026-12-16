# TMSSH — Time Mini SSH

อัปเดต 2026-11-12 · พอร์ต **8657** · bundle: `output/apps/TMSSH/tmssh-1.0.0`

## แอปนี้คืออะไร

SSH client บน OpenSSH แบบ static ในตัว (ไม่พึ่ง OpenSSH ของระบบ): เชื่อมต่อ/terminal ถ่ายโอนผ่าน ssh ที่ bundled (+ `install-openssh.sh` สำหรับเครื่องที่ต้องการ)

## โฟลเดอร์และหน้าที่

| พาธ | หน้าที่ |
|---|---|
| `src/index.js` | entry/server |
| `src/ssh/`, `src/terminal/`, `src/core/`, `src/server/` | ssh/terminal/core/server logic |
| `web/` | UI |
| `bin/`, `lib/` | OpenSSH static binary + libs |
| `install-openssh.sh` | ติดตั้ง/จัดเตรียม ssh (ดู OPENSSH_VERSION) |
| `install-deps.sh`, `install-deps.sh` | deps |
| `run-tmssh.sh` | สตาร์ต server แล้วเปิด binary, พอร์ต 8657 |
| `tests/` | `ssh-command.test.js` ฯลฯ |

## วงรอบแก้ → เห็นผล

```bash
# แก้ใน src/ หรือ web/ แล้ว:
node --test App/TMSSH/tests/*.cjs
TMOS_DATA_ROOT=$HOME/Documents/EDIT/TMOS-data bash App/TMSSH/update.sh
# รีสตาร์ต instance ด้วย PID เท่านั้น
```

## Build / Pack / Update / Run

- `build.sh` / `pack.sh` / `update.sh` ตาม convention; ถ้าเปลี่ยน OpenSSH เองให้ดู `OPENSSH_VERSION` + `install-openssh.sh` (รันก่อน pack ถ้าต้องการ binary ใหม่)
- ระวัง: `bin/`+`lib/` เป็น dependency จริงของ ssh — ห้ามลบ/รีเนมโดยไม่ได้ทดสอบเชื่อมต่อจริง

## Test

`App/TMSSH/tests/` — รัน `node --test`; ยังต้องทดสอบเชื่อมต่อ SSH จริงกับ host เป้าหมาย

ดูกฎร่วมระหว่างแอปที่ [developing-apps.md](../developing-apps.md)
