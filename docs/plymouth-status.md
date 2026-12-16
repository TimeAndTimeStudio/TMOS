# Plymouth และช่วงบูต TMOS

อัปเดต 2026-11-11

## เป้าหมายภาพ

| ช่วง | ภาพที่ต้องการ |
|---|---|
| Installer boot | TMOS installer artwork ตามธีม installer |
| Installed Minimal/GNOME | artwork TMOS ระหว่างบูต |
| Installed Server | artwork พร้อมชื่อ `Server` ตาม policy ที่เลือก |
| Shutdown/reboot | ไอคอน TMOS นิ่งบนพื้นดำ ไม่มี spinner/ข้อความ/animation |

ตัวอย่างภาพนิ่งตาม script ปัจจุบัน: [GNOME/workstation](../examples/plymouth-gnome.png) และ [Server](../examples/plymouth-server.png). ภาพเป็น preview ที่ render จาก artwork/script ไม่ใช่ภาพถ่ายจากการบูตจริง.

## Boot handoff

ช่วง firmware → GRUB → kernel/simpledrm → DRM/KMS อาจเปลี่ยน framebuffer หรือ display mode ทำให้จอดำได้ Plymouth พยายามใช้ framebuffer ต่อเนื่องและรับ BGRT เมื่อ firmware ส่งข้อมูลมา แต่ผลขึ้นกับ firmware, GPU driver และจังหวะ KMS ready; การแก้ theme อย่างเดียวรับประกันว่าจอดำเป็นศูนย์ไม่ได้

### แก้ 2026-11-17: ระบบที่ติดตั้งใช้ native DRM

ระบบที่ติดตั้งเคยถูกบังคับให้ใช้ `plymouth.use-simpledrm` ทั้งที่ initramfs
ถูกสร้างบนเครื่องจริงและมี `amdgpu`/`i915` อยู่แล้ว เมื่อ native DRM โหลดทับ
simpledrm, `/dev/fb0` หายและ Plymouth วาดไม่ได้ชั่วขณะ → จอดำ

เปลี่ยนเป็น:

- เอา `plymouth.use-simpledrm` ออกจาก `GRUB_CMDLINE_LINUX`
- เอา `UseSimpledrm=1` ออกจาก `/etc/plymouth/plymouthd.conf`
- เพิ่ม `GRUB_GFXMODE=auto`, `GRUB_TERMINAL_OUTPUT=gfxterm`,
  `vt.global_cursor_default=0`

live installer เปลี่ยนมาใช้ native DRM ด้วย: `build/build-usb.sh` เอา
`plymouth.use-simpledrm` ออก, `plymouthd.conf` เอา `UseSimpledrm=1` ออก
และ initramfs บังคับ `amdgpu i915 xe` พร้อม firmware อยู่แล้ว

ข้อจำกัดที่เหลือ: ช่วง firmware logo → GRUB → kernel ยังมีจอดำสั้น ๆ
ตามเวลาที่ GRUB เคลียร์จอและโหลด initramfs; ถ้าต้องการ zero-flicker
ต้องใช้ GRUB background เป็นภาพเดียวกับ Plymouth หรือเปลี่ยนไป EFI stub boot

สถานะใน `work.md`: installer readiness service ถูกปรับไม่ให้นอนรอ 15 วินาที และ shutdown/reboot ของ live installer มีภาพนิ่ง; แต่ installed-system theme ยังไม่ได้ยืนยันการ handoff จาก firmware logo ไป TMOS ภายใน session เดียว และต้องทดสอบจริงทั้งกรณีมี/ไม่มี BGRT.

## การตรวจรับ

- ตรวจ theme/plugin/assets ที่บรรจุใน initramfs ของ target Fedora
- ตรวจ installer, Minimal, GNOME และ Server แยกกัน
- ทดสอบ cold boot, reboot, shutdown, BGRT on/off และ resolution/mode change
- ตรวจว่าไม่หน่วง SSH/network/system startup และไม่มี service ค้างรอ animation
- เก็บภาพหรือวิดีโอ boot จริง; preview GIF ใน `examples/` ใช้อธิบายงานออกแบบเท่านั้น ไม่ใช่หลักฐาน runtime

## อัปเดต 2026-11-13: พบ root cause crash และแนวทางแก้ (กำลังทำ rebuild)

**ปัญหาในภาพจริง:** plymouthd crash ก่อนแสดง splash ตัวไหนเลย ทั้ง installer boot
และ installed-system boot (`backtrace` เก็บใน `docs/installer-defects-2026-11-12.md`)

**Root cause (ยืนยันจาก disassembly ของ `script.so` ใน RPM fc45):**
- Fedora 45 ships `plymouth-plugin-script-26.134.222-6.fc45` (plugin `script.so`)
- ที่ `script_lib_sprite_refresh()` มีลูป display → เรียก
  `ply_console_viewer_show()/hide(display->console_viewer)`
- `display->console_viewer` เป็น `NULL` เมื่อ `ply_console_viewer_preferred()`
  คืนค่า false (add_display กำหนด NULL)
