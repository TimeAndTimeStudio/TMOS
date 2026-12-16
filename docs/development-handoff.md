# TMOS development handoff

อัปเดต 2026-11-12. เอกสารนี้ใช้เริ่มทำงานต่อใน workspace หรือเครื่องพัฒนาใหม่ โดยแยก source ใน TMOS ออกจาก build data และ artifacts

## โครงสร้าง

| พาธ | เนื้อหา |
|---|---|
| `App/` | ซอร์สแอปและ Chromium/TMA integration; TMB Chromium checkout อยู่ภายนอก workspace |
| `build/`, `build.sh` | ตัวเลือกเวอร์ชัน, QEMU/KVM build controller, package resolution, image assembly และ verifier |
| `gpu-amd/`, `gpu-intel/` | builders และ packaging ของ Mesa แยกค่าย |
| `installer/`, `runtime/`, `config/` | tt-install, system configuration, services, artwork และ profile policy |
| `Extension/` | GNOME Shell extension และ compatibility adapters |
| `tests/`, `App/*/tests/` | regression และ fixtures; fixture ไม่แทนผล GUI หรือ GPU จริง |
| `docs/` | สถานะรายหัวข้อ, วิธีทำงาน และเกณฑ์ทดสอบ |
| `work.md` | บันทึกตามลำดับเวลาและหลักฐานการทำงาน |
| `../TMOS-data/` | build/cache/log/output ภายนอก source tree; อาจมีไฟล์ขนาดใหญ่และควรตรวจ manifest ก่อน reuse |

## เตรียมเครื่องพัฒนา

1. ใช้ checkout ของ TMOS ทั้งโฟลเดอร์และกำหนด `TMOS_DATA_ROOT` เป็นพาธ absolute ที่เขียนได้ แยกจาก source เช่น:

   ```bash
   export TMOS_DATA_ROOT="$(cd .. && pwd)/TMOS-data"
   ```

2. สำหรับ image build ต้องมี QEMU x86_64 พร้อม GTK display, `/dev/kvm` ที่ผู้ใช้เปิดได้, `cloud-localds`, `genisoimage`, SSH client, `gpgv`, `curl`, Node.js และพื้นที่ดิสก์/หน่วยความจำตามขนาด VM
3. `build.sh` เปิด Fedora Cloud guest ที่ตรงกับ Fedora target และปฏิเสธการลดระดับไป TCG. Build เต็มต้องมี session กราฟิกเพื่อดู console; host จะไม่ถูกใช้เป็น compiler/runtime ของ target image
4. สำหรับ TMB compile ต้องมี Chromium checkout เฉพาะ TMB (`$HOME/chromium-tmb/src` เป็นค่าเริ่มต้น), `depot_tools`, Chromium build dependencies และ output เดิมที่ build incremental ได้
5. ตรวจ dependencies/พาธจริงบนเครื่องใหม่ก่อนยึดตำแหน่ง `TMOS-data` ในตัวอย่าง เอกสารไม่รับรองว่า cache จากเครื่องอื่นนำกลับมาใช้ได้

## ตรวจ source ก่อนแก้

```bash
cd /path/to/TMOS
node --test tests/test-build-version-selection.cjs tests/test-tmb-redirect-loop-link.cjs
bash -n build.sh
node --check App/TMA/scripts/remove_google_ui_links_tmb.cjs
```

`build/preflight-tests.sh` รันชุดตรวจที่กว้างกว่านี้ก่อน compile image. หาก test เรียก child process หรือ Unix sockets ให้รันใน environment ที่อนุญาตตามปกติ อย่าตีความการปฏิเสธจาก sandbox ว่าเป็น regression ของโค้ด

## TMB: patch, build, package

- แก้ patch ของ Chromium ใน `App/TMA/scripts/remove_google_ui_links_tmb.cjs`; script build/setup เรียก patch ให้ทั้ง checkout ใหม่และ incremental checkout
- ค่าเริ่มต้นของ source คือ `$HOME/chromium-tmb/src`; ปรับ `TMB_SRC`, `TMB_OUT`, `DEPOT_TOOLS` เมื่อย้ายเครื่อง
- Build `//chrome:chrome` ด้วย:

  ```bash
  bash App/TMA/scripts/build_tmb.sh --jobs 8
  ```

- Stage และแพ็ก browser runtime ด้วย:

  ```bash
  bash App/TMA/scripts/package_tmb.sh
  bash App/TMA/pack.sh browser
  ```

- ตรวจ archive, hash ของ `tmb-bin` ใน output เทียบกับ binary ต้นทาง และรัน TMB regression ก่อนนำ archive เข้า image. การแพ็กใหม่ไม่เท่ากับติดตั้งแอปทับเครื่องพัฒนา
- ขอบเขต Google UI ที่ผ่าน patch อยู่ใน `docs/tmb-google-ui-links.md`; ลิงก์ในหน้าเว็บปกติไม่ได้ถูกกรองด้วย patch นี้

