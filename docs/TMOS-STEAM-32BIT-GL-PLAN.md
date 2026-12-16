# แผน: ใส่ GL 32-bit ให้ Steam แบบเฉพาะ Steam (ไม่ติดตั้งทั้งระบบ)

สถานะ: **ลงมือแล้ว — bundle + integration เสร็จ; รอ build image + ทดสอบ HW จริง**
(อัปเดต 2026-11-16)

> **ตัดสินใจแล้ว (2026-11-16):**
> - เอา **GL only** (ไม่เอา Vulkan 32-bit)
> - เป้าหมาย: **แค่ให้ Steam client เปิดได้** (ไม่ต้องรองรับเกม 32-bit)
> - prune driver: เก็บเฉพาะ **radeonsi (RX 6600) และ iris (N100)**
>   ตัด crocus (i5 gen3), llvmpipe/swrast/vmwgfx/virtio และ driver VM อื่น ๆ
>   ออก — i5 gen 3 ใช้ profile server ที่ไม่ลง graphics stack (2026-11-19)
วันที่: 2026-11-16

---

## 1) เป้าหมาย + ข้อจำกัด

**เป้าหมาย**
- ให้ Steam client (32-bit) และเกม 32-bit ที่รันผ่าน Steam มี GL/EGL 32-bit ใช้
- **ไม่ติดตั้ง mesa/libglvnd i686 ทั้งระบบ** (ไม่แตะ dnf, ไม่ชนไฟล์ `drirc.d`, ไม่ต้อง arch-qualified excludes)
- เฉพาะ process ที่เกิดจาก Steam เท่านั้นที่เห็น GL 32-bit ชุดนี้

**สิ่งที่ห้าม/เลี่ยง**
- ❌ `dnf install mesa-*.i686` (จะชนไฟล์ arch-independent กับ tmesa + dnf5 inferior-arch)
- ❌ วางไฟล์ใน `/usr/lib` (system-wide)
- ❌ แก้ payload/excludes ระบบ (ยกเว้นไฟล์ bundle ใหม่)

---

## 2) ทางเลือกที่พิจารณา

| ทาง | ข้อดี | ข้อเสีย | สรุป |
|---|---|---|---|
| A. ติดตั้ง mesa i686 ทั้งระบบ | ง่าย | file conflict `drirc.d`, ต้อง arch-qualified excludes, ต้องแก้หลายไฟล์ | ❌ (เคยลองแล้ว/ย้อนกลับ) |
| B. **Bundle + wrapper (แผนนี้)** | เฉพาะ Steam, ไม่แตะระบบ, ถอดง่าย | ต้องดูแล env/ld path, ต้อง bundle LLVM (~30-60MB) | ✅ เลือก |
| C. cross-build tmesa i686 | สะอาดที่สุด | งานใหญ่ (mesa build รอบใหม่ + multilib deps) | เก็บเป็นอนาคต |

---

## 3) สถาปัตยกรรม

```
/usr/bin/steam  (wrapper ใหม่)
   │  export LD_LIBRARY_PATH=/opt/tmos/steam32-gl/lib
   │  export LIBGL_DRIVERS_PATH=/opt/tmos/steam32-gl/lib/dri
   │  export LIBGLX_VENDOR_LIBRARY_NAME=mesa
   │  export __EGL_VENDOR_LIBRARY_FILENAMES=/opt/tmos/steam32-gl/share/glvnd/egl_vendor.d/50_mesa_tmos32.json
   ▼
/usr/lib/steam/bin_steam.sh  (launcher เดิม)
   ▼
~/.steam/ubuntu12_32/steam-runtime/run.sh
   │  run.sh: host_library_paths = "$LD_LIBRARY_PATH:" + ldconfig paths
   │           แล้วค่อยต่อด้วย runtime libs
   ▼
libGL.so.1 → libGLX_mesa.so.0 → libgallium-26.2.6.so → dri/*.so → GPU
```

**ทำไม LD_LIBRARY_PATH ของเราชนะ runtime:** `run.sh` สร้าง
`host_library_paths="${LD_LIBRARY_PATH:+...}:$host_library_paths"` แล้วเอา host paths
ไปไว้ **หน้า** `$STEAM_RUNTIME/lib/i386-linux-gnu` (ตรวจจาก `run.sh` จริงแล้ว)

---

## 4) ไฟล์ใน bundle (แตกจาก RPM ไม่ติดตั้ง)

ที่มา: Fedora 45 i686 (payload มีอยู่แล้ว/ดึงเพิ่มได้)

