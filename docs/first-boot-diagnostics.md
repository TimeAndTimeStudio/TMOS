# การตรวจระบบ TMOS ตอนบูตครั้งแรก

ตัวติดตั้งติดตั้ง `tmos-first-boot-test.service` และเปิดให้ทำงานครั้งเดียวในการบูตหลังติดตั้งเสร็จ โดยตรวจแบบอ่านอย่างเดียวและบันทึกผลไว้ที่ `/var/test/log/latest.log` พร้อมไฟล์มีวันที่ เช่น `/var/test/log/tmos-first-boot-20261111T120000Z.log` การตรวจล้มเหลวจะถูกรายงานใน log แต่ไม่ทำให้เครื่องปิดหรือหยุดบูต

## สิ่งที่ตรวจ

- ตัวตน TMOS, ค่ารุ่น Fedora/GPU/profile/Wi-Fi จากตัวติดตั้ง, RPM database, root filesystem, EFI mount และ default boot target
- รายการ RPM ที่ติดตั้งจริงจาก `rpm -qa` พร้อม NEVRA, architecture และ summary อยู่ใน `/var/test/log/tmos-package-inventory-<เวลา>.tsv` แยกจาก log หลัก เพื่อโหลดดูใน `docs/pack-dnf.html`; ไฟล์ไม่รวม `gpg-pubkey` ซึ่งเป็นรายการกุญแจใน RPM database ไม่ใช่แพ็กเกจ DNF
- RPM ของ graphics/media ที่เลือก (เฉพาะ GNOME), NetworkManager, firewall, SELinux, branding, KMS broker และ failed systemd units; minimal/server ตรวจว่าไม่มี graphics stack
- DRM card/render node ที่ตรงกับ AMD หรือ Intel ที่เลือก, VA-API H.264 encode smoke และ Rusticl OpenCL runtime/ICD (เฉพาะ GNOME + AMD)
- executable ของ TMOS desktop launchers และแพ็กเกจ GNOME เมื่อเลือก GNOME; Server เพิ่มตรวจ sshd, `PermitRootLogin no` และกฎ firewall SSH
- สถานะอุปกรณ์เครือข่ายโดยไม่อ่าน MAC address หรือ IP address

ผลแต่ละรายการขึ้นต้นด้วย `[PASS]`, `[FAIL]`, `[WARN]` หรือ `[SKIP]`; ท้ายไฟล์มีจำนวนรวมและสถานะ `RESULT=complete`. `FAIL` หมายถึงมีรายการให้ตรวจเพิ่ม ไม่ได้หมายความว่าตัวติดตั้งจะ rollback หรือแก้ระบบให้อัตโนมัติ

การตรวจนี้ไม่เปิดหน้าต่างแอปหรือจับภาพหน้าจอเอง เพราะต้องใช้ desktop session และสิทธิ์ของผู้ใช้ที่ login แล้ว หลังเข้า GNOME แล้วค่อยทดสอบเสียง PipeWire, wallpaper, screen capture, lock/unlock และเปิดแอปที่เกี่ยวข้องตามอาการจริง หากเป็น `SKIP` ให้ดูเหตุผลใน log

## ส่ง log มาให้ตรวจ

เปิด Terminal แล้วดูสรุป:

```bash
sudo tail -n 80 /var/test/log/latest.log
```

คัดลอก log และ inventory ไปยัง USB หรือโฟลเดอร์ที่เลือกก่อนส่ง:

```bash
sudo cp -a /var/test/log/latest.log /path/to/your/USB/tmos-first-boot.log
sudo cp -a /var/test/log/tmos-package-inventory-*.tsv /path/to/your/USB/
```

Log ไม่บันทึกรหัสผ่าน, browser data, MAC address, disk serial หรือ journal เต็มชุด แต่อาจมีรุ่นอุปกรณ์ PCI, ชื่อ service, package versions และผล VA-API/OpenCL จึงตรวจเนื้อหาก่อนแชร์ต่อได้

## รันซ้ำ

```bash
sudo rm -f /var/lib/tmos/first-boot-test/complete
sudo systemctl start tmos-first-boot-test.service
```

รอบใหม่จะสร้าง log ชื่อใหม่และอัปเดต `latest.log`; หาก service ไม่เริ่ม ให้ดู `sudo systemctl status tmos-first-boot-test.service` และ `sudo journalctl -u tmos-first-boot-test.service -b --no-pager` แล้วส่งผลพร้อม log มาได้

