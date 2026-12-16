# TMOS Installer — Defects & Fixes (2026-11-12)

วินิจฉัย 2 ปัญหาที่รายงาน + 1 ปัญหาเพิ่มที่เจอระหว่างทดสอบ รันอิมเมจจริงใน
QEMU/KVM (headless OVMF, `-vga std -display none`, HMP screendump + sendkey)
และ disassembly ของ plymouth บน host เพื่อระบุ root cause ที่แท้จริง

สถานะ: **แก้ source แล้ว** ทุกจุด (label bug + step-5 dnf5) — **ต้อง rebuild
อิมเมจ** จึงจะเห็นผลในภาพจริง (อิมเมจ release ปัจจุบันยังเป็นตัวเก่า, md5
`6c313ae379175e6d908825c834049578` ไม่เปลี่ยน)

## ปัญหา 1 — Plymouth ไม่ออกตอนบูตตัวติดตั้ง

**อาการ:** หน้าจอค้างเป็นข้อความ boot แบบ text, splash ของธีม `tmos-installer`
ไม่ขึ้นเลย (เฟรม 109/110 byte-identical ~30 KB = ไม่มีเฟรมไหนเป็น splash)

**Root cause (ยืนยันจาก backtrace + disassembly):** `plymouthd` crash เป็น
segfault **ทุกบูต** ที่ `ply_console_viewer_hide+0x4` (= `movzbl 0x40(%rdi)`
อ่าน `viewer->in_progress` ขณะ `rdi`(viewer) เป็น **NULL**) เรียกผ่าน display
ops vtable จาก plugin `script.so` ระหว่าง `ply_boot_splash_show`

- ไม่ใช่ปัญหากราฟิก/DRM/KMS — serial log แสดง `bochs-drm`, `fb0`,
  `fbcon ... is primary device`, `Started plymouth-start.service` ครบทุกอย่าง
- crash อยู่ที่ **โค้ด stock plymouth `script` plugin** (TMOS ใช้ `script.so`
  stock จาก target Fedora RPM, `build/build-initramfs.sh:78-95` ไม่ compile เอง)
- **ไม่ fatal** — boot ยังเดินต่อ (หลัง crash ยังเห็น
  `Finished tt-live-hardware-ready.service`, `Starting NetworkManager`) แค่ไม่มี splash

**Fix (ต้อง rebuild + test):** ต้องแก้ฝั่ง plymouth — NULL-guard ใน console-viewer
hide path ของ script plugin (source `src/plugins/script/script-plugin.c`) หรือ
ใช้ plymouth build ที่แก้แล้ว ทางแก้ฝั่ง theme (script) งดไม่ได้ เพราะ crash อยู่ใน
`show_splash` op ของ plugin ซึ่งรันโดยไม่ขึ้นกับเนื้อหา script ของธีม จึงแก้ฝั่ง theme
ไม่ได้ และ host ขาด `splashimage` module (มีแค่ `script/two-step/details/label-*/text/tribar`)
จึง switch ธีมไป `splashimage` ไม่ได้

## ปัญหา 2 — ติดขัดที่ขั้น "check fedora" (step 2 ของ `tt-install`)

**อาการ (ยืนยัน QEMU):** `step2-j.png` — ขั้น 1 `Checking the amd graphics stack`
DONE, ขั้น 2 `Checking Fedora repositories` **ค้าง 99% TODO** (RUN/DONE events
ถูก reject), ขั้น 3-4 DONE, ขั้น 5 FAIL → "Installation failed"

**Root cause:** label ไม่ตรงกันระหว่าง plan กับ step header

- plan label (บรรทัด 71) เขียน `'Checking Fedora repositories'`
- `step_header` (บรรทัด 176/504) เขียน `'Checking the embedded Fedora snapshot'`
- `installer/src/main.c:263` ตรวจว่า label เปลี่ยนหลัง plan lock →
  `install_plan_error` → `result=2` = "Installation failed"

**Fix (แก้แล้ว, ตรวจสอบด้วย grep):** ปรับให้ทั้ง 4 จุด (บรรทัด 71, 176, 201, 504)
ใน `runtime/config/initrd-overlay/usr/libexec/tt-install-target` เป็น
`'Checking Fedora repositories'` เหมือนกันหมด + `bash -n` ผ่าน