- `ply_console_viewer_hide(NULL)` dereference NULL → SIGSEGV ทันที
- โค้ดเดิมมี guard `if (display->console_viewer != NULL)` ในฟังก์ชัน
  `print`/`clear_line` อยู่แล้ว แต่ `refresh()` ไม่มี

**แนวทางแก้ (เลือกแล้ว — patch แบบ source, ไม่สลับสอง step/spinner):**
1. Shipping patch `build/plymouth/0001-script-plugin-null-console-viewer-guard.patch`
   เพิ่ม `if (display->console_viewer == NULL) continue;` ที่จุดเรียก
2. Shipping src.rpm `build/plymouth/plymouth-*.src.rpm` + `.sha256`
   (กด GPG-verified จาก dl.fedoraproject.org, fc45)
3. `build/build-plymouth-script-plugin.sh` สเต็ปใน guest: `dnf builddep` +
   patch + `meson/ninja` เฉพาะเป้า `src/plugins/splash/script/script.so` →
   ตรวจสัญลักษณ์ ELF แล้วปล่อย `$TMOS_WORK_ROOT/TMOS/plymouth-patched/script.so`
4. ฉีดเข้า 3 จุด (ใช้ stock RPM เป็น base + overwrite ไฟล์ที่หนึ่งเท่านั้น,
   เก็บ `gpgcheck=1`):
   - installer initramfs: `build-initramfs.sh` ใช้ artifact แทน
     `--include "$script_plugin" /usr/lib64/plymouth/script.so`
   - live root: `build-live-root.sh` overwrite `$ROOTFS/usr/lib64/plymouth/script.so`
   - installed system: stage `repo/install/plymouth-script.so(.sha256)` →
     `tt-install-target` 'Configuring Plymouth' copy ไป target ก่อน
     `dracut` สร้าง installed initramfs
5. `verify-usb.sh` ตรวจ media checksum + initramfs ต้อง byte-identical กับ
   patched plugin

**สถานะ:** source/patch/build/wiring เรียบร้อย + regression tests ผ่าน
(Shell `bash -n` ทุกไฟล์, `tests/test-mesa-scripts.cjs`,
`tests/test-qemu-build-controller.cjs`, `build/preflight-tests.sh`)
→ กำลัง rebuild (เต็มรอบ ~1 ชม. ผ่าน QEMU guest fc45) แล้ว QEMU boot/install test
เพื่อยืนยัน splash และ step 2


## อัปเดต 2026-11-20: จอดำช่วง Plymouth → GDM

**อาการ:** ระบบที่ติดตั้งใหม่เห็นจอดำหลัง splash ทั้งที่ live installer แสดงปกติ
และ journal ไม่มี plymouth crash/theme error

**สาเหตุ:** `plymouth-quit.service` ถูก enable ใน `multi-user.target` และรัน
`/usr/bin/plymouth quit` (ไม่มี `--retain-splash`) ก่อนที่ GDM จะเริ่ม
ส่วน GDM เองเรียก `plymouth quit --retain-splash` เพื่อเก็บเฟรมสุดท้ายไว้
แต่เมื่อ service ข้างต้น quit ไปก่อน เฟรม splash จึงถูกซ่อนแล้ว
เหลือ VT ดำจนกว่า GDM จะวาดจอแรก

ระบบ TMOS รุ่นเก่าที่ไม่เจออาการนี้มี `plymouth-quit.service.d/tmos-boot.conf`
หน่วง 15 วินาที + `tmos-gnome-intro.service` จึงเห็น splash ค้างไว้จน GDM พร้อม
แต่ `tt-install-target` รุ่นใหม่ลบ unit/drop-in เหล่านั้นออกโดยไม่ได้ใส่
handoff แทน

**การแก้:** `tt-install-target` ติดตั้ง
`/etc/systemd/system/plymouth-quit.service.d/10-tmos-retain-splash.conf`
ที่แทน `ExecStart` เดิมด้วย

```ini
[Service]
ExecStart=
ExecStart=-/usr/bin/plymouth quit --retain-splash
```

ทำให้เฟรมสุดท้ายของ Plymouth ค้างบน VT และ GDM วาดทับโดยไม่มีช่วงดำ
ไม่หน่วง boot ด้วย `sleep` และยังลบ legacy intro units ตามเดิม

**เทสต์:** `tests/test-plymouth-handoff.cjs` (รวมใน `build/preflight-tests.sh`)
ตรวจว่ามี drop-in, แทน `ExecStart` (ไม่ append) และยังลบ legacy units
**สถานะ:** แก้ซอร์สโค้ด + เทสต์ผ่าน — ยังไม่ rebuild/ทดสอบเครื่องจริง

### 2026-11-20: dracut --install รับ directory ไม่ได้

รอบทดสอบ QEMU Intel GNOME ล้มที่ขั้น "Building initramfs and configuring UEFI boot"
ด้วยข้อความ:

