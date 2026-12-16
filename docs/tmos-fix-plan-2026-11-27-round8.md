# TMOS — แผนแก้รอบ 8 (2026-11-27)

> **สถานะ: เขียนแผนเท่านั้น — ยังไม่แก้โค้ด / ยังไม่ build**
> หลักฐานที่ตรวจจาก `/home/timeandtime/Mounts/TMOS`:
> - `/etc/plymouth/plymouthd.conf`: `Theme=tmos-bgrt`, `ShowDelay=0`, `DeviceTimeout=8`, `UseSimpledrm=1`
> - `/usr/share/plymouth/themes/tmos-bgrt/tmos-bgrt.plymouth`: `ModuleName=two-step`, `UseFirmwareBackground=true`, `UseAnimation=false`
> - Journal `-b 0` (เครื่อง AMD `DIMGREY_CAVEFISH`): `dracut-cmdline` มี `rd.driver.pre=amdgpu rd.driver.pre=nvme rd.driver.pre=simpledrm` → `amdgpu` โหลดใน initramfs ตอน `23:09:30`

---

## เฟส 1 — เพิ่มการรองรับ Intel N100 กลับมาให้ครบเหมือนเดิม

### 1.1 เป้าหมาย
- คืนระบบ build และ verify ของ **Intel N100** (`Intel VA drivers`, `Intel Mesa`, `tmos-intel-mesa.rpm`, `tmos-intel-media.rpm`) กลับมาให้ครบทุกจุดเหมือนก่อนรอบ 7

### 1.2 จุดที่ต้องแก้กลับ
1. `build.sh`:
   - คืน stage `'Intel VA drivers'` (`build/build-intel-media-stack.sh`) และ `'Intel Mesa'` (`build/build-intel-mesa.sh`) ใน `stage_ids` / `stage_labels` / `run_step` (ครบ 14 guest steps / 20 total steps)
   - คืน `mesaIntel` และ `intelMedia` ใน `dependencyFingerprints` ของ `build-manifest.json`
2. `build/run-qemu-build.sh`:
   - คืน `'Intel VA drivers'` และ `'Intel Mesa'` ใน `guest_labels` (ให้ตรง 20/20 steps)
3. `build/build-usb.sh`:
   - คืน `usb-dep-intel-mesa`, `usb-dep-intel-media`, `build-intel-mesa-rpm.sh`, `build-intel-media-rpm.sh`, `for mesa_variant in amd intel vm;`, และ `tmos-intel-media.rpm`
4. `build/verify-usb.sh`:
   - คืนรายการตรวจ `tmos-intel-mesa.rpm` และ `tmos-intel-media.rpm` พร้อมคืน `VERIFY_PROGRESS_TOTAL[packages]=79`
5. Tests (`tests/test-build-version-selection.cjs`, `tests/test-mesa-scripts.cjs`):
   - คืน assertion ของ Intel Mesa / Intel VA / `VERIFY_PROGRESS_TOTAL[packages]=79`

---

## เฟส 2 — แก้ Plymouth (`tmos-bgrt`) บน Target ให้ทำงานได้จริงเหมือน Live USB

### 2.1 สาเหตุที่พบจากการเทียบ Live USB กับ Target (`/home/timeandtime/Mounts/TMOS`)
1. **ความต่างจุดที่ 1 (`label-pango.so` ใน initramfs)**:
   - ใน Live USB (`build/build-initramfs.sh` บรรทัด 103–106) ระบุชัดเจนว่า **ห้ามใส่ `label-pango.so`** เพราะธีม `two-step` ของ TMOS ใช้เฉพาะ `watermark.png` ไม่ใช้ text label และถ้าใส่ `label-pango.so` โดยไม่มี libpango/cairo/fontconfig ครบใน initramfs จะทำให้โหลด plugin พังได้
   - แต่ใน `tt-install-target` ของ Target เราไปใส่ `label-pango.so` เพิ่มเข้าไป
2. **ความต่างจุดที่ 2 (`force_drivers` ของ `amdgpu`/`i915` ใน initramfs)**:
   - ใน Live USB ใช้ `simpledrm` ล้วนๆ ใน initramfs (`UseSimpledrm=1`) ไม่โหลด `amdgpu`/`i915` ใน initramfs → `two-step` จึงเปิด `simpledrm` + อ่านภาพ BGRT จาก firmware ได้ทันที
   - แต่ใน Target เราใส่ `force_drivers+=" amdgpu "` / `i915` เข้าไปใน `/etc/dracut.conf.d/99-tmos-gpu.conf` ทำให้ `amdgpu` โหลดและ `vgaarb: deactivate vga console` ใน initramfs แข่งกับ `simpledrm` ก่อน `plymouth-start.service`

### 2.2 แนวทางแก้
1. เอา `label-pango.so` ออกจาก `plymouth_install_files` ใน `tt-install-target` ให้เหมือน Live USB (`build-initramfs.sh`) เป๊ะ — คงไว้เฉพาะ `two-step.so`, `details.so`, `text.so`, `renderers/drm.so`, `renderers/frame-buffer.so` และ `--include "$target_theme_dir" "$target_theme_dir"`
2. ลบ `/etc/dracut.conf.d/99-tmos-gpu.conf` (`force_drivers+=" i915 "` / `amdgpu`) และ `i915.fastboot=1` ออกจาก `tt-install-target` เพื่อให้ initramfs ของ Target ใช้ `simpledrm` ล้วนๆ เหมือน Live USB 100% (แล้วค่อยโหลด `amdgpu`/`i915` จาก rootfs หลัง switch-root ตาม design เดิม)
3. คืน check ใน `tt-install-target` บรรทัด 1979–1995 ให้สอดคล้องกับ initramfs แบบ `simpledrm` ล้วน

### 2.3 เกณฑ์ผ่าน
- บูต Target ทั้งบน **AMD** และ **Intel N100** แสดงธีม `tmos-bgrt` (โลโก้ OEM → TMOS) ได้เหมือน Live USB โดยไม่ fallback ไปขึ้นจุดสามจุด (`tribar`)

---

## เฟส 3 — ทดสอบและ Build USB Image ใหม่

1. รัน `bash build/preflight-tests.sh` ให้ผ่าน 100%
2. รัน `./build.sh` สร้าง USB image ใหม่ (ครบ 20/20 ขั้นตอน รวม Intel N100 + AMD + VM)
3. ทดสอบบูตบนเครื่องจริงทั้ง AMD และ Intel N100