## ลบหลังใช้งาน

คัดลอก log ออกก่อน เพราะคำสั่งลบจะลบ log และ marker ที่สร้างโดยชุดตรวจด้วย:

```bash
sudo /usr/libexec/tmos-remove-first-boot-test
```

คำสั่งนี้หยุดและปิด service แล้วลบเฉพาะ unit, สคริปต์ตรวจ, ตัวลบ, marker, log `tmos-first-boot-*.log`, inventory `tmos-package-inventory-*.tsv` และ `latest.log` ของชุดนี้ หากมีไฟล์อื่นใน `/var/test/log` จะคงไว้ ไม่ถอนแพ็กเกจ TMOS อื่นหรือแก้ค่าระบบ

---

## ชุดตรวจฮาร์ดแวร์แบบ log เดียว (เพิ่มใน build 46)

`tmos-first-boot-check.timer` เริ่ม `tmos-first-boot-check.service` 45 วินาทีหลังบูต
(ไม่บล็อกการบูต) แล้วเขียนผลทั้งหมดลงไฟล์เดียว:

```
/var/log/tmos-first-boot-check.log
```

ตรวจ:
- DRM card / native driver / AMD–Intel render node
- VA-API H.264 encode ด้วย `/usr/bin/ffmpeg` (engine เดียวกับ TMV/TMS)
- active Wayland session (ข้าม session ของ GDM greeter)
- TMS KMS `--list` และ `--capture` (เมื่อมี session)
- TMV import + export ด้วย VA-API บน server ชั่วคราวพอร์ต 8666 (ไม่แตะข้อมูลผู้ใช้)
- Plymouth theme/config และเวลา boot; ส่วนช่องดำต้องวัดจากจอจริง

ทำครั้งเดียวต่อการติดตั้ง (marker `/var/lib/tmos/first-boot-check/complete`)
บน GNOME จะรอ session สูงสุด 10 นาที; Server profile จะตรวจเฉพาะส่วนที่ไม่ต้องใช้ session

อ่านผล:
```bash
sudo cat /var/log/tmos-first-boot-check.log
```

รันซ้ำด้วยมือ:
```bash
sudo /usr/libexec/tmos-first-boot-check --force
```

คัดลอก log ไปตรวจ:
```bash
sudo cp /var/log/tmos-first-boot-check.log /path/to/USB/
```

ตัวลบชุด diagnostics (`sudo /usr/libexec/tmos-remove-first-boot-test`) จะลบ
service/timer/สคริปต์/marker และ log นี้ด้วย

### ผลตรวจจริงบน VM (build 48)
ติดตั้ง GNOME + VM GPU จาก image `eae5333a…` แล้วบูต/ล็อกอิน:
```
/var/log/tmos-first-boot-check.log
SUMMARY pass=1 fail=3 skip=2 warn=0
```
- `RESULT=PASS active Wayland session`
- `RESULT=FAIL no AMD Radeon / Intel GPU found` (virtio 0x1af4 — คาดไว้บน VM)
- `RESULT=SKIP VA-API: no AMD/Intel render node`
- `RESULT=FAIL TMS KMS list (displays: [])`
- `RESULT=FAIL TMV export` (libva/VAAPI — ไม่มี GPU จริง)
- `RESULT=SKIP Plymouth visual gap must be measured on the physical display`
- marker: `/var/lib/tmos/first-boot-check/complete`
  (`completed_at=… pass=1 fail=3 skip=2`)

บน RX 6600/N100 คาดว่า GPU/VA-API/TMS KMS/TMV จะ PASS (อ้างอิงผล hardware
ที่ทดสอบแล้ว: radeonsi 26.2.6 + VA-API H.264 encode + TMV export done)

### แก้ hostname (build 49)
`/usr/bin/hostname` ไม่มีใน image ทำให้ build 48 เขียน `hostname=unknown`
build 49 เปลี่ยนเป็นอ่าน `/etc/hostname` และ fallback `uname -n`

ยืนยัน:
- สคริปต์ใน `media.squashfs` ของ build 49 เหมือน source เป๊ะ
  (`sha256 7cf3a53145599055d25f4d101c2a9a4a25ad10adc51fc6e01964e17d518f3a74`)
- บูตจริงแล้ว log ขึ้นต้น `hostname=test`
- build 49: 20/20 PASS, sha256
  `26b247378318e5354c5df1df5ad33dc647275e24cae7272946aa2778f47c1484`
