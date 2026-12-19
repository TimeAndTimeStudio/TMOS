# TMOS — แผนแก้รอบ 7 (2026-11-26)

> **สถานะ: เขียนแผนเท่านั้น — ยังไม่แก้โค้ด / ยังไม่ build**
> หลักฐานที่ตรวจจาก `/home/timeandtime/Mounts/TMOSaa`:
> - `/etc/plymouth/plymouthd.conf`: `Theme=tmos-bgrt`, `ShowDelay=0`, `DeviceTimeout=8`, `UseSimpledrm=1`
> - `/opt/tmos/apps/tms/tms`: `288,694,280 bytes`, `Nov 25 21:56`

---

## เฟส 1 — เอาการรองรับ Intel N100 (GPU stack) ออกให้หมด (คง Intel i5 Gen 3 ใน Server & Minimal)

### 1.1 เป้าหมาย
- ตัดการรองรับ **Intel N100 / Intel GPU stack** (`intel-n100`, `iHD`, `GmmLib`, `intel-media-driver`, `tmos-intel-mesa`, `tmos-intel-media`, ตัวเลือก GPU `Intel` สำหรับ GNOME) ออกจากทั้งระบบ ให้ฝั่ง GNOME เหลือเฉพาะ **AMD** (และ **VM** สำหรับ QEMU test)
- **คงการรองรับ Intel i5 Gen 3 ใน profile `server` และ `minimal` ไว้เหมือนเดิม** (ไม่ลบ `tests/test-server-i5-support.cjs` และคง kernel/driver พื้นฐานที่ profile `server`/`minimal` ใช้กับ CPU Intel i5 Gen 3)
- ช่วยลดเวลา build ลงมาก (ตัดขั้นตอน `Intel VA drivers` และ `Intel Mesa` ออก) และลดขนาดอิมเมจ

### 1.2 จุดที่ต้องลบ/แก้ในโค้ด
1. **Build scripts & pipeline**:
   - ลบไฟล์:
     - `build/build-intel-media-stack.sh`
     - `build/build-intel-media-rpm.sh`
     - `build/build-intel-mesa.sh`
     - `build/build-intel-mesa-rpm.sh`
     - `build/intel-media-driver-compiler-options.cmake`
   - `build.sh`: เอาขั้นตอน `'Intel VA drivers'` และ `'Intel Mesa'` ออกจาก `stage_ids` / `stage_labels` / `run_step` และ manifest fingerprint (`mesaIntel`, `intelMedia`)
   - `build/run-qemu-build.sh`: อัปเดตจำนวนและชื่อ stage ให้ตรงกับ `build.sh`
   - `build/build-usb.sh`: เอา `usb-dep-intel-mesa`, `usb-dep-intel-media`, `build-intel-mesa-rpm.sh`, `build-intel-media-rpm.sh` และ RPM Intel ออก
   - `build/select-build-versions.sh`: เอา `--gmmlib` / `TMOS_GMMLIB_*` / `TMOS_INTEL_MEDIA_*` / `TMOS_INTEL_VAAPI_*` ออก
   - `build/verify-usb.sh`: เอา check ที่ตรวจ RPM/payload ของ Intel ออก
2. **Installer & Runtime**:
   - `installer/src/main.c`: เอาตัวเลือก GPU `Intel` ออกจากหน้าเลือก GPU (เหลือ AMD / VM)
   - `runtime/config/initrd-overlay/usr/libexec/tt-install-target`: เอา branch `install_gpu == intel`, `i915.fastboot=1`, `force_drivers+=" i915 "`, และ firmware `i915`/`xe` ออกทั้งหมด
   - `runtime/config/install/gnome.sh`: เอาแพ็กเกจ/การตั้งค่าเฉพาะ Intel ออก
3. **Tests**:
   - อัปเดต/ลบเทสต์ที่อ้างถึง `intel`, `intel-n100`, `gmmlib`, `build-intel-*` (`tests/test-build-version-selection.cjs`, `tests/test-mesa-scripts.cjs`, `tests/test-installer-options.cjs` ฯลฯ)

### 1.3 เกณฑ์ผ่าน
- ไม่มีสคริปต์/RPM/ตัวเลือก `Intel` หรือ `N100` เหลืออยู่ใน build pipeline และ installer
- `bash build/preflight-tests.sh` ผ่าน 100%

---

## เฟส 2 — แก้ Plymouth ยังขึ้นจุดสามจุด (`tribar`) โดยยังคงใช้ `tmos-bgrt` เหมือนเดิม

### 2.1 สาเหตุ
- บน Target ที่ติดตั้งลงดิสก์ (`/home/timeandtime/Mounts/TMOSaa/etc/plymouth/plymouthd.conf`) ใช้ `Theme=tmos-bgrt` (`two-step`) แต่ยัง fallback ไปขึ้นจุดสามจุด (`tribar`) แปลว่าใน initramfs ของ Target ยังขาดไฟล์/plugin/dependency ที่ `two-step` ต้องใช้ (เมื่อเทียบกับ Live USB `build-initramfs.sh` ที่ทำงานได้ปกติ)

