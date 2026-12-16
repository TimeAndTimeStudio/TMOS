# วิธีพัฒนาแอป TMOS (ดัชนี + วิธีพัฒนาต่อ)

อัปเดต 2026-11-12

เอกสารนี้เป็น **ดัชนีและวงรอบกลาง** ของการแก้แอป แต่ละแอปมีคู่มือแยกใน **`docs/apps/`** (ลิงก์ด้านล่าง) — เอกสารนี้อธิบายสิ่งที่เหมือนกันทุกแอป แล้ว "วิธีพัฒนาต่อ" อยู่ท้ายสุด

## คู่มือแยกรายแอป

| แอป | ฟังก์ชัน | พอร์ต | คู่มือ |
|---|---|---|---|
| TMA | shell framework + shared UI/CLI | — | [apps/tma.md](apps/tma.md) |
| TMB | browser (Chromium, สร้างโดย TMA) | — | [apps/tmb.md](apps/tmb.md) |
| TMC | App Center | 8650 | [apps/tmc.md](apps/tmc.md) |
| TMF | Time Mini File | 8651 | [apps/tmf.md](apps/tmf.md) |
| TMG | Workspace (Google+Spotify) | 8652 | [apps/tmg.md](apps/tmg.md) |
| TML | Time Mini Launcher (Minecraft) | 8653 | [apps/tml.md](apps/tml.md) |
| TMS | Time Mini Stream (DRM/KMS) | 8654 | [apps/tms.md](apps/tms.md) |
| TMT | Time Mini Terminal | 8655 | [apps/tmt.md](apps/tmt.md) |
| TMV | Time Mini Video | 8656 | [apps/tmv.md](apps/tmv.md) |
| TMSSH | Time Mini SSH | 8657 | [apps/tmssh.md](apps/tmssh.md) |

พอร์ตยืนยันจากแต่ละหน้า `<title>`/`tma.conf`; พอร์ตผูกที่ `tma.conf` + `run-<app>.sh`/server — เปลี่ยนต้องพร้อมกัน. ชื่อจริงของแอป (Time Mini …) = `<title>` ใน `web|public/index.html`

## วงรอบแก้แอป (เหมือนกันทุกตัว)

```text
แก้ไฟล์ใน App/<app>/src หรือ web|public
→ node --test (test เฉพาะแอป + ชุดกลาง)
→ bash App/<app>/update.sh        (restage source ลง bundle)
→ รีสตาร์ต instance ที่รันอยู่ (ถ้าต้องแสดงผลทันที)
```

- **update.sh restage เฉพาะ src+web** — ไม่คอมไพล์ binary; แอปที่มี build tools (TMT pty_helper, TMA/TMB Chromium) ต้องรัน `build.sh` ก่อนถ้าแก้ binary
- ครั้งแรกต้อง `pack.sh` (สร้าง bundle) ก่อน `update.sh`
- ต้องรัน `update.sh` จาก TMOS-data จริง: `TMOS_DATA_ROOT=$HOME/Documents/EDIT/TMOS-data bash App/<app>/update.sh`

## รีสตาร์ต instance ที่รันอยู่ (สำคัญ)

```bash
ps -eo pid,args | grep -E 'tmc-1\.0\.0|tmf-1\.0\.0' | grep -v grep   # หา PID
```
**ห้าม `pkill -f "tmc-1.0.0"`** — pattern โดน shell ที่รันคำสั่งเอง (kill ตัวเอง). ลำดับที่ถูก: **update.sh → kill ตาม PID → เปิดใหม่แบบ detached**:

```bash
TMOS_DATA_ROOT=$HOME/Documents/EDIT/TMOS-data bash App/TMC/update.sh
kill <PID-server> <PID-binary>
setsid env WAYLAND_DISPLAY=wayland-0 XDG_RUNTIME_DIR=/run/user/1000 DISPLAY=:0 \
  DBUS_SESSION_BUS_ADDRESS="unix:path=/run/user/1000/bus" \
  nohup <bundle>/run-tmc.sh > <bundle>/run.log 2>&1 < /dev/null & disown
```

## กฎระดับโปรเจกต์ (ทุกแอปต้องรู้)