```
Initramfs for 7.3.4-300.fc45.x86_64 is missing
/usr/share/plymouth/themes/tmos/tmos.plymouth.
```

สาเหตุ: `tt-install-target` ส่ง `--install "... /usr/share/plymouth/themes/$plymouth_theme"`
เป็น directory แต่ dracut `--install` ไม่ recurse เข้า directory จึงคัดลอก
เฉพาะ `/etc/plymouth/plymouthd.conf` ไม่มีไฟล์ theme เลย

แก้เป็น list ไฟล์ตรง ๆ:

```
--install "/etc/plymouth/plymouthd.conf
/usr/share/plymouth/themes/$plymouth_theme/$plymouth_theme.plymouth
/usr/share/plymouth/themes/$plymouth_theme/$plymouth_theme.script
/usr/share/plymouth/themes/$plymouth_theme/watermark.png"
```

หลังแก้ QEMU ติดตั้ง Intel GNOME ผ่านขั้น initramfs/UEFI แล้ว (ทดสอบด้วย
media ที่ patch เฉพาะสคริปต์ ไม่ได้ build image ใหม่)

### 2026-11-22: ปิดอนิเมชัน two-step (จุดสามจุด) ที่ theme และ initramfs

- `build/generate-installer-splash.cjs` เดิมเขียนเฟรม `animation-*`/`throbber-*`
  เป็น 1×1 RGBA `(255,0,0,127)` (ไม่โปร่งใสจริง) และ two-step เปิด `UseAnimation`
  ตามค่าเริ่มต้น ทำให้ throbber/progress ของ Plymouth วาดจุดได้
- แก้ให้ทุกเฟรมเป็น RGBA `(0,0,0,0)` และตั้ง `UseAnimation=false` ใน
  `[boot-up]`, `[shutdown]`, `[reboot]` ของ `tmos-bgrt.plymouth`
  โดยคง `UseFirmwareBackground=true` และ watermark TMOS ไว้
- แพตช์ทั้ง theme ที่ติดตั้งและ **initramfs** (initramfs คือชุดที่บูตจริง):
  แทน PNG 70 ไบต์ที่ hardlink กันอยู่หนึ่งไฟล์ด้วย PNG โปร่งใสขนาดเท่ากัน
  และแทน `UseEndAnimation=false` ด้วย `UseAnimation=false` โดยคงความยาวไฟล์
- คง `plymouth-quit.service.d/10-tmos-retain-splash.conf`
  (`plymouth quit --retain-splash`) เพื่อไม่ให้ framebuffer ถูกล้างก่อน GDM
- ตรวจแล้ว: เฟรมที่ติดตั้ง/ใน initramfs เป็น `(1,1) RGBA alpha 0`,
  initramfs ที่แพตช์บูตผ่าน และ `build/preflight-tests.sh` ผ่าน

### 2026-11-22 (ต่อ): logo ไม่ขึ้นเพราะ Plymouth ถูกบังคับเป็น text mode

พบจาก debug console ว่า Plymouth ตรวจเจอ serial console (`/dev/ttyS0`) แล้ว
"serial consoles detected, managing them with details forced" จึงไม่วาด
theme กราฟิก (สอง-step/logo) และไปโหมด text แทน

แก้ในซอร์ส build:
- เพิ่ม `plymouth.ignore-serial-consoles` ใน kernel cmdline ทั้งของ live
  (`build/build-usb.sh`) และของ installed GRUB (`tt-install-target`)
- จัด watermark ของ `tmos-bgrt` ให้อยู่กลางจอ (`WatermarkVerticalAlignment=.50`)
- ปิด spinner ของ AuthPrompt และเพิ่ม boot cover โลโก้ TMOS ฝั่ง GDM

ยังต้อง rebuild image แล้วทดสอบบนเครื่องจริงว่า Plymouth วาดโลโก้แล้ว
(ใน QEMU ยังเห็นจุดสามจุดช่วงสั้น ๆ จาก GDM ก่อน greeter)

### 2026-11-22 (สรุปผล build): โลโก้ TMOS ขึ้นแล้ว

เปลี่ยน installed Plymouth theme จาก `tmos-bgrt` (two-step) เป็น **script theme
`tmos`** พร้อมติดตั้ง `script.so` และ `tmos.script` เข้า initramfs และเพิ่ม
`plymouth.ignore-serial-consoles` ใน kernel cmdline ทั้ง live/installed

ผลทดสอบ QEMU หลังติดตั้ง image ใหม่:
- ช่วง Plymouth แสดง **โลโก้ TMOS สีส้มกลางจอพื้นดำ** (ไม่มีจุดสามจุด)
- GDM ขึ้นตามปกติ, ช่องว่างระหว่าง Confirm/Password/ชื่อผู้ใช้โปร่งใสเห็น wallpaper
- จุดรหัสสีขาวกลางช่อง, ไม่มี caret
- Image: `tmos-1.0.0-x86_64.img`
  sha256 `6b3a5425c54dfe6e8b9d210d523b395eb110081c80456304a00dcdb809ee758a`
