# TMOS documentation index

เอกสารนี้เป็นจุดเริ่มอ่านของโครงการ และชี้ไปยังสถานะล่าสุดแยกตามหัวข้อ

| หัวข้อ | เอกสาร | ใช้ดูอะไร |
|---|---|---|
| สถานะระบบและฟอนต์ล่าสุด | [tmos-current-state.md](tmos-current-state.md) | สรุปสิ่งที่แก้ใน image ล่าสุด, นโยบาย Kanit/TMOS Mono, locale, dead code และผล build |
| ภาพรวมและงานค้าง | [project-status-2026-11-12.md](project-status-2026-11-12.md) | สถานะล่าสุดของ source, TMB และ Fedora 45 image พร้อมรายการที่ยังต้องทดสอบ |
| เริ่มพัฒนาต่อ/ย้ายเครื่อง | [development-handoff.md](development-handoff.md) | แผนผังโปรเจ็กต์, เตรียมเครื่อง, คำสั่ง build ซ้ำ และลำดับงานต่อ |
| OpenCL บน AMD | [opencl-rusticl-rocm.md](opencl-rusticl-rocm.md) | loader, Rusticl/ROCm, การจัดแพ็ก และผลทดสอบจริง |
| TMB browser UI | [tmb-google-ui-links.md](tmb-google-ui-links.md) | ลิงก์ช่วยเหลือ/ร้านค้าของ Google ที่ถอดจาก UI ขอบเขต และผล build ล่าสุด |
| URL และแหล่งดาวน์โหลด | [url-inventory.html](url-inventory.html) | URL ในแต่ละแอป รวม source/data ที่ดึง, Fedora RPM repositories และ RPM local ที่ฝังใน USB พร้อมค้นหาและตัวกรอง |
| แพ็กเกจ DNF | [pack-dnf.html](pack-dnf.html) · [แผนและข้อจำกัด](plan-pack-dnf.md) | โหลด inventory RPM จริงพร้อม NEVRA/คำอธิบาย ดู package roots และ security baseline |
| ตรวจหลังติดตั้งครั้งแรก | [first-boot-diagnostics.md](first-boot-diagnostics.md) | รายการตรวจ, RPM inventory ของเครื่องจริง, ตำแหน่ง log, วิธีรันซ้ำและลบชุดตรวจ |
| Build และ Fedora | [fedora-image-build.md](fedora-image-build.md) | การเลือก Fedora/stack, manifest, QEMU/KVM และ image verification |
| Native CLI และ TUI | [tmos-cli.md](tmos-cli.md) | วิธีทำงาน ใช้งาน พัฒนา และแก้ปัญหา `tmos-cli` รวมส่วนวาดที่ใช้ร่วมกับ `tt-install` |
| Intel GPU | [intel-support-status.md](intel-support-status.md) | Mesa, VA-API, GmmLib, installer policy และข้อทดสอบที่ยังขาด |
| Plymouth และการบูต | [plymouth-status.md](plymouth-status.md) | ธีม boot/shutdown, handoff และผลตรวจที่มี |
| แผน Plymouth / GDM / Top bar / Power | [tmos-login-topbar-plymouth-power-plan-2026-11-21.md](tmos-login-topbar-plymouth-power-plan-2026-11-21.md) | หลักฐาน initramfs เก่า, ดีไซน์ login ใหม่, Super+A Control Center, tray→TMC, keyboard layout และนโยบายยืนยันรหัสก่อนปิดเครื่อง |
| แอปและ GNOME | [apps-and-gnome-status.md](apps-and-gnome-status.md) | TMB/TMT/TMC/TMF/TMV/TMS และ GNOME integration |
| แผน TMOS Desktop (C ทั้งหมด) | [tmos-desktop-c-only-plan-2026-12-10.md](tmos-desktop-c-only-plan-2026-12-10.md) | แผนถอด GNOME เขียน desktop + app stack ใหม่ด้วย C17, การตัดสินใจที่ล็อก, สถาปัตยกรรมแบบโมดูล, สเปกหน้าตาเหมือน extension ปัจจุบัน |
| เริ่มงาน TD สำหรับ AI | [td/AI-START-HERE.md](td/AI-START-HERE.md) | ไฟล์เริ่มงานรวมกฎ, ลำดับอ่าน, งานแรก (M0) และ convention — ให้ agent อ่านแล้วลงมือ |
| เบราว์เซอร์/DRM (TMB vs เขียนเอง) | [td/browser-tmb-vs-own.md](td/browser-tmb-vs-own.md) | เปรียบเทียบคง TMB (Chromium) กับเขียนเบราว์เซอร์เอง โดยโฟกัส Widevine/EME |
| แผนงานแยกตามเฟส TD | [td/README.md](td/README.md) | ดัชนีเฟส M0–M9 + M0.5 พร้อมเป้าหมาย/งาน/เกณฑ์ผ่าน/ความเสี่ยงของแต่ละรอบ |
| วิธีแก้/พัฒนาแอป (ดัชนี) | [developing-apps.md](developing-apps.md) | วงรอบกลาง (แก้→test→restage→restart), กฎระดับโปรเจกต์, วิธีพัฒนาต่อ |
| คู่มือแยกรายแอป | [apps/tma.md](apps/tma.md) · [tmb.md](apps/tmb.md) · [tmc.md](apps/tmc.md) · [tmf.md](apps/tmf.md) · [tmg.md](apps/tmg.md) · [tml.md](apps/tml.md) · [tms.md](apps/tms.md) · [tmt.md](apps/tmt.md) · [tmv.md](apps/tmv.md) · [tmssh.md](apps/tmssh.md) | layout, พอร์ต, วงรอบ และกฎเฉพาะของแต่ละแอป |

