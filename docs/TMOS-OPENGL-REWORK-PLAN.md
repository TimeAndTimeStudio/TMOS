# แผนงาน: ถอด patch libglvnd-glx + เพิ่ม OpenGL (GLX) ให้ TMOS

สถานะ: **เสร็จระดับ build** — tmesa มี GLX/OpenGL แล้ว, build รอบ 21 SUCCESS,
verify ผ่าน, ตรวจ RPM + dnf resolve ผ่าน (เหลือ runtime demo: glxinfo/เกม)
วันที่: 2026-11-15

---

## 0) สรุปการตัดสินใจล่าสุด

1. **ถอด `patch-libglvnd-glx` ออกทั้งหมดแล้ว** (โค้ดในเครื่องนี้เรียบร้อย)
   - ลบ `build/patch-libglvnd-glx.sh`
   - ลบการเรียกใน `build/build-usb.sh`
   - ลบ lock `libglvnd-glx*` ใน `gnome.sh`
   - ลบ `mesa-libEGL*` ออกจาก exclude list ใน `gnome.sh`
   - ลบ check ของ RPM patch ใน `verify-usb.sh` + คืน progress เป็น 63
   - ลบ `tests/test-libglvnd-glx.cjs` + คืน assertion ใน `tests/test-mesa-scripts.cjs`
   - ผล: `node --test tests/*.cjs` → **108/108 pass**
2. **ให้ GNOME กลับไปเช็ค/ใช้ OpenGL แบบเดิม** (ไม่ hack dependency)
   ⇒ ตอนนี้ `libglvnd-glx` ของ Fedora บังคับ `mesa-libGL` ตามปกติ
   ⇒ ถ้าไม่ทำอะไรต่อ GNOME profile จะ resolve ไม่ผ่านอีก (เหมือนก่อนแก้)
3. เป้าหมายต่อไป: ให้ OpenGL มาจาก **tmesa เอง** (GLX) ไม่ใช่จาก patch RPM

---

## 1) สถานะของงานรอบก่อน (หลังถอด patch)

| # | สิ่งที่เคยทำ | สถานะปัจจุบัน |
|---|---|---|
| 1 | `build/patch-libglvnd-glx.sh` + ต่อ build-usb | **ถอดออกแล้ว** |
| 2 | lock `libglvnd-glx*` ใน gnome.sh | **ถอดออกแล้ว** |
| 3 | exclude `mesa-libEGL*` | **ถอดออกแล้ว** (กลับไปใช้ mesa ของ Fedora ตามปกติ) |
| 4 | exclude `NetworkManager-ssh*` | **เก็บไว้** (นโยบาย no-openssh; ไม่เกี่ยวกับ GL) |
| 5 | payload roots 5 ตัว (SELinux subpackages) | **เก็บไว้** (จำเป็นต่อ offline group install) |
| 6 | verify-usb: แก้ SIGPIPE (`rpm -qlp \| grep -q`) | **เก็บไว้** (bug จริง) |
| 7 | image รอบ 18 | **baseline เก่า** (มี patch อยู่) — ใช้ไม่ได้กับโค้ดปัจจุบัน |
| 8 | เอกสาร `TMOS-GL-STEAM-NOTES.md` | **ต้องแก้** เพราะสรุปว่า GL ใช้ได้ (คลาดเคลื่อน) |

> repo ไม่มี git → ก่อนแก้ไฟล์ในเฟส 1 ให้ backup เป็น `<file>.bak-20261115`

---

## 2) ข้อเท็จจริงที่ยืนยันแล้ว (ทำไมต้องแก้ที่ Mesa)