| RPM (i686) | ไฟล์ที่เอา | หมายเหตุ |
|---|---|---|
| `libglvnd-glx` | `libGL.so.1*`, `libGLX.so.0*` | GLX dispatch |
| `libglvnd` | `libGLdispatch.so.0*` | |
| `libglvnd-egl` | `libEGL.so.1*` | EGL dispatch |
| `mesa-libGL` | `libGLX_mesa.so.0*` | GLX vendor |
| `mesa-libEGL` | `libEGL_mesa.so.0*` | EGL vendor |
| `mesa-libgbm` | `libgbm.so.1*` | |
| `mesa-dri-drivers` | `libgallium-26.2.6.so`, `libdril_dri.so`, `gbm/dri_gbm.so`, symlink `dri/{radeonsi,iris}_dri.so` | **prune**: ตัด symlink driver อื่นทั้งหมด (crocus/llvmpipe/swrast/vmwgfx/virtio/…) |
| `llvm-libs` | `libLLVM.so.23.1*` | mesa ต้องใช้ (~30-60MB) |
| `elfutils-libelf` | `libelf.so.1*` | mesa ต้องใช้ |
| ~~`vulkan-loader` / `mesa-vulkan-drivers`~~ | — | **ไม่เอา** (GL only ตามมติ) |

**สิ่งที่ bootstrap มีให้แล้ว (ไม่ต้อง bundle):** libX11, libX11-xcb, libXau, libXdamage,
libXdmcp, libXext, libXfixes, libXxf86vm, libxcb*, libstdc++, libgcc_s, libcurl,
libz, libexpat ฯลฯ (ตรวจจาก `bootstraplinux_ubuntu12_32.tar.xz` แล้ว)

**ระบบมีอยู่แล้ว (i686):** `glibc`, `libdrm`, `libnsl`, `libgcc`, `libpciaccess`

---

## 5) สิ่งที่ต้องสร้าง/แก้ (เมื่อได้รับสั่ง)

| ไฟล์ | การเปลี่ยนแปลง |
|---|---|
| `build/build-steam32-gl.sh` (ใหม่) | `dnf download --resolve --arch i686` ชุดข้างบน → แตก RPM → prune → ประกอบ `lib/`, `share/` → `tar.gz` + `.sha256` + manifest |
| `build/build-usb.sh` | เรียกสคริปต์ข้างบน แล้ว stage ไป `$STAGE/repo/install/steam32-gl.tar.gz` (+`.sha256`) |
| `runtime/config/install/gnome.sh` | ตรวจ sha256 → แตกไป `/opt/tmos/steam32-gl` → ย้าย launcher เดิมเป็น `/usr/lib/steam/bin_steam.sh` → ติดตั้ง wrapper `/usr/bin/steam` |
| `build/verify-usb.sh` | ตรวจ: bundle มี `libGL.so.1`, `libGLX_mesa.so.0`, `libgallium-*`, `dri/radeonsi_dri.so`; wrapper มี env ครบ; sha256 ตรง |
| `tests/test-mesa-scripts.cjs` (หรือไฟล์ใหม่) | assert ว่าไม่มีการติดตั้ง mesa i686 ใน dnf, wrapper ตั้ง env เฉพาะ Steam, bundle manifest ครบ |
| `TMOS-STEAM-32BIT-GL-PLAN.md` | อัปเดตผลหลังทำ |

**ไม่แตะ:** excludes ของ dnf, payload roots, tmesa, libglvnd-glx (ยังเป็น RPM ต้นฉบับ)

---

## 6) รายละเอียด wrapper (ร่าง)

```bash
#!/bin/bash
# /usr/bin/steam
bundle=/opt/tmos/steam32-gl
export LD_LIBRARY_PATH="$bundle/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export LIBGL_DRIVERS_PATH="$bundle/lib/dri"
export LIBGLX_VENDOR_LIBRARY_NAME=mesa
export __EGL_VENDOR_LIBRARY_FILENAMES="$bundle/share/glvnd/egl_vendor.d/50_mesa_tmos32.json"
exec /usr/lib/steam/bin_steam.sh "$@"
```

> ถ้าใช้ EGL ไม่ได้ ให้ถอยไปพึ่ง `/usr/share/glvnd/egl_vendor.d/50_mesa.json`
> ของ tmesa (มีอยู่แล้ว) เพราะ `library_path` เป็นชื่อเปล่า → `dlopen` จะเจอ lib 32-bit
> ของเราผ่าน `LD_LIBRARY_PATH`

---

## 7) แผนตรวจสอบ

### 7.1 ระดับ bundle (host)
```
tar -tzf steam32-gl.tar.gz | grep -E 'libGL.so.1|libGLX_mesa.so.0|libgallium|dri/radeonsi'
# ตรวจว่า DT_NEEDED ของทุก .so ใน bundle หาได้จาก bundle + bootstrap + i686 ที่มีในระบบ
for f in bundle/lib/*.so*; do ldd "$f"; done
```

