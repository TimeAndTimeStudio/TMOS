# TMOS — GLX/Mesa/Steam: สรุปการแก้ (รอบ 17)

วันที่: 2026-11-15
สถานะ: **อัปเดตแล้ว (2026-11-15 รอบ 21)** — patch `libglvnd-glx` ถูกถอดออก และ
tmesa ถูก build ใหม่ให้มี **OpenGL/GLX** (`-Dglx=dri -Dplatforms=wayland,x11`)
image ล่าสุด: `20261115-180644-674790` (build success, verify ครบ)

- `libglvnd-glx` เป็น RPM ของ Fedora ต้นฉบับ → **`dnf update` ได้ตามปกติ**
- tmesa `Provides: mesa-libGL(x86-64)` + ship `libGLX_mesa.so.0` → dnf ไม่ต้องติดตั้ง
  mesa-libGL ของ Fedora (ซึ่งจะลาก mesa-dri-drivers ที่ exclude อยู่)

---

## 1) อาการที่เจอ (หลักฐานจาก install รอบ 16)

ขั้นตอนที่ 8 "Installing the GNOME profile" ล้มที่ `runtime/config/install/gnome.sh`
บรรทัด 139 (`run_dnf install ...`) โดย dnf resolve ไม่ผ่าน:

```
Problem 1: package xorg-x11-server-Xwayland-24.1.15-1.fc45.x86_64 requires libGL.so.1()(64bit),
           but none of the providers can be installed
  - package mesa-dri-drivers-26.2.6-1.fc45.x86_64 is filtered out by exclude filtering
Problem 2: package gstreamer1-plugins-base-1.28.9-1.fc45.x86_64 requires libGLX.so.0()(64bit), ...
```

สาเหตุราก (root cause):
- `libGL.so.1` / `libGLX.so.0` มาจากแพ็กเกจ **libglvnd-glx**
- แต่ `libglvnd-glx` ของ Fedora **hard-require `mesa-libGL >= 13.0.4`**
- `mesa-libGL` ทุก build ต้องพึ่ง `mesa-dri-drivers` ซึ่ง TMOS **exclude** (เพราะใช้ tmesa แทน)
- ⇒ dnf จึงติดตั้ง `libglvnd-glx` ไม่ได้ → ไม่มี `libGL/libGLX` → gtk4 / gstreamer / Xwayland / mutter พังทั้งสาย

## 2) สิ่งที่แก้ (โค้ดจริง)

### 2.1 Repack `libglvnd-glx` — `build/patch-libglvnd-glx.sh` (ใหม่)
- ดึง RPM ต้นฉบับทั้ง x86_64 + i686 จาก payload
- ถอด **เฉพาะ** `Requires: mesa-libGL ...` ออก แล้ว rebuild ด้วย rpmbuild
- **epoch 2** (ต้นฉบับ epoch 1) เพื่อให้ dnf เลือกตัวนี้เหนือสำเนา Fedora ที่ signed ไว้
- คงทุกอย่างเหมือนเดิม: dependency อื่น, provides, file list, payload bytes (ตรวจด้วย `diff -r`)
- วางผลลัพธ์ + `.sha256` ลง `$STAGE/repo/packages` (repo `[tmos-local]` gpgcheck=0 เพราะ host ไม่มี RPM signing key)

หลักฐาน:
```
$ rpm -qp --qf 'EPOCH=%{EPOCH} ARCH=%{ARCH} PAYLOAD=%{PAYLOADFORMAT}/%{PAYLOADCOMPRESSOR}\n' <patched>
EPOCH=2 ARCH=x86_64 PAYLOAD=cpio/zstd
$ rpm -qp --requires <patched> | grep -c '^mesa-libGL'
0
```

### 2.2 ต่อสายเข้า build — `build/build-usb.sh`
เรียก `patch-libglvnd-glx.sh "$FEDORA_PAYLOAD/rpms" "$STAGE/repo/packages"`
**ก่อน** `createrepo_c "$STAGE/repo/packages"` เพื่อให้ index มี RPM ที่ patch แล้ว

### 2.3 ล็อกไม่ให้ dnf อัปเดตทับ — `runtime/config/install/gnome.sh`
หลัง transaction ทั้งหมดของ GNOME สำเร็จ (หลังบรรทัดตรวจ `glib2-devel`) จึงเติม `,libglvnd-glx*`
ลง `excludepkgs` ใน `/etc/dnf/dnf.conf` ของระบบที่ติดตั้ง
⇒ `dnf update` ภายหลังจะไม่ดึงตัว Fedora (ที่ require mesa-libGL) กลับมา

