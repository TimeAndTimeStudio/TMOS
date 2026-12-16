# TMOS hardware verification checklist (RX 6600 / N100)

ทำหลังบูต TMOS บนเครื่องจริง (ไม่ใช่ VM) และล็อกอินเดสก์ท็อปแล้ว

## 1) ยืนยันว่าใช้ GPU จริง
```bash
cat /sys/class/drm/card*/device/vendor /sys/class/drm/card*/device/device
# AMD RX 6600: 0x1002 / 0x73ff
ls -l /dev/dri/
```

## 2) TMS KMS capture (ต้องมี Wayland session + DRM master)
```bash
export XDG_RUNTIME_DIR=/run/user/$(id -u)
/opt/tmos/apps/tms/tools/tms-kms-client --list
```
คาดหวัง: มี display อย่างน้อย 1 รายการ (`id`, `width`, `height`, `refresh`)
แล้ว capture:
```bash
id=$(/opt/tmos/apps/tms/tools/tms-kms-client --list \
     | sed -n 's/.*"id":"\([0-9a-f]*\)".*/\1/p' | head -1)
/opt/tmos/apps/tms/tools/tms-kms-client --capture "$id" > /tmp/tms-capture.json
ls -l /tmp/tms-capture.json
```
- ผ่าน: ได้ภาพ/ข้อมูล capture ของจอจริง
- ถ้า `displays: []`: ตรวจว่าล็อกอินแบบ Wayland (`echo $XDG_SESSION_TYPE` = wayland)
  และ `systemctl status tms-kms-broker`

## 3) TMV export ด้วย VA-API จริง
เปิด TMV → import คลิป → export แล้วดูสถานะ หรือใช้ API:
```bash
curl -s http://127.0.0.1:8656/api/health
```
คาดหวัง: export `status=done`, `error=null` และไฟล์ .mp4 เล่นได้
ตรวจไฟล์:
```bash
ffprobe -v error -show_entries stream=codec_name,width,height,r_frame_rate \
  -of default=nw=1 <export.mp4>
# คาดหวัง h264, 1920x1080, 60/1
```

## 4) Plymouth handoff บนจอจริง
- อัดวิดีโอตอนบูต (มือถือ 240fps หรือ capture card)
- ตรวจช่วง logo TMOS → login prompt
- ผ่าน: ไม่มีจอดำหลายเฟรม; ที่ยอมรับได้คือ 1 เฟรม transition (~16–60 ms)

## 5) TMC เปิดครบ 7 แอป
ล็อกอินแล้วเปิด TMC จากเมนู หรือ:
```bash
curl -s http://127.0.0.1:8650/api/apps | head -c 500
```
กดเปิด TMF, TMG, TML, TMS, TMT, TMSSH, TMV
คาดหวัง: ทั้ง 7 ตัวมีหน้าต่าง/โปรเซสอยู่ (TMS/TMV ต้องมี AMD/Intel VA-API)

## ผลที่บันทึกไว้แล้ว (2026-11-23)
- RX 6600 (host `1002:73ff`): TMOS `tmos-amd-mesa` 26.2.6 + VA-API 1.24
  เข้ารหัส H.264 High สำเร็จ (30/30 เฟรม, exit 0)
- TMV export ผ่าน TMOS stack: `status=done`, 1920×1080@60, h264 High + AAC, 2.0 s
- VM ไม่มี VA-API → TMS/TMV เปิดไม่ได้ (คาดไว้); 5/7 แอปทำงานใน VM