```
build-intel-mesa.sh / build-amd-mesa.sh:
  -Dplatforms=wayland -Dglx=disabled -Degl=enabled -Dglvnd=enabled -Dgbm=enabled

mesa-build-manifest.json:
  "wayland":true, "x11":false, "glx":false

tmos-intel-mesa / tmos-amd-mesa:
  provide: mesa-dri-drivers, mesa-filesystem, mesa-libEGL, mesa-libgbm, mesa-vulkan-drivers
  ไม่มี: libGLX_mesa.so.0  (มีเฉพาะใน mesa-libGL ของ Fedora ซึ่งถูก exclude)

libglvnd-glx (Fedora, ไม่ patch แล้ว):
  Requires: mesa-libGL(x86-64) >= 13.0.4-1
```

⇒ ทางออกที่ถูกต้องคือ **ให้ tmesa ประกาศ Provide `mesa-libGL` และ ship `libGLX_mesa.so.0`**
แทนการ patch RPM ของ Fedora (ไม่แตะ metadata ใคร, ไม่ต้อง epoch bump, ไม่ต้อง lock)

---

## 3) สถาปัตยกรรมเป้าหมาย

```
แอป X11/XWayland/เกม
   │
   ▼
libGL.so.1 / libGLX.so.0        ← libglvnd-glx (Fedora, ไม่ดัดแปลง)
   │ โหลด vendor
   ▼
libGLX_mesa.so.0                ← tmesa (ใหม่: build ด้วย -Dglx=dri)
   │
   ▼
libgallium-*.so (iris/crocus/radeonsi)   ← มีอยู่แล้วใน tmesa
   │
   ▼
GPU (i915/xe/amdgpu)

Wayland/EGL : libEGL.so.1 → libEGL_mesa.so.0 → libgallium   (มีแล้ว)
Vulkan      : libvulkan.so.1 → libvulkan_intel/radeon       (มีแล้ว)
```

การ resolve ของ dnf จะผ่านเพราะ:
- `libglvnd-glx` ต้องการ `mesa-libGL(x86-64) >= 13.0.4` → **tmesa Provide ให้**
- ไม่มีแพ็กเกจ `mesa-libGL` ของ Fedora ถูกติดตั้ง (ยัง exclude ตามนโยบาย DRM-only)

---

## 4) การเปลี่ยนแปลงโค้ด (เฟส 1)

### 4.1 `build/build-intel-mesa.sh`
```diff
-  -Dplatforms=wayland -Dglx=disabled -Degl=enabled -Dglvnd=enabled -Dgbm=enabled
+  -Dplatforms=wayland,x11 -Dglx=dri -Degl=enabled -Dglvnd=enabled -Dgbm=enabled
   -Dgles1=enabled -Dgles2=enabled -Dshared-glapi=enabled
   -Dgallium-drivers=iris,crocus -Dvulkan-drivers=intel,intel_hasvk
```
manifest ท้ายสคริปต์: `"x11":true, "glx":"dri"`

### 4.2 `build/build-amd-mesa.sh`
```diff
-  -Dplatforms=wayland -Dglx=disabled ...
+  -Dplatforms=wayland,x11 -Dglx=dri ...
```
manifest: `"x11":true, "glx":"dri"`

### 4.3 `build/build-intel-mesa-rpm.sh` / `build/build-amd-mesa-rpm.sh`
เพิ่ม Provide (ต่อจากบรรทัด `Provides: mesa-libEGL...`)
```spec
Provides: mesa-libGL%{?_isa} = %{version}-%{release}
```
(ทำให้ `libglvnd-glx` ของ Fedora พอใจ โดยไม่ต้องติดตั้ง mesa-libGL จริง)

### 4.4 ไม่ต้องแก้
- `build/install-dep-mesa.sh` — มี X11 dev deps ครบ (`libX11-devel libXext-devel
  libXfixes-devel libXrandr-devel libXxf86vm-devel libxcb-devel libxshmfence-devel`)

