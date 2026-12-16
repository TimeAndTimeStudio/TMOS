# แผนแก้ logo UEFI แวปตอนเปิด tt-installer

วันที่: 2026-11-18
สถานะ: **แผนเท่านั้น — ยังไม่แก้โค้ด/ไม่ build**

## 1) อาการ

ลำดับ boot:

1. UEFI/ASUS logo
2. Plymouth แสดงโลโก้ TMOS
3. ไม่มีจอดำ
4. เมื่อโหลดเสร็จและจะเปิด `tt-installer`
5. **logo UEFI แวปขึ้นมาหนึ่งครั้ง**
6. จากนั้น installer จึงวาดจอข้อความ

## 2) สาเหตุ

ช่วง handoff จาก Plymouth ไป text console:

- `tt-installer.service` เดิมมี `TTYReset=yes`
- systemd จึง reset `/dev/tty1` ก่อนเริ่ม installer
- การ reset ทำให้ framebuffer/VT ที่ Plymouth วาดไว้ถูกเคลียร์
- ช่วงสั้น ๆ จึงเห็นภาพจาก firmware framebuffer (BGRT/UEFI logo)
- เดิม service ถูกจัดลำดับ `After=plymouth-quit.service`
  ทำให้ Plymouth quit ก่อน installer พร้อม และจอว่างก่อนถูกแทนที่

ไม่ใช่ kernel panic ไม่ใช่ GPU crash และไม่กระทบการติดตั้ง

## 3) แนวทางแก้

### 3.1 คง splash ไว้จน installer พร้อม

- เปลี่ยน `TTYReset=yes` → `TTYReset=no`
- ให้ `tt-installer.service` เริ่มก่อน `plymouth-quit.service`
- เพิ่ม `ExecStartPre=-/usr/bin/plymouth quit --retain-splash`
  เพื่อให้ Plymouth quit แต่คงเฟรมสุดท้าย (โลโก้ TMOS) ไว้บน VT
- installer จึงวาดทับโลโก้ ไม่ใช่ทับ firmware logo

### 3.2 ไฟล์ที่ต้องแก้ (ยังไม่ลงมือ)

`runtime/config/live-root/etc/systemd/system/tt-installer.service`

```ini
After=tt-live-hardware-ready.service systemd-vconsole-setup.service \
      tt-media-mount.service NetworkManager.service
Before=getty@tty1.service plymouth-quit.service plymouth-quit-wait.service

ExecStartPre=-/usr/bin/plymouth update --status=tmos-stage-installer
ExecStartPre=-/usr/bin/plymouth quit --retain-splash
TTYReset=no
TTYVTDisallocate=no
```

## 4) ผลที่คาดหวัง

- ไม่มี UEFI logo แวประหว่าง Plymouth → tt-installer
- โลโก้ TMOS อยู่ในช่วงเปลี่ยนผ่านจน installer วาดจอแรก
- ไม่มีจอดำเพิ่ม
- ไม่กระทบระบบที่ติดตั้งแล้ว (แก้เฉพาะ live installer)

## 5) การทดสอบ

### QEMU screendump

1. บูต USB image ใน QEMU ด้วย OVMF vars สด
2. เก็บ screendump ทุก 250–500 ms ตั้งแต่ Plymouth จนถึง installer prompt
3. ตรวจว่าไม่มีเฟรมที่เป็น UEFI logo คั่นระหว่าง:
   - เฟรม Plymouth/TMOS logo
   - เฟรม installer
4. ตรวจว่า installer prompt ขึ้นครบและรับคีย์บอร์ดได้

### ตรวจ service

```bash
systemctl cat tt-installer.service
# ต้องเห็น TTYReset=no
# ต้องเห็น Before=... plymouth-quit.service
# ต้องเห็น plymouth quit --retain-splash
```

### Regression

- `bash build/preflight-tests.sh`
- build image ใหม่ + `verify-usb.sh`
- บูต QEMU ไปจนถึงหน้า installer
- ตรวจว่าไม่มีค้างที่ splash และ installer ยังรับ input

## 6) ความเสี่ยง

- ถ้า `plymouth quit --retain-splash` ไม่รองรับใน Plymouth รุ่นนี้
  `-` นำหน้าคำสั่งจะทำให้ไม่ล้ม แต่ splash อาจถูกเคลียร์ตามเดิม
- ถ้า installer ไม่วาดจอแรก โลโก้ TMOS อาจค้างอยู่
  ต้องตรวจว่า `tt-installer` เขียน tty1 ทันที
- `TTYReset=no` อาจทำให้ state ของ TTY ค้างหลัง installer exit
  แต่ installer จบด้วย reboot/poweroff จึงไม่กระทบ getty
- การทดสอบ QEMU อาจเห็น logo ต่างจากเครื่องจริงเล็กน้อย
  ต้องยืนยันบน ASUS Vivobook อีกครั้ง

## 7) หมายเหตุ: “Checking Fedora repositories”

ข้อความนี้ไม่เกี่ยวกับ logo และไม่ใช่ network:

- เป็นขั้นตรวจ repo offline ใน USB
- ตรวจ `repomd.xml`, `SHA256SUMS`, checksum RPM
- ทำก่อนแตะดิสก์
- อาจใช้เวลาตามจำนวน RPM

ถ้าต้องการลดความสับสน แยกงานได้โดยเปลี่ยนชื่อ step เป็น
`Verifying offline Fedora packages` แต่ยังไม่อยู่ในขอบเขตแผนนี้
