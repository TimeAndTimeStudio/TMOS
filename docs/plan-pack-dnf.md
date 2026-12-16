# แผนและสถานะ: รายการ DNF ของแต่ละโปรไฟล์

## เป้าหมาย

ทำหน้า `pack-dnf.html` สำหรับตรวจรายการแพ็กเกจของโปรไฟล์ Minimal, GNOME และ Server โดยเปิดแบบออฟไลน์ได้ และระบุแหล่งข้อมูลกับ build ที่รายการอ้างถึง

## แหล่งข้อมูลที่ต้องแยก

- Package roots จาก `config/packages/*.txt` คือรายการที่โครงการร้องขอให้ DNF ติดตั้ง ไม่ใช่ dependency closure ทั้งหมด
- Fedora `gnome-desktop` มาจาก comps metadata ของ Fedora เป้าหมาย และขั้น GNOME ยังมี DNF install/remove เพิ่มเติม
- RPM snapshot ปัจจุบันเป็นชุดรวมหลายตัวเลือกของ installer จึงห้ามนำ package ทุกตัวใน snapshot ไปแสดงว่าแต่ละโปรไฟล์ติดตั้งทั้งหมด
- รายการที่ถือเป็นผลติดตั้งจริงต้องมาจาก transaction/manifest แยกโปรไฟล์และตัวเลือก GPU/Wi-Fi ซึ่งบันทึก NEVRA, architecture, repository/origin และ install reason

## การทำงานของหน้า

- แสดง package roots ที่อ่านยืนยันได้แยกจาก package inventory จริง พร้อมค้นหา/กรองตามโปรไฟล์ ชื่อ แหล่งที่มา และชนิดรายการ
- first-boot diagnostic ส่งออก RPM database ของเครื่องจริงเป็น TSV มี profile/GPU/Wi-Fi/Fedora, NEVRA, architecture และ RPM summary; หน้า HTML โหลด TSV ในเครื่องโดยไม่ส่งข้อมูลออกเครือข่าย
- แสดง RPM summary เป็นหน้าที่แพ็กเกจ และแยกหมวดแพ็กเกจความปลอดภัย เช่น SELinux, audit, firewall, sudo, trust store และ SSH policy
- ระบุชัดว่าเวอร์ชันและ dependencies ที่ resolve ได้ยังไม่พร้อม เมื่อไม่มี transaction manifest ที่ตรงกับ Fedora/build ที่เลือก
- เมื่อมี transaction manifest จาก build ให้แสดงแพ็กเกจติดตั้งจริงและ dependencies โดยแยก GNOME packages ที่ถูกถอนใน cleanup ออกต่างหาก
- แสดง Fedora, architecture, build ID และ snapshot identity ที่มีหลักฐาน; ห้ามนำ manifest เก่าหรือ RPM snapshot คนละ Fedora มาใช้
- เป็นหน้า static ออฟไลน์ ไม่ส่ง request ไปภายนอก

## งานพัฒนาต่อเพื่อแสดง transaction ครบ

- เพิ่มการ export ผล DNF transaction แยกตามโปรไฟล์และ variant จาก build/installroot ที่ใช้ Fedora snapshot เดียวกับ image
- รวม GNOME comps และคำสั่ง DNF หลังติดตั้ง GNOME รวมผล cleanup; แยก local TMOS RPM จาก Fedora RPM
- สร้าง/ฝังข้อมูลหน้า HTML จาก manifest ของ build เดียวกัน และให้ verifier ปฏิเสธ schema, build ID, Fedora หรือ checksum ที่ไม่ตรง
- เพิ่มลิงก์หน้าใน `docs/README.md` และตรวจหน้าแบบออฟไลน์

## สถานะ ณ 2026-11-13

หน้า `docs/pack-dnf.html` แสดง package roots และ dependency-provider roots จาก source; เพิ่มช่องโหลด inventory TSV เพื่อดูทุก RPM ที่ติดตั้งบนเครื่องจริงพร้อม NEVRA/summary หลัง first boot diagnostic ทำงาน เนื่องจาก mount ของระบบติดตั้งใน workspace ว่าง จึงยังไม่มี inventory จริงให้ฝังไว้ในหน้า และไม่ใช้ package snapshot รวม Fedora 44 แทนข้อมูล Fedora 45