- **Mirror = preset เท่านั้น** — เลือกหนึ่งจาก `config/mirrors.json` (official/huawei/freedif); ห้าม custom URL/free-form ใน UI หรือ build
- **ไม่มี Bodhi** — แหล่งเดียวของรายชื่อ Fedora release = สแกน `releases/` ของ mirror (`TMOS_FEDORA_RELEASES_JSON` + `SKIP_REPO_CHECK` ใช้เฉพาะ test/CI)
- **prompt เวอร์ชัน** — `1) Latest / 2) Enter` (ไม่มีบรรทัด "Current:")
- **UI กฎเฉพาะ app** อยู่ในแต่ละไฟล์ `apps/*.md` (เช่น TMC: ไม่มี emoji, CSP hash, dnf ไม่ wrap; TMF: พื้นหลัง dark)

## พัฒนา image build (./build.sh) ต่อ

- ภาพรวม: [fedora-image-build.md](fedora-image-build.md); เริ่มเครื่องใหม่/ย้ายเครื่อง: [development-handoff.md](development-handoff.md)
- RAM ต้อง `MemAvailable ≥ VM memory + 2 GiB`; RAM น้อยใช้ `--vm-memory 8 --vm-cpus 4`
- host ห่อ QEMU controller ด้วย `with-cli-box.sh`/`tmos-cli run` → เห็น % ดาวน์โหลด Cloud image + 19 stage; non-TTY ตกเป็น plain
- boot disk เป็น `0644` ห้ามทำ `0444`
- แก้ endpoint/URL → regen: `node build/audit-network-access.cjs --source-only`

## วิธีพัฒนาต่อ (workflow การทำงานถัดไป)

**ลำดับเวลางานใหม่** (อะไรทำก่อนทำหลังเมื่อเริ่มงานใหม่):

1. **เริ่มจาก status/lớnสุด** — อ่าน [project-status-2026-11-12.md](project-status-2026-11-12.md) → [README.md](README.md) → [HANDOFF.md](../HANDOFF.md) จับงานค้างที่ยังค้าง
2. **ทำงานใน scope แอป** — ใช้คู่มือ `apps/<app>.md` ของแอปนั้น; แก้ทีละเรื่อง, รัน test เฉพาะแอป + `node --test tests/*.cjs` ต่อรอบ
3. **restage + ลองจริง** — update.sh → restart ตาม PID → ตรวจ GUI บนเครื่องพัฒนา เก็บ log
4. **เข้า image เฉพาะเมื่อแอปผ่านจริง** — image build เต็มใช้ `./build.sh` (ดูข้อจำกัด RAM + guest); แอปที่ยังไม่ผ่าน verification อย่าหวังแต่งาน image
5. **บันทึกหลักฐาน** — ผล/รอบ/ปัญหา ลง `work.md` (วันที่, คำสั่ง, log path, hash, ขอบเขตที่ทดสอบ, สิ่งที่ยังไม่ยืนยัน)
6. **อัปเดต docs ให้ตรง** — ถ้าเปลี่ยนโครงสร้างแอป/กฎ → อัปเดต `apps/<app>.md` + ดัชนีนี้ + `.md` สถานะที่เกี่ยวข้อง; ถ้าเปลี่ยน URL → regen url-inventory; ถ้าเปลี่ยนท่าทางของ build prompt → อัปเดต [fedora-image-build.md](fedora-image-build.md)

**งานค้างที่ยังเปิดอยู่ (ตามสถานะล่าสุด):**

- บูตและติดตั้งภาพจริงใน VM (offline install → first boot GNOME/Minimal/Server)
- ทดสอบ GNOME 51 extension บน session จริง (Overview, tray, wallpaper, lock/unlock, Polkit, enable/disable)
- AMD RX 6600 / Intel N100+HD 2500: KMS, VA-API, OpenCL (AMD), เปิดแอป+เก็บ log
- TMB GUI regression: error page, About, settings, download/file-chooser
- งาน polish TMC/TMF ที่ทำไป → ยืนยันบนเดสก์ท็อปจริง (เปลี่ยน wallpaper, dnf path ไม่ wrap, ไม่ white-flash, singleton window)

**ปรัชญา** — test/fixture ตรวจ logic ตามที่ mock; verifier ตรวจไฟล์+checksum; ทั้งคู่ไม่ได้แทนผล GUI/GNOME/GPU จริง ให้ยึด [work.md](../work.md) + manifest เป็นหลักฐาน แล้วยืนยันบนฮาร์ดแวร์ก่อนประกาศ "เสร็จ"

เอกสารอื่นที่เกี่ยวข้อง: [apps-and-gnome-status.md](apps-and-gnome-status.md) (สถานะรวมแอป/GNOME), [tmos-cli.md](tmos-cli.md) (CLI/box), [url-inventory.html](url-inventory.html) (URL ทั้งหมด)
