# AMD OpenCL: loader, Rusticl และ ROCm

อัปเดต 2026-11-11

## OpenCL ถูกเรียกผ่านอะไร

โปรแกรม OpenCL ทั่วไปเรียก symbol เช่น `clGetPlatformIDs` จาก `libOpenCL.so.1` ซึ่งปกติมาจาก ICD loader (`ocl-icd` ใน Fedora) จากนั้น loader อ่านไฟล์ `*.icd` ใต้ `/etc/OpenCL/vendors/`, เปิด implementation ที่ไฟล์นั้นระบุ และส่ง API calls ต่อไปยัง implementation นั้น [Khronos อธิบายหน้าที่ของ loader](https://github.com/KhronosGroup/OpenCL-ICD-Loader#introduction) ว่าเป็นผู้ export API, enumerate implementations และ dispatch calls; loader เองไม่ได้มี GPU implementation

เส้นทาง Rusticl ที่ TMOS ตั้งใจใช้:

```text
OpenCL app
  → libOpenCL.so.1 (ocl-icd loader)
  → /etc/OpenCL/vendors/tmos-rusticl.icd
  → /usr/lib64/libRusticlOpenCL.so
  → Mesa Rusticl + RadeonSI + libclc
  → AMD GPU
```

ถ้าไม่มี loader หรือไม่มี implementation ที่ app เรียกได้ แอปที่ลิงก์กับ `libOpenCL.so.1` จะไม่สามารถ enumerate platform ผ่านเส้นทาง ICD มาตรฐานได้ การมีไฟล์ `.icd` อย่างเดียวไม่พอ ต้องมีทั้ง loader, shared library ที่อ้างถึง, dependency ครบ และอุปกรณ์ GPU ที่ runtime เข้าถึงได้ [แนวทางติดตั้ง ICD ของ Khronos](https://github.com/KhronosGroup/OpenCL-Docs/blob/main/OpenCL_ICD_Installation.txt)

## สถานะใน TMOS

- `ocl-icd` เป็น loader กลางของ Rusticl และถูกติดตั้งเฉพาะ GNOME + AMD; minimal/server ไม่มี graphics stack และ GNOME + Intel ไม่มี OpenCL
- AMD Mesa RPM ติดตั้ง implementation และไฟล์ ICD ของ Rusticl และยัง `Requires: ocl-icd`
- `build/build-amd-mesa.sh` เปิด `gallium-rusticl=true` และ `gallium-rusticl-enable-drivers=radeonsi`, ลง `/etc/OpenCL/vendors/tmos-rusticl.icd` และ copy libclc runtime
- Mesa payload verifier ตรวจว่ามี ICD ของ TMOS เพียงไฟล์เดียว ไม่ให้ ICD ทั่วไปของ Mesa ลงทะเบียนซ้ำ
- `build/verify-amd-mesa-payload.sh` และ `build/verify-usb.sh` ตรวจ library, ICD registration และ libclc
- FFmpeg build **ไม่เปิด** OpenCL แล้ว (`--enable-opencl` ถูกถอดออก) เพราะ TMS/TMV ใช้ VA-API ไม่ใช้ OpenCL filter; RPM จึงไม่ผูกกับ `ocl-icd`
- `rocm-opencl` ถูกนำออกจาก shared GNOME profile; TMOS เลือก Rusticl เป็น implementation ใน payload ของ AMD ไม่ได้เลือก ROCm เป็นค่าเริ่มต้น

## Rusticl เทียบกับ ROCm OpenCL

| ประเด็น | Rusticl (Mesa) | ROCm OpenCL |
|---|---|---|
| ความสัมพันธ์กับกราฟิก | ใช้ Gallium driver; TMOS ตั้งให้ใช้ RadeonSI | เป็น implementation แยกใน ROCm stack |
| การบรรจุ | ใช้ Mesa payload, libclc และ loader ที่มีอยู่ใน AMD profile | ต้องดึงแพ็กเกจ ROCm runtime และ dependency เพิ่ม |
| ขอบเขต | เหมาะกับการเปิด OpenCL ใน desktop stack ของ Mesa; ความสามารถขึ้นกับ driver/device และรุ่น Mesa | เหมาะเมื่อโปรแกรมต้องการ ROCm หรือ ROCm-specific compute libraries; ต้องตรวจ GPU/OS ใน compatibility matrix ของ AMD |
| การดูแลใน TMOS | เวอร์ชันเดินไปกับ Mesa ที่เลือก | เวอร์ชันและ dependency แยกจาก Mesa |
| ผลทดสอบปัจจุบัน | ผ่าน Rusticl smoke บน AMD RX 6600; FFmpeg ไม่ใช้ OpenCL แล้ว | เคยผ่าน enumeration/vector-add ก่อนติดตั้ง Rusticl payload |

Rusticl เป็น OpenCL implementation บน Gallium และต้องเปิด driver ที่ต้องการผ่าน build options หรือ runtime setting ตามเอกสาร Mesa [Rusticl documentation](https://docs.mesa3d.org/rusticl.html). ROCm เป็น platform ของ AMD ที่รองรับคุณสมบัติตามรุ่น GPU/OS ของ AMD; ไม่ควรถือว่า GPU Radeon ทุกตัวได้รับการรับรองเหมือนกัน [AMD ROCm](https://www.amd.com/en/products/software/rocm.html).

สำหรับ TMOS desktop build เลือก Rusticl เพราะ reuse Mesa/RadeonSI และไม่เพิ่ม ROCm stack ทั้งชุด ไม่ได้อ้างว่า Rusticl เร็วกว่า ROCm ทุก workload หรือแทน ROCm สำหรับแอปที่ต้องใช้ ROCm libraries.

## ผลทดสอบบนเครื่องพัฒนา

ทดสอบบน AMD Radeon RX 6600 (Navi 23) กับ Fedora 44, kernel `7.2.11-200.fc44.x86_64`:

1. AMD Mesa payload build และ verifier: **ผ่าน** — Mesa `26.2.6`, มี `libRusticlOpenCL.so`, ICD ของ TMOS และ libclc.
2. OpenCL C API: **ผ่าน** — พบ Rusticl/RadeonSI, สร้าง context/queue, compile kernel และ vector-add 256 ค่าได้ผลถูกต้อง.
3. FFmpeg payload: **ผ่าน** — FFmpeg รอบใหม่ถูก build โดยไม่มี `--enable-opencl`; verifier ยืนยัน VA-API H.264 และปฏิเสธถ้า buildconf ยังมี OpenCL (ผลด้านล่างเป็นประวัติของ FFmpeg `n8.0` ก่อนแยก OpenCL ออก)
4. FFmpeg OpenCL (ประวัติ): เคยผ่านด้วย `avgblur_opencl` เมื่อ FFmpeg ยังเปิด OpenCL; ปัจจุบันถอดออกแล้ว
5. FFmpeg RPM: ปัจจุบันต้องไม่มี `Requires: ocl-icd`/`libOpenCL`; FFmpeg `n8.0-2.fc44` เคยมี dependency นี้ก่อนแก้
6. Regression suite: **ผ่าน 19/19**.

การทดสอบ Rusticl (และ FFmpeg smoke ในอดีต) แยก ICD directory ชั่วคราวและชี้ตรงไปยัง library ใน payload ใหม่ จึงไม่ใช้ ROCm ICD ที่ติดตั้งในเครื่องเป็น implementation. Mesa แจ้งว่าไม่พบ patched Mesa libclc และเตือนว่า upstream libclc อาจมีข้อบกพร่อง; kernel smoke ผ่าน แต่ควรเก็บคำเตือนนี้ไว้เป็นความเสี่ยงสำหรับ workload อื่น.

## Artifacts และ logs

- AMD Mesa payload: `gpu-amd/mesa`.
- AMD Mesa RPM: `../TMOS-data/output/TMOS/packages/tmos-amd-mesa.rpm`.
- FFmpeg n8.0 payload: `../TMOS-data/work/TMOS/fedora-44/ffmpeg/n8.0/payload`.
- FFmpeg RPM: `../TMOS-data/output/TMOS/packages/tmos-ffmpeg.rpm`.
- Full hardware/rebuild log: `../TMOS-data/log/TMOS/opencl-validation-20261111/ffmpeg-rebuild-retry2.log`.
- Rusticl API smoke log: `../TMOS-data/log/TMOS/opencl-validation-20261111/retest.log`.

ผลนี้รับรองเฉพาะ Fedora 44 artifacts และ AMD RX 6600 ที่ทดสอบจริง ไม่รับรอง Fedora 45, Intel GPU, ทุกตัวกรอง OpenCL หรือประสิทธิภาพทุก workload.