### 7.2 ระดับ image (verify-usb)
- มี `repo/install/steam32-gl.tar.gz` + `.sha256`, sha ตรง
- `gnome.sh` มี env ครบ 4 ตัว + path `/opt/tmos/steam32-gl`
- ไม่มี `mesa-*.i686` ในรายการ dnf ของ gnome.sh

### 7.3 Runtime (เครื่องจริง Intel/AMD)
1. `LD_LIBRARY_PATH=/opt/tmos/steam32-gl/lib ldd /usr/lib/steam/steam-launcher/ubuntu12_32/steam` (หรือไฟล์ที่ติดตั้ง)
2. เปิด Steam → ต้องเห็น UI ปกติ (ไม่ต้อง `-cef-disable-gpu`)
3. `steam -console` ดู log ว่าโหลด `libGL.so.1` จาก bundle
4. ทดสอบเกม 32-bit native 1 ตัว + เกม 64-bit 1 ตัว

---

## 8) ความเสี่ยง + ทางถอย

| ความเสี่ยง | ผล | ทางถอย/บรรเทา |
|---|---|---|
| `libLLVM` ทำให้ bundle โต ~60-100MB | image ใหญ่ขึ้น | prune driver เหลือ radeonsi/iris + ตัด Vulkan ออกก่อน |
| pressure-vessel (Proton) sanitize env | เกม Proton 32-bit อาจยังไม่เห็น lib | ระบุชัดว่าเฟสแรกครอบเฉพาะ client + native 32-bit; Proton ต้องใช้ระบบหรือปรับ container |
| glvnd หา vendor ไม่เจอ | GLX ใช้ไม่ได้ | ตั้ง `LIBGLX_VENDOR_LIBRARY_NAME=mesa` + ตรวจ `ldd` |
| Mesa หา DRI ไม่เจอ | EGL/GL เปิดไม่ขึ้น | `LIBGL_DRIVERS_PATH` ชี้ `bundle/lib/dri` |
| Steam อัปเดตทับ launcher | wrapper หาย | wrapper อยู่ `/usr/bin/steam` (ไม่อยู่ในโฟลเดอร์ที่ Steam อัปเดต) |
| ไม่มี llvmpipe สำหรับทดสอบใน VM | ทดสอบ QEMU ไม่ได้ | ทดสอบบน HW จริง หรือเพิ่ม llvmpipe เข้า bundle เฉพาะทดสอบ |

**Rollback:** ลบ `/opt/tmos/steam32-gl`, คืน `/usr/bin/steam` เป็น launcher เดิม,
ลบไฟล์ bundle ออกจาก media (build ใหม่ 1 รอบ)

---

## 9) เฟสงาน

| เฟส | งาน | เวลา |
|---|---|---|
| 0 | ตัดสินใจ: เอา GL only หรือ GL+Vulkan | - |
| 1 | เขียน `build-steam32-gl.sh` + ทดสอบบน host (แตก RPM/ldd) | 40 นาที |
| 2 | ต่อ build-usb + gnome.sh (extract + wrapper) | 30 นาที |
| 3 | verify-usb + tests | 30 นาที |
| 4 | build image 1 รอบ | ~45 นาที |
| 5 | ตรวจ bundle ใน image + ทดสอบ Steam บน HW จริง | 30-60 นาที |

---

## 10) มติที่สรุปแล้ว

| ข้อ | มติ |
|---|---|
| ขอบเขต | **GL only**, เป้าหมาย = Steam client เปิดได้ |
| เกม 32-bit | ไม่ต้องรองรับ |
| Vulkan 32-bit | ไม่เอา |
| Driver ที่เก็บ | `radeonsi` (RX 6600), `iris` (N100) |
| Driver ที่ตัด | `llvmpipe`, `swrast`, `vmwgfx`, `virtio_gpu`, `zink`, `d3d12`, `asahi`, `r300`, … ทั้งหมด |

### ข้อจำกัดที่ต้องรับทราบ
- `libgallium-26.2.6.so` เป็น **megadriver (~59MB)** มีโค้ด driver ทุกตัวรวมอยู่
  → การ prune ทำได้แค่ตัด **symlink** `dri/*.so` (llvmpipe ฯลฯ) ไม่ได้ลดขนาดจริง
- ขนาด bundle โดยประมาณ: llvm-libs 36.5MB + libgallium 59MB + glvnd/mesa ~1MB
  → ~97MB (ก่อนบีบ) / ~35-45MB (tar.gz) — image โตขึ้นตามนี้
- ใน QEMU (virtio) จะไม่มี llvmpipe ให้ใช้ → **ทดสอบ Steam UI ใน VM ไม่ได้**
  ต้องทดสอบบนเครื่องจริง (เครื่อง dev นี้ตรวจแล้วเป็น AMD Navi 23 = RX 6600)