## แก้แอป web-based (TMC/TMF/TMG/TML/TMS/TMT/TMV)

วงรอบแก้→test→restage→restart สำหรับแอปที่ UI เป็นเว็บเพจ localhost อยู่ใน [developing-apps.md](developing-apps.md); คู่มือแยกรายแอป (layout, พอร์ต, กฎเฉพาะ) อยู่ใน [apps/](apps/) — เช่น TMC ห้ามมีอีโมจิใน web, CSP hash ของ TMC ต้องอัปเดตเมื่อเปลี่ยน `<style>` block, TMF พื้นหลัง `#0e0e11` กัน white-flash, dnf path ไม่ wrap, อย่าใส่ปุ่ม Copy wallpaper กลับ, ห้ามใช้ `pkill -f` ให้ใช้ PID ในการ restart

## หมายเหตุ mirror/เวอร์ชัน (อัปเดต 2026-11-12)

- Mirror เลือกได้ตัวเดียวจาก preset (official/huawei/freedif) — ไม่มี custom URL และไม่มี fallback
- ไม่มี Bodhi; รายชื่อ Fedora release มาจากสแกน `releases/` ของ mirror ที่เลือกเพียงแหล่งเดียว
- prompt เวอร์ชันแสดงแค่ `1) Latest / 2) Enter` (ไม่มีบรรทัด "Current")
- RAM ของ host ต้อง ≥ VM memory + 2 GiB; boot disk เป็น 0644 ห้ามทำ 0444

## Build image ซ้ำแบบระบุชุดเดิม

คำสั่งนี้ใช้ค่า release ที่ตรวจผ่านล่าสุด โดยไม่ถาม version selector:

```bash
./build.sh \
  --fedora 45 \
  --mesa mesa-26.3.0 \
  --ffmpeg n8.1.3 \
  --libva 2.24.1 \
  --gmmlib 22.10.2 \
  --mirror official \
  --non-interactive \
  --vm-cpus 8 \
  --vm-memory 12 \
  --vm-disk 100
```

> หมายเหตุ: `n8.1.3` ข้างบนคือชุดที่ตรวจผ่านล่าสุดของ release ที่เผยแพร่ — ไม่ใช่นโยบายปักสาย 8; การ build ใหม่โดยไม่ระบุ `--ffmpeg` จะ resolve stable ล่าสุดข้ามสาย (ปัจจุบัน `n9.0.2`)

คำสั่งจะเลือก mirror preset ตัวเดียว (official/huawei/freedif) ใช้กับทุกการดาวน์โหลด + repo guest + RPM resolution (ไม่มี fallback/custom URL), ตั้งค่า release ที่ตรวจผ่านล่าสุดโดยไม่ถาม version selector, สร้าง VM แยกตาม run ID, ตรวจ Fedora Cloud signature/checksum, build ใน guest, ประกอบ image และตรวจ image ก่อน promote. ตัวเลขด้านบนเป็นค่าของรอบล่าสุด ไม่ใช่คำแนะนำให้เปลี่ยนเวอร์ชันหรือยืนยันว่าทุก version combination ใช้ได้. Manifest เป็นแหล่งอ้างอิงชุดที่ใช้จริง

Release ที่สร้างสำเร็จอยู่ใต้ `TMOS-data/output/TMOS/usb/`; log หลักและ run metadata อยู่ใน `TMOS-data/log/TMOS/build/` หรือ log guest ของ run. ก่อนใช้ output ตรวจ status, Fedora, versions, source/image SHA-256 และ verifier ของ run เดียวกัน. อย่าเขียนลง USB หรือ install ลง host โดยไม่ได้รับคำสั่งชัดเจน

## สถานะเริ่มต้นและลำดับงาน

เริ่มจาก [project-status-2026-11-12.md](project-status-2026-11-12.md) แล้วอ่านเอกสารของ subsystem ก่อนแก้. งานลำดับต้นหลัง release ล่าสุดคือ:

1. Boot และติดตั้ง image ใน test VM แบบ offline; เก็บภาพ/log ของ installer, first boot และ profile ที่ทดสอบ
2. ตรวจ Fedora 45/GNOME 51 extension บน session จริง แล้วอัปเดต compatibility metadata เฉพาะเมื่อผ่าน
3. ทดสอบ AMD/Intel GPU stacks บน hardware จริง แยกผลจาก QEMU/fixtures
4. ทำ TMB browser UI smoke test และยืนยันว่า file operations ที่ต้องคงไว้ยังทำงาน
5. ต่อ TMS DRM/KMS ตาม acceptance checklist ใน `HANDOFF.md`; อย่านับ fixture หรือ image verifier เป็น hardware acceptance

บันทึกผลใหม่ลง `work.md` พร้อมวันที่, คำสั่ง/ไฟล์ log, artifact hash, ขอบเขตที่ทดสอบ และสิ่งที่ยังไม่ยืนยัน แล้วอัปเดต status doc/หัวข้อ docs ที่เกี่ยวข้อง