### 2.4 บล็อกเกอร์เพิ่มเติมที่เจอตอนทดสอบขั้นตอนที่ 140 (`group install gnome-desktop`)
รอบ 16 ไม่เคยไปถึงบรรทัดนี้ จึงเพิ่งค้นพบและแก้ไปด้วย:

| ปัญหา | หลักฐาน | วิธีแก้ |
|---|---|---|
| group member `mesa-libEGL` (default) ต้องใช้ `mesa-dri-drivers` ที่ exclude | `cannot install the best candidate ... mesa-dri-drivers filtered out` | เพิ่ม `mesa-libEGL*` ใน `dnf_excludes` (tmesa provide capability นี้อยู่แล้ว) |
| `NetworkManager-ssh-gnome` → `NetworkManager-ssh` → `openssh-clients` (excluded by policy) | `package openssh-clients is filtered out by exclude filtering` | เพิ่ม `NetworkManager-ssh*` ใน `dnf_excludes` |
| payload ขาด `flatpak-selinux`, `swtpm-selinux`, `passt-selinux`, `container-selinux`, `iptables-nft` + deps (13 packages) | `requires (flatpak-selinux ... if selinux-policy-targeted), but none of the providers can be installed` | เพิ่มเป็น root ใน `config/packages/gnome-profile.txt` (dnf download ไม่ expand rich-dep `(X if Y)`) |

ผลทดสอบ resolve แบบ offline ครบชุด (จำลอง pre-state จริง: base 325 + L139 283 = 608 packages):
```
Installing:       417 packages
Operation aborted by the user.     # = --assumeno ตอบ no หลัง resolve สำเร็จ
```

## 3) Mesa Intel แก้ GL อย่างไร

GL stack ของ TMOS ถูกแยกเป็น 2 ชั้น:

1. **ตัวส่งคำสั่ง (GLX/EGL client)** = `libglvnd` / `libglvnd-glx`
   - ให้ไฟล์ `libGL.so.1`, `libGLX.so.0`, `libEGL.so.1` และ dispatch ไปยัง vendor driver
2. **ตัวขับจริง (driver)** = `tmos-intel-mesa` (หรือ `tmos-amd-mesa`)
   - เป็น Mesa build แบบ **DRM-only**: `-Dgallium-drivers=iris -Dvulkan-drivers=intel`
     (เฉพาะ Intel N100 / Alder Lake-N; ตัด crocus และ intel_hasvk ออกแล้ว)
   - ให้ `libgallium-*.so`, `iris_dri.so`, `libEGL_mesa.so.0`, `libgbm.so.1`, `dri_gbm.so`
   - provide capability แทนแพ็กเกจ Mesa ของ Fedora:
     ```
     mesa-dri-drivers(x86-64) = 26.3.0-1.fc45
     mesa-libEGL(x86-64)      = 26.3.0-1.fc45
     mesa-libgbm(x86-64)      = 26.3.0-1.fc45
     libEGL_mesa.so.0()(64bit), libgbm.so.1()(64bit)
     ```

**สถานะปัจจุบัน (รอบ 21):** tmesa ถูก build ด้วย `-Dplatforms=wayland,x11 -Dglx=dri`
และ `Provides: mesa-libGL(x86-64)` แล้ว จึงมี OpenGL (GLX) จริง:
```
/usr/lib64/libGLX_mesa.so.0          (GLX vendor)
Provides: mesa-libGL(x86-64) = 26.3.0-1.fc45
```
แอป X11/XWayland/เกม 64-bit ที่ใช้ OpenGL ผ่าน glvnd จะได้ OpenGL จาก tmesa ตัวนี้
(เพิ่ม 32-bit แล้วในรอบ 24: ใช้ Fedora Mesa i686 คู่กับ libglvnd i686)

> หมายเหตุ: tmesa ไม่ได้ ship `libGL.so.1` เอง (ปล่อยให้ glvnd เป็นเจ้าของ) จึงไม่ชนไฟล์กัน

## 3.1) ผลทดสอบจริง (demo รอบ 21)

- ติดตั้ง GNOME ถึง 84% → **ชุดแพ็กเกจ GNOME + OpenGL ผ่าน dnf แล้ว**
- ล้มที่ Steam checksum (ชื่อไฟล์ sidecar ไม่ตรงกับชื่อที่ติดตั้ง) → แก้แล้วในรอบ 22

