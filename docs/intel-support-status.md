# Intel GPU support status

อัปเดต 2026-11-19

## ขอบเขตที่รองรับ

TMOS รองรับ Intel GPU **เฉพาะ N100 (Alder Lake-N, Gen12)** สำหรับ profile
`gnome` เท่านั้น เครื่อง Intel รุ่นเก่า เช่น i5 gen 3 (Ivy Bridge / HD Graphics
2500) ให้ติดตั้งแบบ `server` ซึ่งไม่ลง graphics stack เลย

| งาน | Intel stack ใน TMOS | หมายเหตุ |
|---|---|---|
| EGL/GLES/GBM | Mesa Gallium `iris` | N100 ใช้ Gen12; build ตัด `crocus` (Gen4-7) ออก |
| Vulkan | `intel` (ANV) | build ตัด `intel_hasvk` (Haswell และเก่ากว่า) ออก |
| VA-API | Intel Media Driver `iHD` + GmmLib | N100 ใช้ iHD; ไม่ build legacy `i965` แล้ว |
| OpenCL | ไม่เปิด Rusticl ใน Intel Mesa build | OpenCL ในงานนี้เลือกเฉพาะ AMD/RadeonSI |

Mesa จัดการงานแสดงผล/กราฟิก ส่วน VA-API driver จัดการ decode/encode
การมี Mesa Intel อย่างเดียวไม่แปลว่ามี Intel video acceleration

## สิ่งที่มีในซอร์ส

- `build/build-intel-mesa.sh` และ `build/build-intel-mesa-rpm.sh` build
  `iris` + `intel` (ANV) และบันทึก manifest ว่า `gpu=intel-n100`
- `build/build-intel-media-stack.sh` build เฉพาะ GmmLib + iHD และตรวจว่า
  payload ต้องไม่มี `i965_drv_video.so`
- `build/build-intel-media-rpm.sh` และ `build/verify-usb.sh` ปฏิเสธ RPM
  ที่ยังมี legacy i965
- `build/build-steam32-gl.sh` เหลือ driver `radeonsi` + `iris`
- Installer แสดงตัวเลือกเป็น **Intel N100** (ไม่มีข้อความอธิบายบนจอแล้ว);
  เครื่อง Intel รุ่นเก่าใช้ Server profile ซึ่งไม่ถาม graphics และไม่ลง
  graphics stack

## ข้อจำกัดและงานค้าง

- ยังไม่มีหลักฐานทดสอบบน Intel N100 จริง
- ต้องทดสอบ render-node matching, Mesa renderer, VA-API encode/decode ด้วย
  media จริง, TMS preview และแอปที่อาศัย GPU
- ตรวจ Wi-Fi ที่ตัว installer เลือกเปิด/ปิดแยกจากการเลือก GPU;
  graphics policy ไม่ควรตัด wireless firmware
- บันทึก GPU PCI ID, kernel driver, render node, Mesa/VA versions และผลจริง
  ห้ามใช้ QEMU fixture แทน hardware result

## Server profile — Intel i5 gen 3 (Ivy Bridge / HD Graphics 2500/4000)

สถานะ: **รองรับแบบ console-only** (ไม่ลง graphics stack)

- Server profile ไม่ติดตั้ง Mesa / VA-API / FFmpeg / TMS KMS / Intel media
- Boot console ใช้ tty + simpledrm/efifb จาก firmware (ไม่ต้องมี i915 ใน
  initramfs) — live USB และเครื่องที่ติดตั้งแล้วจึงขึ้น console ได้ตามปกติ
- หลัง mount root เคอร์เนลโหลด `i915` จาก `/usr/lib/modules` เอง; Ivy Bridge
  ใช้ i915 ได้โดยไม่ต้องมี GPU firmware
- Ivy Bridge ไม่ต้องใช้ GPU firmware (i915 firmware list เริ่มที่ TGL/ADLP)
  ดังนั้นการ prune firmware แบบ `gpu_policy=none` ของ Server ไม่กระทบ i5 gen 3
- **ไม่ force i915 เข้า initramfs** เพราะไม่จำเป็นต่อการบูต/console และทำให้
  initramfs โตขึ้น
- ยังต้องใช้ UEFI (installer ปฏิเสธ legacy BIOS)
- ไม่มี `crocus`/`i965`/`intel_hasvk` เพราะ Server ไม่ได้รัน GNOME หรือ
  แอปที่ต้องใช้ GL/Vulkan/VA-API

## Live media — TTY-only (2026-11-22)

- Live installer ใช้ tty/console เท่านั้น (simpledrm/efifb) จึง**ไม่ต้องใช้ GPU
  firmware หรือ GPU driver ใน boot path**
- live initramfs: ไม่มี `amdgpu`/`i915` module และไม่มี GPU firmware
  (`prune-firmware.sh ... off none off`, `--omit-drivers "amdgpu i915"`)
- live root: prune GPU firmware ออกทั้งหมด; `gpu-policy/live` blacklist
  `amdgpu`/`i915` เพื่อไม่ให้ live system โหลด driver
- `detect_install_gpu()` อ่าน **PCI class 0x03 + vendor 0x1002/0x8086** จาก
  `/sys/bus/pci/devices` แทน `/sys/class/drm` จึง detect GPU ได้แม้ไม่โหลด driver
- firmware ของ GPU ที่เลือกจะถูกติดตั้งลง **target** จาก offline RPM payload
  ตาม profile (GNOME AMD/Intel); ไม่เกี่ยวกับ live media

## Live media — offline TTY (2026-11-22)

- live installer เป็น **offline** ทั้งหมด: ไม่มี NetworkManager/network check
  และไม่มี `nmcli` หรือ DHCP step ใน UI
- ไม่มี audio driver (`kernel/sound`, `drivers/soundwire`) และไม่มี SOF firmware
  ใน live initramfs/live root; target ที่ติดตั้งยังได้ audio stack ตามปกติ
- GPU firmware/driver ไม่อยู่ใน live media; `detect_install_gpu()` อ่าน PCI

## Intel GNOME audio — standard + test option (2026-11-22)

- Standard target audio = PipeWire/WirePlumber + ALSA + `alsa-sof-firmware`
  + `alsa-ucm` for Intel GNOME. AMD uses HDA/HDMI + PipeWire (no SOF).
- During Intel GNOME installation the wizard shows **SOF audio firmware**:
  - `1) Keep (standard)` — installs `alsa-sof-firmware`/`alsa-ucm`
  - `2) Remove (test)` — installs without SOF firmware and removes it; PipeWire
    and ALSA remain, so the N100 `sof_probe_work` error can be reproduced
- Default is Keep; the test option is Intel GNOME only.
