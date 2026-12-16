# TMG — Workspace (Google + Spotify)

อัปเดต 2026-11-12 · พอร์ต **8652** (บน `localhost` — ห้ามเปลี่ยนเป็น 127.0.0.1) · bundle: `output/apps/TMG/tmg-1.0.0`

## แอปนี้คืออะไร

Workspace client: Google Workspace + Spotify, พร้อมชุด tool/project (tile tools ฯลฯ) มี `api.json`/`tsl-api.json` ไว้ประกาศ API/TSL

## โฟลเดอร์และหน้าที่

| พาธ | หน้าที่ |
|---|---|
| `public/` | UI (index.html + client code) |
| `server/` | backend (Node) — รวม proxy/session ของ Google/Spotify |
| `tool/`, `tma-overlay/` | tools/overlay ของแอป |
| `scripts/prepare_tma_source.sh` | เตรียมซอร์ส (เรียกโดย build/pack) |
| `run-tmg.sh` | สตาร์ต server แล้วเปิด binary, พอร์ต 8652 |
| `tests/` | test เฉพาะแอป (`*-browser.cjs`, `*-files.cjs`, …) |

## จุดสำคัญ: hostname ต้องเป็น `localhost`

- `tma.conf` เปิด `url:http://localhost:8652/` — **ตั้งใจ** ให้เป็น `localhost` ไม่ใช่ `127.0.0.1` เพราะ state ของ editor + PKCE verifier/token ของ Spotify อยู่บน origin นี้
- Spotify ปฏิเสธ `localhost` เป็น redirect host → `spotify.js` โยน sign-in ไป `127.0.0.1` ในแท็บใหม่แล้ว relay กลับ
- **เปลี่ยนพอร์ตใน `tma.conf` ต้องเปลี่ยนกับ `TMG_PORT`/`run-tmg.sh` พร้อมกัน**; ห้ามเปลี่ยน hostname

## วงรอบแก้ → เห็นผล

```bash
# แก้ใน public/ หรือ server/ แล้ว:
node --test App/TMG/tests/*.cjs
TMOS_DATA_ROOT=$HOME/Documents/EDIT/TMOS-data bash App/TMG/update.sh
# รีสตาร์ต instance ด้วย PID เท่านั้น
```

## Build / Pack / Update / Run

- `build.sh` / `pack.sh` / `update.sh` ตาม convention; `prepare_tma_source.sh` เตรียม TMA source ให้ build
- รันจริง: `run-tmg.sh`

## Test

`App/TMG/tests/`: docs-browser, explorer-browser, json-state-(browser/files), project-loading/settings, tile-tools, tool-project-state — รันด้วย `node --test`

ดูกฎร่วมระหว่างแอปที่ [developing-apps.md](../developing-apps.md)