## ปัญหา 3 (เจอเพิ่ม) — step 5 พังจริงจาก dnf5 dependency

**อาการ:** จาก `/var/log/tmos-installer.log` (ดึงจากดิสก์เป้าหมาย, 1407 บรรทัด)
ขั้น 2 ผ่านจริง ("Embedded Fedora snapshot is ready in 4 seconds") แต่ขั้น 5
`Fedora package installation failed with exit 1` — dnf5 dependency resolution:

- `tmos-amd-mesa-26.3.0-1.fc45` ต้องการ `libclang-cpp.so.23.1()(64bit)`,
  `libclang-cpp.so.23.1(LLVM_23.1)(64bit)`, `libLLVMSPIRVLib.so.23.1()(64bit)` —
  **nothing provides**
- `pkgconfig(libdrm) >= 2.4.133` — nothing provides
- Problem 2 (selinux-policy / dnf5 / rpm-libs "cannot install the best candidate")
  เป็น cascade ของปัญหา 1 (solver สร้าง transaction ไม่ได้)

**Root cause:** payload Mesa ใช้ **Rusticl OpenCL** (`libRusticlOpenCL.so`) +
Gallium link `libclang-cpp.so.N` / `libLLVMSPIRVLib.so.N` runtime แต่

1. spec `tmos-amd-mesa` ขาด `Requires: clang-libs` + `Requires: spirv-llvm-translator`
   (มีแค่ `llvm-libs` + `spirv-tools-libs` → `libLLVM.so`/`libSPIRV-Tools` ผ่าน แต่
   `libclang-cpp`/`libLLVMSPIRVLib` ไม่มีผู้ให้)
2. snapshot repo (curated `--alldeps`) **ไม่มี** `clang-libs`/`spirv-llvm-translator`
   เพราะ `tmos-amd-mesa` อยู่ใน repo `tmos-local` แยก → dnf5 ไม่ resolve deps ของมัน
3. `dri.pc` มี `Requires.private: libdrm >= 2.4.133` → rpmbuild แปลงเป็น runtime
   require `pkgconfig(libdrm)` ซึ่งต้อง `libdrm-devel` (snapshot ไม่มี)

**Fix (แก้แล้ว 3 จุด, สอดคล้องกัน):**

1. `build/build-amd-mesa-rpm.sh` (spec heredoc): เพิ่ม `Requires: clang-libs`
   และ `Requires: spirv-llvm-translator`
2. `config/packages/tmos-rpm-runtime.txt`: เพิ่ม `clang-libs` + `spirv-llvm-translator`
   ให้ snapshot (`fedora-local`) รวม 2 แพ็กเกจนี้
3. `build/build-amd-mesa-rpm.sh` (%install): ล้างบรรทัด `Requires`/`Requires.private`
   ออกจาก `.pc` ที่ ship เพื่อกำจัด require `pkgconfig(libdrm)` เท็จ

## รายการที่ต้อง rebuild + QEMU test เพื่อยืนยัน

- step-5 dnf5: หลัง rebuild ต้องยืนยันว่าขั้น 5 ผ่าน (base install สำเร็จ)
- step-2 label: ยืนยันว่าขั้น 2 ไม่ค้าง (ภาพจริงยังเป็นตัวเก่าจน rebuild)
- Plymouth: แก้ด้วยการ patch source plugin `script.so` (NULL-guard console
  viewer) + rebuild plugin + inject เข้า initramfs/live-root/installed-system
  — ดู `docs/plymouth-status.md`; ต้อง rebuild + QEMU boot/install test

## หลักฐาน (ไฟล์ชั่วคราวใน `/tmp/opencode/tmos-qemu/run/`)

- `shots/ply/ply-001.png` — backtrace ของ plymouthd crash
- `shots/step2-j.png` — QEMU proof ขั้น 2 ค้าง 99%
- `serial-dbg.log` — serial verbose แสดง DRM/fbcon OK + plymouth-start OK
- `install.log` — log เต็มของ installer รวม step-5 dnf5 failure
- `media-debug.img` — copy ของอิมเมจสำหรับทดสอบ (grub.cfg แก้ console/verbose)