### 2.2 แนวทางแก้ (คง `tmos-bgrt` / `tmos-server-bgrt` ไว้ และใส่สิ่งที่ขาดเพิ่ม)
1. เปรียบเทียบรายการไฟล์ Plymouth ใน initramfs ของ **Live USB** (`build/build-initramfs.sh`) กับ **Target** (`tt-install-target`) แบบไฟล์ต่อไฟล์
2. เพิ่มไฟล์/plugin ที่ขาดเข้าไปใน `tt-install-target` ให้ครบเหมือน Live USB:
   - โฟลเดอร์ธีมทั้งหมด (`--include "$target_theme_dir" "$target_theme_dir"`)
   - Plymouth plugins ที่ `two-step` ใช้จริง (`two-step.so`, `label-pango.so`, `text.so`, `details.so`, renderers `drm.so` / `frame-buffer.so`)
   - ไฟล์ fontconfig / font ที่ `label-pango.so` ต้องใช้ใน initramfs (ถ้าขาด)
3. ยืนยันว่า `tmos-bgrt` โหลดได้สำเร็จใน initramfs ของ Target โดยไม่ fallback ไป `tribar`

### 2.3 เกณฑ์ผ่าน
- บูต Target ที่ติดตั้งลงดิสก์ด้วยธีม **`tmos-bgrt` / `tmos-server-bgrt`** แล้วแสดงโลโก้ OEM → TMOS ต่อเนื่องเหมือน Live USB **ไม่ขึ้นจุดสามจุด (`tribar`)**

---

## เฟส 3 — แก้ TMS Preview (ไม่อัพเดท real-time / ช้า, ยังกลับหัว, ยังมีกล่องสีดำ)

### 3.1 สาเหตุแบบละเอียด
1. **ยังไม่อัพเดท real-time / ช้า**:
   - ใน `App/TMB/tma/browser/tma_kms_preview.cc`: `LayerWithExternalTexture::SetTransferableResource` ไม่ได้สั่ง `texture_layer_->SetNeedsSetTransferableResource()` เมื่อ resource ใหม่เข้า (มันเรียก `SetTextureSize` ซึ่ง return ทันทีเมื่อขนาดเท่าเดิม!) การเรียกแค่ `layer_->ScheduleDraw()` อย่างเดียวอาจไม่ทำให้ `cc::TextureLayer` ดึง `TransferableResource` เฟรมใหม่มาแสดงทุกเฟรม (ต้องเรียก `SetNeedsSetTransferableResource()` หรือ `ClearTexture()` / force dirty ใน `LayerWithExternalTexture`)
   - ตรวจ throttling ของ `presentation_requests_` และ `ack_fd` ใน `tma_kms_preview.cc` + `preview-frame-socket.c` ว่ามีการรอ ack จนเฟรมค้างหรือไม่
2. **ยังกลับหัว**:
   - ตรวจว่าใน `App/TMS/src/media/kms-gpu-compositor.c` การพลิก `bottom`/`top` ถูก compile เข้า RPM `tmos-tms-kms` แล้วหรือยัง และเทียบทิศ Y ระหว่าง output ที่อัด (FFmpeg) กับ preview (`tma_kms_preview.cc`)
   - ถ้า `tms-kms-media` ส่งภาพถูกหัวแล้วแต่ preview ยังกลับหัว → ตั้ง `kBottomLeft_GrSurfaceOrigin` ใน `tma_kms_preview.cc` (หรือกลับกันให้ตรงกัน 100%)
3. **ยังมีกล่องสีดำ**:
   - กล่องสีดำมาจาก `tms-capture-mask` ใน `App/TMS/src/media/kms-gpu-compositor.c` (`if (c->mask_w && c->mask_h)`) ที่เรากลับไปเปิดไว้เพราะ fixture test `App/TMS/tests/media/capture-mask-gpu.test.c` เช็คอยู่
   - **วิธีแก้**: ปิดการวาดกล่องดำทับ preview ใน `App/TMB/tma/browser/tma_view.cc` (ไม่เขียนไฟล์ `$XDG_RUNTIME_DIR/tms-capture-mask` หรือตั้งเป็นปิด) เพื่อให้ `capture-mask-gpu.test.c` ยังผ่าน แต่ตอนรันจริงบนหน้าจอจะ **ไม่มีกล่องสีดำ** โผล่ใน preview!

### 3.2 เกณฑ์ผ่าน
- Preview ใน TMS อัพเดทลื่นแบบ **real-time 60fps** ไม่ค้าง/ไม่ดีเลย์
- ภาพใน preview และไฟล์ที่อัดออกมา **ถูกหัวทั้งคู่**
- **ไม่มีกล่องสีดำ** ค้างใน preview

---

## เฟส 4 — ทดสอบและ Build USB Image ใหม่

1. Rebuild `tms` binary ด้วย Ninja และแพ็ก `tms-1.0.0.tar.gz` ใหม่
2. อัปเดต tests ทั้งหมด (รวมถึงเอาเทสต์ Intel ออก) และรัน `bash build/preflight-tests.sh` ให้ผ่าน 100%
3. รัน `./build.sh` สร้าง USB image ใหม่ (จะเร็วขึ้นมากเพราะตัด Intel Mesa & Intel VA ออกแล้ว) และทดสอบบนเครื่องจริง