## 4) Steam ใช้ได้ไหม

**ติดตั้งและเปิดตัว launcher ได้** — `gnome.sh` ติดตั้งจาก archive ที่ build pin ไว้:
- ตรวจ sha256 ของ `tmos-steam-launcher.tar.gz` ก่อนแตกไฟล์
- ติดตั้ง `/usr/bin/steam` (bin_steam.sh), `/usr/lib/steam/bootstraplinux_ubuntu12_32.tar.xz`
- สร้าง desktop entry + icons ใน hicolor
- มี `glibc.i686`, `libdrm.i686`, `libnsl.i686` ในชุด GNOME สำหรับ client 32-bit

**ข้อจำกัดที่ต้องรู้ (ตรวจจาก archive จริง):**
- archive ที่ build pin ไว้มีแต่ `bin_steam.sh` + `bootstraplinux_ubuntu12_32.tar.xz`
  (bootstrap ของ steam-runtime) — ไม่มี `libGL/libEGL` ฝังมา
  ตรวจแล้ว: `tar -tJf ... | grep -i 'libGL'` ไม่พบไฟล์ใด ๆ
- tmesa เป็น x86_64 เท่านั้น แต่รอบ 24 เพิ่ม **Fedora Mesa i686** (GLX/EGL/GBM/DRI)
  + libglvnd i686 + vulkan i686 เข้า GNOME profile ⇒ host มี 32-bit GL แล้ว
- 32-bit base libs: `glibc.i686`, `libdrm.i686`, `libnsl.i686` + ชุด GL ข้างต้น
- runtime image จริง (soldier/sniper) จะถูกดาวน์โหลดตอนเปิด Steam ครั้งแรก
  ซึ่งมี Mesa 32-bit ของ Valve เอง — ถ้าไม่มีเน็ต ครั้งแรกอาจเปิดไม่ครบ

สรุปสั้น: **Steam ติดตั้งและเปิด launcher ได้** (มี desktop entry + icons + ตรวจ sha256),
แต่ **ยังไม่ได้ทดสอบเล่นเกมจริง** และเกม 32-bit จะไม่ได้ใช้ GPU ผ่าน tmesa ของ host
เพราะไม่มี 32-bit GL driver — ถ้าต้องการเต็มประสิทธิภาพต้องเพิ่ม mesa i686 เข้า payload
(เป็นการเปลี่ยนนโยบาย media) หรือพึ่ง runtime/software rendering ของ Valve

## 5) ไฟล์ที่แก้

| ไฟล์ | การเปลี่ยนแปลง |
|---|---|
| `build/patch-libglvnd-glx.sh` | ใหม่ — repack RPM + ตรวจทุกอย่าง |
| `build/build-usb.sh` | เรียก patch script ก่อน createrepo ของ `repo/packages` |
| `runtime/config/install/gnome.sh` | เพิ่ม `mesa-libEGL*`, `NetworkManager-ssh*` ใน excludes + lock `libglvnd-glx*` |
| `config/packages/gnome-profile.txt` | เพิ่ม 5 roots ของ SELinux subpackages |
| `build/verify-usb.sh` | ตรวจ RPM ที่ patch (epoch 2, ไม่มี mesa-libGL), อัปเดต assertion, progress 63→64 และแก้บั๊ก SIGPIPE (`rpm -qlp \| grep -q` + `pipefail` = exit 141) |
| `tests/test-libglvnd-glx.cjs` | ใหม่ — regression 6 tests |
| `tests/test-mesa-scripts.cjs` | อัปเดต assertion ตามค่าจริง |

## 6) หลักฐานการทดสอบ

```
$ node --test tests/*.cjs
# tests 114
# pass 114
# fail 0
```

ทดสอบ dnf resolve แบบจำลอง (ไม่แตะระบบจริง):
- Test A (ก่อนแก้): reproduce bug เดิมสำเร็จ (libGL/libGLX ติด mesa-dri-drivers)
- Test B (หลัง patch): resolve ผ่าน 533 packages
- Test F5 (faithful pre-state + fix ครบ): resolve ผ่าน 417 packages

## 7) ผล build รอบ 18 (ยืนยันแล้ว)

