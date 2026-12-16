# TML — Time Mini Launcher (Minecraft)

อัปเดต 2026-11-12 · พอร์ต **8653** · bundle: `output/apps/TML/tml-1.0.0`

## แอปนี้คืออะไร

Launcher สำหรับ Minecraft: ติดตั้ง/จัดการ instance, modpack + Modrinth, Java runtime, auth, download และ mods

## โฟลเดอร์และหน้าที่

| พาธ | หน้าที่ |
|---|---|
| `src/index.js` | entry/server |
| `src/core/`, `src/instance/` | ตรรกะ core และ instance ของเกม |
| `src/minecraft/`, `src/java/` | ตรรกะ minecraft/Java versioning |
| `src/modpack/`, `src/modrinth/`, `src/mods/` | modpack/modrinth/mod handling |
| `src/download/`, `src/archive/` | download/extract |
| `src/auth/`, `src/net/`, `src/security/` | auth, network, security |
| `src/fabric/` | fabric loader |
| `web/` | UI |
| `run-tml.sh` | สตาร์ต server แล้วเปิด binary, พอร์ต 8653 |
| `tests/` | regression เฉพาะแอป (แยกตาม subsystem: archive/auth/core/download/fabric/instance/java/minecraft/modpack/modrinth/mods …) |

## วงรอบแก้ → เห็นผล

```bash
# แก้ใน src/ หรือ web/ แล้ว:
node --test App/TML/tests/*.cjs
TMOS_DATA_ROOT=$HOME/Documents/EDIT/TMOS-data bash App/TML/update.sh
# รีสตาร์ต instance ด้วย PID เท่านั้น
```

## Build / Pack / Update / Run

- `build.sh` / `pack.sh` / `update.sh` ตาม convention; รันจริง `run-tml.sh`
- เพราะมีหลาย subsystem ระวังเวลาย้ายตรรกะข้ามโฟลเดอร์ (instance↔minecraft↔mods) — test แยกหมวดช่วยจับ regress

## Test

`App/TML/tests/` แยกตามโมดูล; เพิ่ม test เมื่อเปลี่ยน rule ของ instance/modpack/auth

ดูกฎร่วมระหว่างแอปที่ [developing-apps.md](../developing-apps.md)