### 4.5 payload roots ที่เพิ่มจริง (`config/packages/gnome-profile.txt`)
```
libX11-xcb
libXxf86vm
libxcb        # Fedora 45 รวม soname libxcb-{glx,dri3,present,shm,xfixes} ไว้ใน libxcb เดียว
```
(เดิมเขียนแยกเป็น libxcb-glx/dri3/... ซึ่งไม่มีแพ็กเกจชื่อนี้ใน Fedora 45)
- exclude list อื่น ๆ / payload roots / SIGPIPE fix — คงเดิม

---

## 5) แผนตรวจสอบ (หลักฐานทุกข้อ)

### 5.1 RPM
- `rpm -qlp tmos-{intel,amd}-mesa | grep libGLX_mesa.so.0` → ต้องเจอ
- `rpm -qp --provides ... | grep 'mesa-libGL(x86-64)'` → ต้องเจอเวอร์ชัน ≥ 13.0.4
- ต้อง **ไม่มี** `patch-libglvnd-glx` / RPM epoch 2 ใน media

### 5.2 dnf resolve (จำลอง offline)
- L139 (gnome.sh) resolve ผ่านโดยไม่ต้องมี patch (เพราะ tmesa Provide mesa-libGL)
- L140 group install ผ่าน (มี `NetworkManager-ssh*` exclude + payload roots เดิม)

### 5.3 verify-usb / tests
- เพิ่ม check: tmesa RPM มี `libGLX_mesa.so.0` + Provide `mesa-libGL`
- เพิ่ม check: media ไม่มี `libglvnd-glx` epoch 2
- คืน `VERIFY_PROGRESS_TOTAL[packages]` เป็น 63 + จำนวน check ใหม่
- tests: assert flags `-Dglx=dri`, `platforms=wayland,x11`, `Provides: mesa-libGL`

### 5.4 Runtime (QEMU)
1. `glxinfo -B` → renderer = Mesa Intel/AMD (ไม่ใช่ llvmpipe)
2. `eglinfo` / `vulkaninfo --summary` → ปกติ
3. `glxgears` ใต้ XWayland → มี FPS
4. เปิด Steam (`-cef-disable-gpu` สำหรับ client 32-bit) แล้วทดสอบเกม 64-bit

### 5.5 เกม (acceptance)
- Factorio / Stardew / Terraria / Core Keeper → เข้าเกมได้ มีภาพ
- Naraka → คาดว่าไม่ผ่าน (anti-cheat) — บันทึกเป็นข้อจำกัด

---

## 6) เฟสงาน + เวลา

| เฟส | งาน | เวลา |
|---|---|---|
| 0 | backup ไฟล์ + ยืนยันสถานะหลังถอด patch (108/108) | 10 นาที |
| 1 | แก้ flags + manifest + Provides (intel/amd) | 30 นาที |
| 2 | เพิ่ม verify/tests | 30 นาที |
| 3 | build (รอบ 21) | ~45 นาที |
| 4 | ตรวจ RPM/ไฟล์ใน image (host-side) | 15 นาที |
| 5 | QEMU: glxinfo/eglinfo/vulkaninfo/glxgears | 30 นาที |
| 6 | ทดสอบเกม 4 ตัว + Steam | 1–2 ชม. |
| 7 | แก้เอกสาร + สรุปผล | 20 นาที |

---

## 7) ความเสี่ยง + ทางถอย

| ความเสี่ยง | ผล | ทางถอย |
|---|---|---|
| Mesa build ด้วย x11 ล้ม (dep/เวอร์ชัน) | build fail ขั้น mesa | คืน flags จาก `.bak` แล้ว build ซ้ำ |
| `libGLX_mesa.so.0` โหลด vendor ไม่ขึ้น | glxinfo ยัง software | ตรวจ `LIBGLX_VENDOR_LIBRARY_NAME=mesa`, `ldd`, path `/usr/lib64/libGLX_mesa.so.0` |
| Provide `mesa-libGL` ทำให้แพ็กเกจอื่นเข้าใจผิดว่าเป็น mesa-libGL จริง | อาจมีแพ็กเกจคาดไฟล์ของ mesa-libGL | tmesa ship `libGLX_mesa.so.0` แล้ว; ถ้ามีไฟล์อื่นที่ขาด ให้เพิ่มเข้า tmesa |
| ยังไม่มี OpenGL 32-bit (i686) | เกม 32-bit เล่นไม่ได้ | เฟส 8 (optional) — cross-build mesa i686 |
| เอกสารเดิมยังบอกว่า GL ใช้ได้ | เข้าใจผิด | แก้ `TMOS-GL-STEAM-NOTES.md` ในเฟส 7 |

