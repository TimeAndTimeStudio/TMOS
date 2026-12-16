# TMA — Shell framework + shared UI/CLI

อัปเดต 2026-11-12 · bundle: `output/apps/TMA/` (และเป็นต้นทางของ TMB browser)

## สิ่งนี้คืออะไร

TMA คือสองสิ่งที่ทำงานด้วยกัน:
1. **Shell แอป** (Chromium แบบกำหนดเอง) — แอปอื่น (TMC/TMF/TMG/TML/TMS/TMT/TMSSH/TMV) สืบทอด/คัดลอกมา โดย identity/startup/pอร์ตจาก `tma.conf` ต่อตัว
2. **Shared UI/CLI framework** — `App/TMA/scripts/tma_ui.sh` + `build/with-cli-box.sh` + `build/tmos-cli.*` คือกล่อง progress/plan/event ที่ build/update/pack ทุกงานใช้ (ดู [tmos-cli.md](../tmos-cli.md)); และชุดสคริปต์ปรับแต่ง Chromium (TMB)

## โฟลเดอร์และหน้าที่

| พาธ | หน้าที่ |
|---|---|
| `tma/`, `assets/` | source shell (Chromium) + assets |
| `tma.conf` | identity ของ shell ต้นแบบ (แอปแต่ละตัวมี tma.conf ของตัวเอง copy ไปทับ) |
| `scripts/tma_ui.sh` | API ของ UI/CLI: `tma_ui_bootstrap`, `tma_plan_*`, `tma_progress_*`, `tma_tool` |
| `scripts/build_tma.sh`, `build_tmb.sh` | build shell/Chromium |
| `scripts/package_tmb.sh` | แพ็ก TMB runtime ไป `work/apps/TMB/browser` |
| `scripts/*_tmb.sh` / `*.awk` / `*.cjs` | ปรับแต่ง Chromium UI: brand, outbound links, shields, settings, handoffs, dark scheme ฯลฯ (รายละเอียดแยกใน [tmb.md](tmb.md) และ [tmb-google-ui-links.md](../tmb-google-ui-links.md)) |
| `pack.sh browser` | แพ็ก `output/apps/TMB/browser/tmb-1.0.0.tar.gz` |
| `build.sh` | build shell/browser runtime |

## กฎสำคัญ

- **แก้ `tma.conf` แล้วต้องรัน `build.sh` (re-run build) ใหม่** — ค่าใน tma.conf ถูกฝังตอน compile (GN/preprocessor) ค่าที่เปลี่ยนไม่สมเหตุสมผลถ้าไม่ build ใหม่
- แก้ UI ของ shell เอง (`tma/browser/*`, frame view ฯลฯ) ต้อง rebuild Chromium — ช้า; สำหรับแก้หน้าแอปควรแก้ `web/` ของแอปซึ่ง restage ไวไม่ต้อง compile
- เปลี่ยน behavior ของ CLI/box → แก้ `build/tmos-cli.{c,sh}` / `with-cli-box.sh` / `tma_ui.sh` แล้วรัน `build/tmos-cli.sh ensure` (ดู [tmos-cli.md](../tmos-cli.md) หัวข้อแก้)

## Build / Pack

```bash
bash App/TMA/scripts/build_tma.sh      # shell
bash App/TMA/scripts/build_tmb.sh --jobs 8   # Chromium TMB (ใช้ ~/chromium-tmb/src โดยค่าเริ่มต้น)
bash App/TMA/scripts/package_tmb.sh    # stage runtime
bash App/TMA/pack.sh browser           # แพ็ก tmb-1.0.0.tar.gz
```

## Test

UI/CLI กลาง: `node --test tests/test-cli-*.cjs` (root); การปรับ TMB ตรวจด้วยชุด `tests/test-tmb-*.cjs` + audit scripts ใน `scripts/`

ดูกฎร่วมระหว่างแอปที่ [developing-apps.md](../developing-apps.md) และคู่มือ TMB ใน [tmb.md](tmb.md)
