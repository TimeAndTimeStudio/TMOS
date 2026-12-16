# TMOS project status — 2026-11-11

เอกสารสรุปนี้รวบรวมสถานะล่าสุดที่ตรวจจากซอร์สและ `work.md` ณ วันที่ 11 พฤศจิกายน 2026 โดยแยกผลทดสอบจริงออกจาก fixture และงานที่ยังไม่ผ่าน

## สถานะตามหัวข้อ

| หัวข้อ | ทำแล้ว/มีในซอร์ส | ยังต้องทำหรือยืนยัน |
|---|---|---|
| Fedora image build | มี version selection/manifest, Fedora 45 builder ผ่าน QEMU/KVM และ USB image ผ่าน verifier ตามบันทึก build | ทดสอบติดตั้ง image ใน VM แยกและ first boot; ตรวจว่า package outputs ตรงซอร์สล่าสุด |
| OpenCL AMD | ซอร์สเปิด Rusticl ใน RadeonSI, มี ICD registration, dependency `ocl-icd` และ verifier ตรวจ payload | payload/RPM เก่าที่ไม่มี Rusticl ถูกลบแล้ว; ต้อง rebuild/repackage แล้วทดสอบ Rusticl จริง |
| OpenCL บนเครื่องพัฒนา | ทดสอบ ROCm platform/device enumeration และรัน vector-add 256 work-items บน AMD gfx1032 ผ่าน | ไม่ใช่ผลของ Rusticl; FFmpeg สร้าง OpenCL device ไม่ผ่านใน probe นี้ |
| Intel GPU | มี Mesa Intel builder, Intel media stack packaging, GmmLib/iHD/i965 และ installer wiring | ยังไม่มีผล hardware test บน Intel N100 หรือ HD Graphics 2500; ทดสอบ encode/decode, KMS และแอปจริง |
| GNOME 51/Fedora 45 | มี compatibility adapter/metadata และ source/static regression | ต้องทดสอบ Shell session จริง ครอบคลุม Overview, wallpaper, lock/unlock และ enable/disable |
| Fedora 46/GNOME 52 | มีทิศทางให้อัปเดตผ่าน compatibility layer | ยังไม่ประกาศรองรับจนมีแพ็กเกจเป้าหมายและทดสอบ runtime จริง |
| Plymouth | มีธีม boot และ shutdown แบบนิ่งบางเส้นทาง และ readiness logic ของ installer | ทดสอบ boot/shutdown บนเครื่องจริงทั้ง BGRT และไม่มี BGRT; installed-system handoff ยังไม่ยืนยัน |
| QEMU/KVM | มี build controller และ Fedora 45 guest build/verifier สำเร็จตามบันทึก | image ยังไม่ได้ติดตั้งจน first boot ใน VM แยก; QEMU ไม่ยืนยัน KMS/VA-API ของ GPU จริง |
| TMS | มี DRM/KMS broker, media engine, GPU bridge และ fixture coverage | hardware stability, VA-API, preview/RTMP, frame pacing และ AMD/Intel acceptance ยังต้องทดสอบจริง |

## หลักฐาน OpenCL รอบล่าสุด

- เครื่องพัฒนามี `ocl-icd`, `libOpenCL.so.1`, `rocm-opencl` และ `/etc/OpenCL/vendors/amdocl64.icd` ซึ่งชี้ไป `libamdocl64.so.7.1`.
- เมื่อทดสอบนอก sandbox ตัว loader พบ AMD `gfx1032` และการรัน kernel บวกเลข 256 ค่าได้ผลถูกต้อง.
- การทดสอบนี้ยืนยัน ROCm OpenCL บนเครื่องพัฒนาเท่านั้น ไม่ได้ยืนยัน Rusticl ใน TMOS.
- ก่อน cleanup, `build/verify-amd-mesa-payload.sh` ปฏิเสธ payload เพราะขาด `libRusticlOpenCL.so`; RPM เก่าไม่มีไฟล์ Rusticl/ICD และไม่มี `Requires: ocl-icd`. Payload/RPM เก่าชุดนั้นถูกลบตามคำสั่งแล้ว.
- ซอร์ส builder ปัจจุบันตั้ง `-Dgallium-rusticl=true`, เปิด Rusticl สำหรับ `radeonsi`, ลง `.icd` และตรวจ libclc. ต้องสร้าง payload/RPM ใหม่ก่อนประกอบ image ที่ต้องการ Rusticl.

## กติกาอ่านสถานะ

- “มีในซอร์ส” หมายถึงโค้ด/configuration ถูกเพิ่มแล้ว ไม่ได้แปลว่าถูก build หรือส่งเข้า image ล่าสุด
- “ผ่าน fixture” ไม่ใช่ hardware test
- “image verifier ผ่าน” ไม่ใช่การติดตั้งและบูตจนใช้งานได้
- สำหรับ release ให้ตรวจ artifact path, SHA-256 และ manifest ของรอบเดียวกัน

รายละเอียดตามลำดับเวลาอยู่ใน [work.md](../work.md); แผน build ปัจจุบันอธิบายใน [fedora-image-build.md](fedora-image-build.md)

ข้อมูล build เก่าที่ลบตามคำขอ: แผน Mesa layout ที่ขัดกับ config ปัจจุบัน, Mesa payload ที่ขาด Rusticl, RPM AMD Mesa รุ่นเก่าทั้ง output/staging/work cache และ OpenCL probe ชั่วคราว ถูกลบแล้ว ซอร์ส/build scripts และ release `.img` ไม่ถูกลบ; release image คง SHA-256 ที่บันทึกไว้ใน `work.md`.