### rollback รายไฟล์ (ถ้าต้องถอย)
1. `cp -a build/build-intel-mesa.sh.bak-20261115 build/build-intel-mesa.sh`
2. `cp -a build/build-amd-mesa.sh.bak-20261115 build/build-amd-mesa.sh`
3. คืน `build/build-*-mesa-rpm.sh`, `build/verify-usb.sh`, `tests/test-mesa-scripts.cjs` จาก `.bak`
4. build ใหม่ 1 รอบเพื่อยืนยันสภาพเดิม

---

## 7.1) ผลที่ได้ (รอบ 21, id `20261115-180644-674790`)

```
manifest: success | image: 3,115,319,296 bytes (18:47)
verify: image 3/3, boot 18/18, initrd 8/8, media 77/77,
        packages 63/63, installer 28/28, apps 24/24, live 31/31, checksum 3/3
tmos-intel-mesa / tmos-amd-mesa:
  /usr/lib64/libGLX_mesa.so.0 (+ .so, .so.0.0.0)          <- OpenGL (GLX)
  Provides: mesa-libGL(x86-64) = 26.3.0-1.fc45
payload: libXxf86vm-1.1.6, libX11-xcb-1.8.13, libxcb-1.17.0
repo/packages: ไม่มี libglvnd-glx ที่ดัดแปลง (0 ไฟล์)
fedora-rpms: libglvnd-glx-1.7.0-10.fc45.{x86_64,i686} (ต้นฉบับ, อัปเดตผ่าน dnf ได้)
```

ทดสอบ dnf (installroot จำลอง):
- มี tmesa: `dnf install libglvnd-glx` → 23 packages, **ไม่มี mesa-libGL/mesa-dri-drivers**
- ไม่มี tmesa: dnf ต้องติดตั้ง `mesa-libGL + mesa-dri-drivers` (คืออาการเดิมที่ถูก exclude)

## 7.2) ผล demo ติดตั้ง QEMU (รอบ 21)

- ติดตั้งถึงขั้น **GNOME profile 84%** — แปลว่า dnf ติดตั้งชุด GNOME (L139/L140)
  **ผ่านแล้ว** ด้วย tmesa ที่ Provide `mesa-libGL` + GLX
- ล้มที่ขั้นตอน Steam ภายใน gnome.sh (line 349) ด้วยเหตุ:
  ```
  sha256sum: steam-launcher.tar.gz: No such file or directory
  ```
  สาเหตุ: ไฟล์ checksum sidecar อ้างชื่อดั้งเดิม `steam-launcher.tar.gz`
  แต่ติดตั้งเข้า target เป็น `tmos-steam-launcher.tar.gz` → `sha256sum --check` หาไม่เจอ
- **แก้แล้ว:** gnome.sh เปลี่ยนเป็นอ่าน hash จาก sidecar แล้วเทียบกับ
  `sha256sum /var/tmp/tmos-steam-launcher.tar.gz` ตรง ๆ (ไม่ผูกกับชื่อไฟล์)
  + อัปเดต test → 108/108 pass
- ต้อง build ใหม่ (รอบ 22) เพื่อฝัง gnome.sh ที่แก้แล้วลง media

## 7.3) บั๊กแฝงที่ demo เปิดออกมา (แก้แล้ว)