## เอกสารอ้างอิงเฉพาะเรื่อง

- [Project memory](memory.md) — สรุปความเข้าใจโครงการแบบกระชับ เริ่มอ่านเมื่อต้องการภาพรวมด่วน
- [GNOME Shell overlays](gnome-overlays.md) — CSS selectors และ App Grid configuration
- [TMB desktop integration audit](tmb-desktop-integration-audit.md) — การแยก browser ออกจาก desktop handlers
- [TMB browser-owned Google links](tmb-google-ui-links.md) — controls ที่ถอด, ขอบเขต และการตรวจแพ็กเกจ
- [TMS media telemetry](tms-media-telemetry.md) — การอ่านและสรุป counter ของ media engine
- [Tray support](tray-support.md) — ข้อกำหนด tray integration
- [Release 1.0.0 record](release-1.0.0-2026-11-07.md) — หลักฐาน release เก่าและ checksum ของรอบนั้น
- [Offline Fedora image plan](plan-fedora-offline-image.md) — package snapshot/install design พร้อมสถานะตามวันที่ในไฟล์

## ใช้เอกสารอย่างไร

- ไฟล์สถานะหัวข้อเหล่านี้สรุปผลล่าสุด ไม่ใช่การรับรองว่าทุกเครื่องหรือทุก GPU ผ่านแล้ว
- [work.md](../work.md) เป็นบันทึกประวัติและหลักฐานละเอียดตามรอบงาน ให้ยึดวันที่/รอบล่าสุดที่ตรงกับหัวข้อนั้น
- ไฟล์ที่ขึ้นต้น `plan-` เป็นแผนหรือบันทึกข้อกำหนดตามเวลาที่เขียน อาจมีรายละเอียดที่ถูกแทนที่แล้ว ให้อ่านป้ายสถานะด้านบนไฟล์ก่อนนำค่ามาใช้ เอกสารแผน Mesa layout รุ่นเก่าถูกลบหลังย้ายสถานะที่ยังจำเป็นเข้าหน้าสรุปแล้ว
- build artifacts ใน `TMOS-data` แยกจากซอร์ส และอาจเก่ากว่าซอร์ส/manifest ปัจจุบัน ตรวจ build ID, checksum และ manifest ก่อนนำไปใช้
- สร้าง URL inventory ใหม่หลังแก้ endpoint ด้วย `node build/audit-network-access.cjs --source-only`; หน้านี้ตรวจซอร์สแบบ static ไม่ได้จับ traffic ที่เกิดจริงขณะรัน