- build id: `20261115-141038-208627`
- manifest: `"status": "success"`
- image: `TMOS-data/output/TMOS/usb/tmos-1.0.0-x86_64.img` (3,115,319,296 bytes, 15 พ.ย. 14:53)
- verify-usb ผ่านครบทุกเฟส:
  ```
  verify-image      3/3
  verify-boot      18/18
  verify-initrd     8/8
  verify-media     77/77
  verify-packages  64/64   <- รวม check RPM ที่ patch
  verify-installer 28/28
  verify-apps      24/24
  verify-live      31/31
  verify-checksum   3/3
  ```
- ตรวจจาก image จริง (host-side):
  ```
  repo/packages/libglvnd-glx-1.7.0-10.fc45.x86_64.rpm (+ i686 + .sha256)
  epoch=2 payload=cpio/zstd ; mesa-libGL requires = 0
  repo/fedora-rpms/flatpak-selinux-...noarch.rpm
  repo/fedora-rpms/swtpm-selinux-...noarch.rpm
  repo/fedora-rpms/passt-selinux-...noarch.rpm
  repo/fedora-rpms/container-selinux-...noarch.rpm
  repo/fedora-rpms/iptables-nft-...x86_64.rpm
  ```
- `node --test tests/*.cjs` → 114/114 pass
- รัน `verify-usb` ซ้ำบน host กับ image จริง (อิสระจาก guest) → `EXIT=0`
  (เจอ+แก้บั๊กแฝง: `rpm -qlp | grep -q` โดน SIGPIPE 141 เพราะไฟล์ `tmos-rusticl.icd`
  อยู่ต้นรายการ + `set -o pipefail`; เปลี่ยนเป็นเก็บ file list แล้ว grep จากตัวแปร)

## 8) ขั้นต่อไป (demo)

1. ติดตั้ง GNOME 16/16 ใน QEMU จาก image ใหม่
2. boot เครื่องจริง (AMD) ยืนยัน plymouth → console handoff

---

## 9) สรุปสถานะล่าสุด (หลังถอด patch + เพิ่ม GLX)

| องค์ประกอบ | ผู้ให้ | 64-bit | 32-bit | สถานะ |
|---|---|---|---|---|
| GLX dispatch (`libGL.so.1`, `libGLX.so.0`) | `libglvnd-glx` (Fedora, **ไม่ดัดแปลง**) | ✅ | ✅ (i686) | dnf update ได้ปกติ |
| GLX vendor (`libGLX_mesa.so.0`) | 64-bit: tmesa (`-Dglx=dri`); 32-bit: Fedora mesa i686 | ✅ | ✅ | 32-bit มาจาก Fedora mesa |
| EGL (`libEGL_mesa.so.0`) | tmesa (`-Degl=enabled`) | ✅ | ❌ | ทำงานมาก่อนแล้ว (GNOME ใช้ตัวนี้) |
| GLES1/2 | tmesa | ✅ | ❌ | - |
| Vulkan (`libvulkan_intel/radeon`) | tmesa | ✅ | ❌ | มีใน image |
| `mesa-libGL` ของ Fedora | **ไม่ติดตั้ง** (exclude) | - | - | dnf พอใจเพราะ tmesa `Provides: mesa-libGL` |

| เปลี่ยนจาก "ก่อนย้อน" | ก่อนย้อน | ตอนนี้ |
|---|---|---|
| วิธีแก้ dependency | patch RPM `libglvnd-glx` (epoch 2) | tmesa `Provides: mesa-libGL` + build GLX |
| OpenGL จริง | ไม่มี (`-Dglx=disabled`) | **มี** (GLX 64-bit) |
| dnf update ของ libglvnd-glx | ถูก lock | อัปเดตได้ (ต้นฉบับ) |

| เกม | สถาปัตยกรรม/API | คาดว่า |
|---|---|---|
| Factorio / Stardew / Terraria / Core Keeper | native x86_64 + OpenGL (GLX) | น่าจะได้บน HW จริง (ยังไม่ทดสอบ) |
| เกม 32-bit ใด ๆ | i686 GL | **ได้** (รอบ 24: ติดตั้ง mesa/libglvnd i686) |
| Naraka: Bladepoint | Proton + anti-cheat | ไม่ได้ |

หมายเหตุ: ใน QEMU (virtio-vga) GNOME เริ่มภาพไม่ได้เพราะ tmesa ไม่มี virgl/llvmpipe
(ตั้งใจ DRM-only) — ต้องทดสอบ GL บนฮาร์ดแวร์จริง Intel/AMD