| # | อาการ | สาเหตุ | ไฟล์ที่แก้ |
|---|---|---|---|
| 1 | GNOME ล้ม 84% `sha256sum: steam-launcher.tar.gz: No such file` | sidecar อ้างชื่อดั้งเดิม แต่ติดตั้งเป็น `tmos-...` | `runtime/config/install/gnome.sh` (เทียบ hash ตรง ๆ) |
| 2 | GNOME ล้ม 88% `tmos-configure-noto-fonts` exit 1 | `glib-compile-schemas --strict` ล้มเพราะ override มีคีย์ `fallback-logo` ที่ schema GDM 51 ไม่มีแล้ว | `runtime/config/gnome/usr/share/glib-2.0/schemas/zz_tmos-login-screen.gschema.override` (ลบคีย์) |

หลักฐาน schema (gdm-51.1.1): `org.gnome.login-screen` มี `logo` แต่ไม่มี `fallback-logo`

## 7.4) ผล demo ติดตั้ง (image รอบ 23)

- ติดตั้งสำเร็จ **17/17 (100%)** — "Installation complete. Remove USB, then press Enter to reboot"
- ทุกขั้น DONE: base, plymouth, user, graphics/media, GNOME profile, SSH checks,
  firmware, Wi-Fi policy, system config, first-boot, boot target, initramfs/UEFI
- บูตจากดิสก์ใน QEMU: จอดำ → **คาดว่าเป็นข้อจำกัดของ VM ไม่ใช่ตัวติดตั้ง**
  เพราะ tmesa เป็น DRM-only (iris/crocus/radeonsi) และตั้งใจไม่ ship
  llvmpipe/swrast/virgl → QEMU `virtio-vga` ไม่มี driver ให้ใช้
  (GNOME/GDM จึงเริ่มกราฟิกไม่ได้; ตัวติดตั้งเป็น TUI จึงทำงานได้ปกติ)
- **ยังต้องทดสอบ glxinfo บนฮาร์ดแวร์จริง Intel/AMD** (หรือเพิ่ม llvmpipe เฉพาะเพื่อทดสอบใน VM)

## 7.5) เพิ่ม 32-bit GL/Vulkan ให้ Steam (รอบ 24) — **ถูกย้อนกลับแล้ว (2026-11-16)**

- เปลี่ยน exclude ของ mesa เป็น **ระบุ arch x86_64** เพื่อให้ติดตั้ง i686 ได้:
  `mesa-dri-drivers*.x86_64`, `mesa-vulkan-drivers*.x86_64`, `mesa-va-drivers*.x86_64`,
  `mesa-vdpau-drivers*.x86_64`, `mesa-libEGL*.x86_64`
  (dnf5 รองรับ arch-qualified exclude — ทดสอบแล้ว)
- `gnome.sh` ติดตั้งชุด 32-bit ชัดเจน (เพราะ dnf5 ไม่เลือก i686 เป็น dependency
  อัตโนมัติ — "inferior architecture"):
  `libglvnd{,-glx,-egl}.i686`, `mesa-libGL/libEGL/libgbm/dri-drivers.i686`,
  `vulkan-loader.i686`, `mesa-vulkan-drivers.i686`, X11/libxcb i686, glibc/libgcc/libstdc++ i686
- เพิ่ม roots เดียวกันใน `config/packages/gnome-profile.txt` เพื่อให้ payload มีครบ
- `verify-usb` ตรวจว่า gnome.sh มีชุด i686 + excludes เป็น x86_64
- ผลทดสอบ dnf (root จำลอง + tmesa ติดตั้งแล้ว): resolve ผ่าน **74 packages**

ผลที่คาด: Steam client (32-bit) ได้ GL จริง (ไม่ต้อง `-cef-disable-gpu`) และเกม 32-bit
ใช้ Fedora Mesa i686 (llvmpipe/radeonsi/iris) ได้


### 7.5.1 ทำไม 32-bit ไม่ทำงานแต่แรก (root causes — เก็บไว้เป็นองค์ความรู้)

> หมายเหตุ: การเปลี่ยนแปลงทั้งหมดในหัวข้อ 7.5 ถูกย้อนกลับตามคำสั่งผู้ใช้
> (โค้ดกลับไปétatเดียวกับรอบ 23: GLX 64-bit เท่านั้น)

| # | สาเหตุ | ผล | วิธีแก้ |
|---|---|---|---|
| 1 | tmesa ถูก build เป็น x86_64 เท่านั้น (`--libdir=lib64`, ไม่มี multilib) | ไม่มี GL/EGL/Vulkan 32-bit จาก tmesa | ใช้ Fedora Mesa i686 สำหรับฝั่ง 32-bit |
| 2 | exclude เดิมเป็นชื่อล้วน (`mesa-libGL*`) ไม่ระบุ arch | บล็อก Fedora Mesa i686 ไปด้วย | เปลี่ยนเป็น `mesa-*.x86_64` (dnf5 รองรับ arch-qualified) |
| 3 | dnf5 ไม่เลือก i686 เป็น dependency อัตโนมัติ ("inferior architecture") | ติดตั้ง mesa i686 ไม่ได้แม้ไม่ถูก exclude | ระบุแพ็กเกจ i686 ทั้งชุดใน gnome.sh (22 ตัว) |
| 4 | ไฟล์ร่วมข้าม arch `drirc.d/*.conf` เนื้อหาต่างกัน (Mesa 26.3.0 vs 26.2.6) | RPM ฟ้อง file conflict ตอนติดตั้ง | tmesa ไม่ ship `share/drirc.d` (ให้ mesa i686 เป็นเจ้าของ) |
| 5 | payload ไม่มีแพ็กเกจ i686 บางตัว (mesa-vulkan-drivers.i686, libdisplay-info.i686 ฯลฯ) | ติดตั้ง offline ไม่ได้ | เพิ่ม roots ใน `config/packages/gnome-profile.txt` |
| 6 | เดิมมี i686 แค่ glibc/libdrm/libnsl/libgcc/libpciaccess | Steam client (32-bit) ไม่มี libGL/X11/vulkan | เพิ่มชุด GL/X11/Vulkan i686 |

ตรวจแล้ว: ไฟล์ที่ชื่อซ้ำกันเหลือ **0 ไฟล์ที่เนื้อหาต่าง** (เหลือเฉพาะไฟล์ที่เหมือนกันทุกไบต์ เช่น `50_mesa.json`)

## 8) นอกขอบเขต

- OpenGL 32-bit (i686) — ต้องตัดสินใจแยก (งานเพิ่มมาก)
- เกม anti-cheat (Naraka) — ไม่รองรับบน Linux/Proton

---

## 9) สรุปสถานะ & ขั้นต่อไป

เสร็จแล้ว:
- tmesa มี OpenGL/GLX (intel + amd) + `Provides: mesa-libGL`
- `libglvnd-glx` เป็น RPM ต้นฉบับ (dnf update ได้)
- build รอบ 23 SUCCESS + verify ครบ
- ติดตั้ง GNOME 17/17 สำเร็จใน QEMU
- แก้บั๊กแฝงที่ demo เปิดออกมา 2 ตัว (Steam checksum, GDM schema key)

ขั้นต่อไป:
1. ทดสอบบนฮาร์ดแวร์จริง Intel/AMD: `glxinfo -B`, `vulkaninfo`, `glxgears`
2. ทดสอบเกม 64-bit (Factorio/Stardew/Terraria/Core Keeper)
3. ถ้าต้องทดสอบใน QEMU: เพิ่ม llvmpipe/virgl เฉพาะ build ทดสอบ (นอกนโยบาย production)
4. (แยก) OpenGL 32-bit สำหรับเกม i686
