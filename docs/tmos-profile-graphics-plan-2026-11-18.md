# แผนแยก graphics stack ตาม profile: GNOME เท่านั้นที่มี Mesa

วันที่: 2026-11-18
สถานะ: **ลงโค้ด, build image, และ QEMU 4 เคสผ่าน**

## 1) เป้าหมาย

ให้การติดตั้ง TMOS ไม่ลง graphics stack เกินจำเป็น:

| profile | Mesa / VA-API / FFmpeg / TMS KMS | แพ็กเกจเพิ่มจาก minimal |
|---|---|---|
| `gnome` | **ติดตั้ง** | GNOME desktop + graphics stack + apps |
| `server` | **ไม่ติดตั้ง** | `openssh-server`, `nodejs`, `tmux`, TMSystem/TMGit และ `git` เฉพาะเมื่อเลือก TMGit |
| `minimal` | **ไม่ติดตั้ง** | ไม่มี — ใช้ชุด base ของ `installed-system.txt` เท่านั้น |

หลักการ:

- `minimal` = ระบบพื้นฐานเริ่มต้นเท่านั้น ไม่มี graphics stack และไม่มีแอป TMOS
- `server` = minimal + tmux + nodejs + แอปที่ทำ (TMSystem/TMGit)
  และ dependency ที่จำเป็นจริง (`git` สำหรับ TMGit, `openssh-server` สำหรับ remote access)
- `gnome` = full desktop + graphics stack + TMS


นิยาม "graphics stack" ในแผนนี้:

- `tmos-amd-mesa` หรือ `tmos-intel-mesa`
- `tmos-libva`
- `tmos-ffmpeg`
- `tmos-tms-kms`
- `tmos-intel-media` (เฉพาะ Intel N100)
- `ocl-icd` + `amd-profile` (Rusticl/OpenCL)
- GPU firmware: `amd-gpu-firmware` / `intel-gpu-firmware`
- GPU policy configs
- scrcpy system tools
- ขั้นตอนตรวจ VA-API/FFmpeg/TMS KMS และ `usermod -aG render`

> Intel graphics target = **N100 (Alder Lake-N) เท่านั้น** — Mesa build
> เหลือ `iris` + `intel` (ANV) และ VA-API เหลือ `iHD`; ตัด `crocus`,
> `intel_hasvk`, `i965` ออกแล้ว เครื่อง i5 gen 3 และรุ่นเก่าใช้ profile
> `server` ซึ่งไม่ลง graphics stack

ไม่รวม:
- kernel drivers (`amdgpu`, `i915`, `xe`) ที่อาจติดมากับ kernel
- `simpledrm`/framebuffer สำหรับ console
- `tmos-logos` และ Plymouth theme

## 1.1) แพ็กเกจของแต่ละ profile (ข้อกำหนด)

### minimal
ติดตั้งเฉพาะ:
- ชุด base จาก `config/packages/installed-system.txt` (ยกเว้น graphics/loader ที่จะย้ายออก)
- `tmos-logos` (Plymouth/system logo) — **ทุก profile**
- kernel/initramfs พื้นฐาน

ไม่ติดตั้ง:
- Mesa ทุกตัว
- libva / FFmpeg / TMS KMS / Intel media
- GPU firmware / GPU policy
- scrcpy
- `vulkan-loader`
- `ocl-icd`
- TMSystem / TMGit
- GNOME

### server
ติดตั้ง:
- ทุกอย่างของ minimal
- `nodejs`
- `tmux`
- `TMSystem` (บังคับ)
- `TMGit` (ถ้าเลือก `--tmgit=on`)
- `git` (runtime ของ TMGit) — **ติดตั้งเฉพาะเมื่อเลือก TMGit**
- `openssh-server` (คงไว้เพื่อ remote access/GitHub)

ไม่ติดตั้ง:
- Mesa / libva / FFmpeg / TMS KMS / Intel media
- GPU firmware / GPU policy
- scrcpy
- `vulkan-loader`
- `ocl-icd`
- GNOME

## 2) พฤติกรรมปัจจุบัน

`runtime/config/initrd-overlay/usr/libexec/tt-install-target`:

- `install_gpu` ถูกส่งเข้ามาทุก profile
- `mesa_package="tmos-${install_gpu}-mesa"`
- `graphics_rpms=("$mesa_package" tmos-libva tmos-ffmpeg tmos-tms-kms)`
- `packages+=` Mesa/libva/FFmpeg/TMS KMS/ocl-icd/GPU firmware ทุก profile
- มีขั้นตอนตรวจ/ติดตั้ง graphics stack, GPU policy, scrcpy,
  `usermod -aG render`, VA-API checks ทุก profile
- `installer/src/main.c` ถาม GPU **ก่อน** ถาม profile
- `server` จึงยังติดตั้ง Mesa ตาม GPU ที่ตรวจพบ
- `minimal` ก็เช่นกัน

ผลที่เจอ:

- เครื่อง Intel + server/minimal → ติดตั้ง `tmos-intel-mesa`
- RPM มี auto-require `pkgconfig(libdrm)` จาก `dri.pc`
- offline snapshot ไม่มี `libdrm-devel` → dnf base system ล้ม

แม้แก้ `.pc` แล้ว แต่การติดตั้ง Mesa ที่ไม่จำเป็นก็ยังเป็นปัญหาเรื่องขนาด,
พื้นที, dependency และเวลา boot

## 3) สถาปัตยกรรมที่เสนอ

### 3.1 ให้ profile เป็นตัวตัดสินหลัก

เพิ่มแนวคิด `graphics` target:

```text
profile=gnome   → gpu=amd|intel, graphics=on
profile=server  → gpu=none,       graphics=off
profile=minimal → gpu=none,       graphics=off
```

ไม่ใช้ `install_gpu` เป็นตัวตัดสินการติดตั้ง graphics อีกต่อไป
แต่ใช้ `install_profile == gnome` เป็นเงื่อนไขหลัก

### 3.2 ลำดับคำถามใน installer

`installer/src/main.c` เปลี่ยนลำดับ:

1. ถาม installation type ก่อน (`minimal` / `gnome` / `server`)
2. ถ้าเป็น `gnome` → ถาม/ยืนยัน GPU (`amd` / `intel`) ตามที่ตรวจพบ
3. ถ้าเป็น `server`/`minimal` → ไม่ถาม GPU, ตั้ง `gpu=none`
4. คำถาม Wi-Fi/Bluetooth/TMGit ให้ถามเฉพาะเมื่อเกี่ยวข้อง:
   - Wi-Fi/Bluetooth: `gnome`
   - TMGit: `server`

ส่ง argument ใหม่:

```text
tt-install-target ... --gpu=none
```

หรือไม่ส่ง `--gpu` เลยสำหรับ non-gnome (เลือกแบบใดแบบหนึ่งให้ชัด)

### 3.3 `tt-install-target`

เพิ่ม validation:

```text
gnome   → --gpu=amd|intel
server  → --gpu=none
minimal → --gpu=none
```

จากนั้นครอบของทั้ง graphics stack ด้วย `if [[ $install_profile == gnome ]]`:

- `graphics_rpms` / checksum / provides checks
- `packages+=("$mesa_package")`
- `packages+=(tmos-libva tmos-ffmpeg tmos-tms-kms)`
- `packages+=(vulkan-loader)`
- ถ้า `install_gpu == amd` → `packages+=(ocl-icd)`
- ถ้า `install_gpu == intel` → `tmos-intel-media`
- `amd-gpu-firmware` / `intel-gpu-firmware`
- `amd-profile.txt` (Rusticl/OpenCL เฉพาะ AMD)
- GPU policy copy
- `usermod -aG render`
- VA-API/FFmpeg/TMS KMS verification
- scrcpy install
- `prune-firmware.sh` GPU args
- GRUB/initramfs GPU-specific options ที่ไม่จำเป็นกับ console
- `TT_INSTALL_GPU` / `GPU=` environment สำหรับ gnome เท่านั้น

คงไว้ทุก profile:

- `tmos-logos`
- Plymouth (gnome ใช้ tmos, server ใช้ tmos-server, minimal ใช้ค่าเริ่มต้น)
- kernel/initramfs พื้นฐาน
- NetworkManager/SSH ตาม profile

### 3.4 Step plan / UI

ขั้น "Checking the … graphics stack" และ
"Installing the … graphics and media stack" ให้มีเฉพาะ `gnome`

- non-gnome: ข้าม step เหล่านี้ ไม่ต้องมี progress ค้าง 0%
- ปรับ `set_step_plan` และชื่อ step ให้ตรง
- `tt-installer` ต้องไม่แสดง step graphics ใน server/minimal

## 4) ผลกระทบต่อ GRUB / firmware / boot

- `minimal`/`server` ยังใช้ `simpledrm` + console/Plymouth ได้
- ไม่ต้องติดตั้ง GPU firmware และ GPU policy
- ไม่ต้องเพิ่ม `amdgpu`/`i915` args ใน GRUB สำหรับ profile ที่ไม่มี graphics
- kernel drivers อาจยังอยู่ใน initramfs ตาม Fedora default;
  ไม่ใช่ Mesa และไม่ทำให้เกิด dependency ของ Mesa
- ถ้าต้องการลด initramfs จริงจัง ค่อยทำเป็นงานแยก (prune drivers)

## 5) Dependency audit ที่ต้องทำก่อนแก้

ต้องพิสูจน์ว่า base system ของ `minimal`/`server` ไม่มีแพ็กเกจใด
hard-require `libgbm`, `libEGL`, `libGL` หรือ Mesa:

- ตรวจ `installed-system.txt`
- ทดลอง `dnf install --assumeno` / `dnf repoquery --requires` ใน guest
- ถ้ามีแพ็กเกจ base ต้องการ `libgbm.so.1`:
  - ทางเลือก A: คง Fedora `mesa-libgbm` เพียงตัวเดียว (ไม่ใช่ TMOS Mesa)
  - ทางเลือก B: ตัดแพ็กเกจนั้นออก ถ้าไม่จำเป็น
  - ห้ามติดตั้ง `tmos-*-mesa` ทั้งก้อนเพียงเพื่อตอบ dependency เดียว

ต้องตรวจซ้ำกับ:

- `plymouth`
- `NetworkManager`
- `tmux`
- `nodejs`
- `openssh-server`
- `TMSystem` / `TMGit`
- `tmos-logos`

## 5.1) OpenCL: ตัดออกจาก FFmpeg (ยืนยันแล้ว)

จากโค้ดปัจจุบัน:

- `build-amd-media-stack.sh` เปิด `--enable-opencl` และตรวจ filter
  `avgblur_opencl`
- `first-boot-diagnostics` ใช้ `avgblur_opencl` เป็น smoke test
- **TMS / TMV ไม่ได้ใช้ OpenCL filter ของ FFmpeg**
- encode/decode ใช้ VA-API; RTMP/AAC ไม่ใช้ OpenCL
- OpenCL ที่เหลือมีไว้เฉพาะ AMD Rusticl ไม่เกี่ยวกับ FFmpeg

ข้อสรุป: **เอา OpenCL ออกจาก FFmpeg ทั้งหมด**

งานที่ต้องแก้:

- `build/build-amd-media-stack.sh`
  - ลบ `--enable-opencl`
  - ลบ `OpenCL` ออกจาก dependency check
  - ลบ `avgblur_opencl` ออกจาก required filters
  - ลบ `--enable-opencl` ออกจาก buildconf assertion
- `install-dep-ffmpeg.sh`
  - ลบ `ocl-icd-devel` และ `opencl-headers`
  - ลบ `OpenCL` ออกจาก `pkg-config --exists`
- `build/build-ffmpeg-rpm.sh`
  - ลบ `Requires: ocl-icd`
- `runtime/config/first-boot-test/usr/libexec/tmos-first-boot-test`
  - ลบ `run_amd_opencl_smoke` ที่ใช้ FFmpeg `avgblur_opencl`
  - ถ้ายังต้องการทดสอบ Rusticl ให้ใช้เครื่องมือ OpenCL โดยตรง หรือปิดไปก่อน
- `docs/first-boot-diagnostics.md`
  - เอาข้อความ OpenCL `avgblur_opencl` ออก
- `build/verify-usb.sh`
  - ไม่ต้องตรวจ `ocl-icd` ใน FFmpeg RPM

## 5.2) OpenCL ที่เหลือ: AMD only

หลังตัด FFmpeg ออกแล้ว:

- `ocl-icd` + Rusticl มีเฉพาะ `gnome` + AMD
- `gnome` + Intel ไม่มี `ocl-icd`
- `server` / `minimal` ไม่มี `ocl-icd`
- `tmos-amd-mesa` ยังมี `libRusticlOpenCL.so` + `tmos-rusticl.icd`
- `tmos-intel-mesa` ไม่มี OpenCL

ต้องย้าย `ocl-icd` ออกจาก `installed-system.txt` และเพิ่มใน
`tt-install-target` เฉพาะ `install_profile == gnome && install_gpu == amd`

## 5.3) Vulkan loader: GNOME only (ยืนยันแล้ว)

- `vulkan-loader` = `libvulkan.so.1` ใช้โดย TMS KMS GPU compositor
  (`kms-vulkan-copy.c`) และ TMA/Chromium บางเส้นทาง
- server/minimal ไม่มี TMS/GNOME จึงไม่ต้องใช้
- ย้าย `vulkan-loader` ออกจาก `installed-system.txt`
- เพิ่มใน `tt-install-target` เฉพาะ `install_profile == gnome`
- `tmos-*-mesa` ยังมี Vulkan driver ตามปกติ แต่ loader มีเฉพาะ gnome

ต้องแก้:
- `build/build-amd-media-stack.sh` ลบ `--enable-opencl` และ `avgblur_opencl`
- `install-dep-ffmpeg.sh` ลบ `ocl-icd-devel`/`opencl-headers`/`OpenCL`
- `build/build-ffmpeg-rpm.sh` ลบ `Requires: ocl-icd`
- `runtime/config/first-boot-test/usr/libexec/tmos-first-boot-test`
  ลบ `run_amd_opencl_smoke` ที่ใช้ FFmpeg
- `docs/first-boot-diagnostics.md` เอาข้อความ OpenCL ออก
- ตรวจว่า TMS/FFmpeg ยังทำงานครบ (VA-API, H.264, AAC, RTMP)

## 6) สิ่งที่ต้องแก้

| ไฟล์ | งาน |
|---|---|
| `installer/src/main.c` | ถาม profile ก่อน; non-gnome = `gpu=none` |
| `runtime/config/initrd-overlay/usr/libexec/tt-install-target` | gate graphics stack ด้วย profile; ย้าย vulkan-loader/ocl-icd ออกจาก base |
| `config/packages/installed-system.txt` | ลบ `vulkan-loader` และ `ocl-icd` ออกจาก base |
| `config/packages/gnome-profile.txt` | เพิ่ม `vulkan-loader` (และ `ocl-icd` เฉพาะ AMD ถ้าแยกไม่ได้) |
| `config/packages/server-profile.txt` | คง openssh-server/nodejs/tmux และ git สำหรับ offline snapshot; installer เพิ่ม git เฉพาะ TMGit |
| `build/verify-usb.sh` | ตรวจ server/minimal ไม่มี graphics/vulkan/ocl; gnome มีตาม GPU |
| `install-dep-ffmpeg.sh` / `build/build-ffmpeg-rpm.sh` | ตัด OpenCL ออกจาก FFmpeg และลบ `Requires: ocl-icd` |
| `build/build-amd-media-stack.sh` | ลบ `--enable-opencl`/`avgblur_opencl` |
| `runtime/config/first-boot-test/usr/libexec/tmos-first-boot-test` | ลบ OpenCL smoke test ที่ใช้ FFmpeg |
| `docs/first-boot-diagnostics.md` | เอาข้อความ OpenCL `avgblur_opencl` ออก |
| `tests/test-installer-options.cjs` | อัปเดต argument/validation ของ profile+GPU |
| tests ใหม่ | ตรวจ decision matrix profile × graphics |
| `docs/plan-fedora-offline-image.md` | อัปเดตพฤติกรรม profile |
| `docs/apps-and-gnome-status.md` | ระบุ graphics stack เป็น GNOME-only |
| `docs/tmos-installed-profile-fixes-plan-2026-11-18.md` | เพิ่มงานนี้ในสถานะ |

## 7) Decision matrix

| profile | gpu arg | Mesa | libva/FFmpeg | TMS KMS | GPU firmware | scrcpy | OpenCL (ocl-icd) | vulkan-loader | openssh-server | nodejs/tmux | git (TMGit) | TMSystem/TMGit |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| gnome AMD | amd | ใช่ | ใช่ | ใช่ | ใช่ | ใช่ | ใช่ | ใช่ | ไม่ | ไม่ | ไม่ | GNOME apps |
| gnome Intel | intel | ใช่ | ใช่ | ใช่ | ใช่ | ใช่ | ไม่ | ใช่ | ไม่ | ไม่ | ไม่ | GNOME apps |
| server (TMGit on) | none | ไม่ | ไม่ | ไม่ | ไม่ | ไม่ | ไม่ | ไม่ | ใช่ | ใช่ | ใช่ | ใช่ |
| server (TMGit off) | none | ไม่ | ไม่ | ไม่ | ไม่ | ไม่ | ไม่ | ไม่ | ใช่ | ใช่ | ไม่ | TMSystem |
| minimal | none | ไม่ | ไม่ | ไม่ | ไม่ | ไม่ | ไม่ | ไม่ | ไม่ | ไม่ | ไม่ | ไม่ |

## 8) เทสต์และเกณฑ์ผ่าน

### Unit / static

1. `tt-install-target` ปฏิเสธ `gnome` ที่ไม่มี GPU
2. ปฏิเสธ `server/minimal` ที่ส่ง GPU มา
3. ตรวจว่า `graphics_rpms` ถูกอ้างถึงเฉพาะใน branch `gnome`
4. `verify-usb.sh` ตรวจ installer logic ตาม profile
5. `test-installer-options.cjs` ผ่าน
6. ตรวจ `ffmpeg -buildconf` ว่าไม่มี `--enable-opencl`
7. ตรวจ `rpm -qp --requires tmos-ffmpeg` ว่าไม่มี `ocl-icd` / `libOpenCL`
8. ตรวจ first-boot diagnostics ไม่มี `avgblur_opencl`

### QEMU / integration

ติดตั้งจริง 4 เคส:

| เคส | คาดหวัง |
|---|---|
| gnome + intel | มี tmos-intel-mesa, libva, ffmpeg, tms-kms, intel-media, vulkan-loader; ไม่มี ocl-icd |
| gnome + amd | มี tmos-amd-mesa, libva, ffmpeg, tms-kms, vulkan-loader, ocl-icd |
| server + intel | ไม่มี graphics/vulkan/ocl; มี nodejs/tmux/TMSystem/TMGit + openssh-server; มี git เฉพาะ TMGit on |
| minimal + intel | ไม่มี graphics stack, vulkan-loader, ocl-icd และไม่มีแอป TMOS; มี tmos-logos; บูต console ได้ |

ตรวจใน target:

```bash
rpm -q tmos-intel-mesa tmos-amd-mesa tmos-libva tmos-ffmpeg tmos-tms-kms vulkan-loader ocl-icd
# ต้องขึ้น "not installed" สำหรับ server/minimal
# gnome Intel: vulkan-loader ติดตั้ง, ocl-icd not installed
# gnome AMD: vulkan-loader + ocl-icd ติดตั้ง
# server: git ติดตั้งเฉพาะเมื่อเลือก TMGit
```

ตรวจ FFmpeg/OpenCL:

```bash
ffmpeg -hide_banner -buildconf | grep -F -- '--enable-opencl' && exit 1 || true
rpm -qp --requires "$(rpm -q --qf '%{NAME}-%{VERSION}-%{RELEASE}.%{ARCH}' tmos-ffmpeg)" \
  | grep -Eq 'ocl-icd|libOpenCL' && exit 1 || true
```

ตรวจ gnome:

```bash
rpm -q tmos-intel-mesa tmos-libva tmos-ffmpeg tmos-tms-kms
systemctl status tms-kms-broker
```

### Regression

- `bash build/preflight-tests.sh`
- `node --test tests/test-installer-options.cjs`
- build image ใหม่ + `verify-usb.sh` ผ่าน
- first boot ของ server/minimal ไม่มี failed unit จาก graphics

## 9) ความเสี่ยง

- **base dependency ซ่อนอยู่**: อาจมีแพ็กเกจ base ต้อง libgbm; ต้อง audit ก่อน
- **TMS บน server**: ถ้าอนาคตต้องการ TMS บน server ต้องมี flag `--graphics=on` แยก
- **Plymouth**: server/minimal ยังต้องมี splash; ไม่ใช้ Mesa
- **ขนาด image**: RPM ยังอยู่ใน ISO เพื่อให้ gnome ติดตั้งได้; ที่ลดคือ installed system
- **ข้อมูลเก่า**: docs/verifier บางจุดสมมติว่าทุก profile มี graphics ต้องแก้พร้อมกัน
- **QEMU test 4 เคส**: ใช้เวลามาก แต่จำเป็นเพราะ dependency ต่างกัน

## 10) ลำดับงาน

| เฟส | งาน | เวลา |
|---|---|---|
| 1 | dependency audit + decision `gpu=none` | 0.5 วัน |
| 2 | `tt-install-target` gate + step plan | 1 วัน |
| 3 | `main.c` ลำดับคำถาม + validation | 0.5 วัน |
| 4 | verifier/tests/docs | 0.5–1 วัน |
| 5 | build image + QEMU 4 เคส | 1 วัน |

## 11) ข้อที่ยืนยันแล้ว / ยังต้องตรวจ

ยืนยันแล้ว:
- `tmos-logos` + Plymouth เก็บไว้ทุก profile
- server คง `openssh-server` ไว้ (remote access / GitHub)
- server คง `git` ไว้เฉพาะเมื่อเลือก TMGit (TMGit ต้องใช้ Git CLI)
- `vulkan-loader` มีเฉพาะ `gnome`
- `ocl-icd` มีเฉพาะ `gnome` + AMD
- FFmpeg ไม่มี OpenCL (`--enable-opencl` ถูกเอาออก)
- minimal/server ไม่มี Mesa, vulkan-loader, ocl-icd

ยังต้องตรวจก่อนลงมือ:
1. base system มีแพ็กเกจใด hard-require `libgbm`/`libEGL`/`libGL` หรือไม่
   - ถ้ามี ให้ใช้ Fedora `mesa-libgbm` ตัวเดียว หรือตัดแพ็กเกจนั้นออก
   - ห้ามใช้ `tmos-*-mesa` ทั้งก้อนเพียงเพื่อตอบ dependency เดียว
2. `openssh-server` ของ server ต้องคง sshd config เดิมหรือไม่
3. `vulkan-loader`/`ocl-icd` ต้องถูกติดตั้งผ่าน `tt-install-target`
   ไม่ใช่พึ่ง `installed-system.txt` ที่จะลบออก

## 12) วิธีแก้เมื่อ Intel + GNOME ล้มที่ "Installing the GNOME profile"

### อาการจากภาพ

- ผ่าน `Installing the base system` แล้ว
- ล้มที่ `Installing the GNOME profile` (exit 1)
- ข้อความ:
  - `Installation failed during Installing the GNOME profile (exit 1).`
  - `Live install log: /run/install/installer.log`
  - `If the target root was mounted, a copy is at /var/log/tmos-installer.log on the target.`

แปลว่าปัญหาอยู่ใน `runtime/config/install/gnome.sh` หรือ dependency ของ GNOME
ไม่ใช่ Mesa base system แล้ว

### ขั้นที่ 1: เก็บ log ก่อนทำอย่างอื่น

บน live installer:

```bash
grep -nE 'Problem:|nothing provides|conflicting requests|Error:|failed|FAIL' \
  /run/install/installer.log | tail -80
```

ถ้าตarget ยัง mount อยู่ ให้คัดลอก log ออกก่อน reboot:

```bash
cp /mnt/tmos-target/var/log/tmos-installer.log /tmp/
cp /mnt/tmos-target/var/log/tmos-gnome-install.log /tmp/
```

หรือดูใน target หลังเมานต์:

```bash
less /var/log/tmos-gnome-install.log
less /var/log/tmos-installer.log
```

ถ้าต้องการ command trace:

```bash
TMOS_INSTALL_TRACE=1 /usr/libexec/tt-install-target ...
```

อย่าเพิ่งฟอร์แมตดิสก์ซ้ำก่อนเก็บ log

### ขั้นที่ 2: แยกประเภท error

ดูบรรทัดสุดท้ายของ DNF ใน `tmos-gnome-install.log`:

| ข้อความ | สาเหตุ | วิธีแก้ |
|---|---|---|
| `nothing provides ...` | offline snapshot ขาด RPM/provider | เพิ่ม root ใน `gnome-profile.txt` หรือ `tmos-rpm-runtime.txt` แล้ว rebuild |
| `pkgconfig(...)` | build-only `.pc` หลุดเป็น runtime require | strip `Requires:` ใน `.pc` ของ RPM นั้น |
| `conflicting requests` | Fedora/TMOS package provides ทับกัน | ตรวจ `Conflicts/Obsoletes/Provides` และ `dnf_excludes` |
| `libva.so.2` / `libOpenCL` / `libvulkan` | graphics stack ไม่ครบตาม profile | ตรวจ package matrix ก่อนเปลี่ยน |
| `No space left` | ดิสก์ target เล็ก/เต็ม | ใช้ดิสก์ ≥ 4 GiB และตรวจ log |
| `Could not resolve host` | เผลอใช้ repo ออนไลน์ | ต้องใช้ offline repo เท่านั้น |

### ขั้นที่ 3: ตรวจ RPM ที่เกี่ยวข้องกับ Intel + GNOME

```bash
rpm -qp --requires /run/install/media/repo/packages/tmos-intel-mesa.rpm
rpm -qp --requires /run/install/media/repo/packages/tmos-intel-media.rpm
rpm -qp --requires /run/install/media/repo/packages/tmos-ffmpeg.rpm
rpm -qp --requires /run/install/media/repo/packages/tmos-tms-kms.rpm
rpm -qp --requires /run/install/media/repo/packages/tmos-gcr3.rpm
```

ต้องไม่มี `pkgconfig(...)` ที่ไม่มีใน snapshot และต้องมี provider จริง:

```bash
rpm -qp --provides /run/install/media/repo/packages/tmos-intel-mesa.rpm | grep -E 'libgbm|libEGL|libGL'
rpm -qp --provides /run/install/media/repo/packages/tmos-libva.rpm | grep libva
```

### ขั้นที่ 4: ตรวจว่า GNOME ใช้ package ชุดไหน

```bash
grep -n 'desktop_packages\|gnome_rpms\|run_dnf install' \
  /run/install/media/repo/install/gnome.sh
```

ตรวจว่า RPM ทุกตัวที่ GNOME ต้องใช้มีอยู่ใน:

- `/run/install/media/repo/fedora-rpms/`
- `/run/install/media/repo/packages/`

ถ้าขาด ให้เพิ่มใน `config/packages/gnome-profile.txt`
(เพื่อให้ resolve offline snapshot) หรือ `config/packages/tmos-rpm-runtime.txt`
(ถ้าเป็น runtime provider ของ TMOS RPM)

### ขั้นที่ 5: แก้แล้วทดสอบซ้ำ

1. แก้ config/สคริปต์/RPM spec
2. `bash build/preflight-tests.sh`
3. build image ใหม่
4. ติดตั้ง Intel + GNOME ใหม่
5. ตรวจว่าผ่าน `Installing the GNOME profile`
6. ตรวจ `rpm -q tmos-intel-mesa tmos-libva tmos-ffmpeg tmos-tms-kms`
7. ตรวจ `systemctl status gdm` และเปิด TMS

### เกณฑ์ผ่าน

- GNOME profile ติดตั้งจบโดยไม่ต้องข้าม step
- ไม่มี `nothing provides`/`conflicting requests`
- GDM ขึ้นและ login ได้
- TMS เปิดได้และเห็น GPU/VA-API ตาม Intel
- ไม่มี failed unit จาก graphics

### หมายเหตุ

- ภาพนี้เป็น Intel + GNOME จึงต้องตรวจทั้ง `tmos-intel-mesa` และ
  `tmos-intel-media`
- AMD + GNOME ต้องตรวจ `tmos-amd-mesa` + Rusticl/`ocl-icd`
- server/minimal ไม่ควรเข้า GNOME step นี้เลยตามแผนหลัก

## 13) สถานะการลงโค้ด (2026-11-18)

ลงโค้ดตามแผนแล้ว:

- `installer/src/main.c`
  - ถาม installation type ก่อน
  - ถาม GPU เฉพาะ GNOME; minimal/server ใช้ `--gpu=none`
- `runtime/config/initrd-overlay/usr/libexec/tt-install-target`
  - `graphics_enabled=on` เฉพาะ GNOME
  - graphics audit/step/packages/scrcpy/`usermod -aG render`/gpu-policy อยู่ใน GNOME branch
  - `vulkan-loader` เฉพาะ GNOME, `ocl-icd` เฉพาะ GNOME + AMD
  - `git` เฉพาะ server + `--tmgit=on`
  - step plan ของ minimal/server ไม่มี graphics steps
  - firmware prune ใช้ `both` สำหรับ non-GNOME
  - initramfs ไม่บังคับ GPU driver module สำหรับ non-GNOME
- `config/packages/installed-system.txt`
  - ลบ `vulkan-loader` และ `ocl-icd` ออกจาก base
- `config/packages/gnome-profile.txt`
  - เพิ่ม `vulkan-loader` และ `ocl-icd` เป็น offline payload roots (installer เลือกติดตั้งตาม GPU)
- FFmpeg
  - `build/build-amd-media-stack.sh` ไม่มี `--enable-opencl`/`avgblur_opencl`; verifier ปฏิเสธถ้า buildconf ยังมี OpenCL
  - `install-dep-ffmpeg.sh` ไม่ติดตั้ง `ocl-icd-devel`/`opencl-headers`
  - `build/build-ffmpeg-rpm.sh` ไม่มี `Requires: ocl-icd` และ assert ว่าไม่มี `ocl-icd`/`libOpenCL`
- first-boot diagnostics
  - GNOME เท่านั้นที่ตรวจ graphics/VA-API/DRM
  - minimal/server ตรวจว่าไม่มี graphics stack
  - OpenCL ตรวจเฉพาะ GNOME + AMD และไม่เรียก FFmpeg filter
- tests/verifier
  - `tests/test-installer-options.cjs`, `tests/test-mesa-scripts.cjs`, `tests/test-first-boot-diagnostics.cjs` อัปเดตแล้ว
  - `build/verify-usb.sh` ตรวจ profile gating, Vulkan GNOME-only, OpenCL AMD-only, Git เฉพาะ TMGit, FFmpeg ไม่มี OpenCL

ผลตรวจแล้ว:

- `bash build/preflight-tests.sh` ผ่าน 57/57
- `installer` compile + `make test` ผ่าน
- TMV tests 13/13 ผ่าน
- build image ผ่าน 20/20 (1570s)
  - image: `TMOS-data/output/TMOS/usb/tmos-1.0.0-x86_64.img`
  - SHA-256: `c3abe82ab4ed7543b819e9eb24be08c1f0fead1ac329ba197f0493c0401749ac`
  - ตรวจใน image: base ไม่มี `ocl-icd`/`vulkan-loader`; `tmos-ffmpeg` ไม่มี OpenCL require; installer มี graphics gating, `server-apps` step, `gzip|cpio` extraction, chroot chown, `TMSteam.desktop`, และ `resolv.conf` fallback สำหรับติดตั้งออฟไลน์
- QEMU 4 เคสผ่าน (ด้วย serial-console test image ที่ใช้ installer code เดียวกัน)
  - minimal: `GPU=none`, ไม่มี graphics stack, มี `tmos-logos` + Plymouth
  - server: nodejs/tmux/git/openssh-server, TMSystem+TMGit, ไม่มี graphics stack
  - gnome Intel: `tmos-intel-mesa`+`tmos-intel-media`+`vulkan-loader`, ไม่มี `ocl-icd`
  - gnome AMD: `tmos-amd-mesa`+`vulkan-loader`+`ocl-icd` (Rusticl), ไม่มี Intel Mesa
  - logs: `TMOS-data/log/TMOS/qemu/*-2026-11-18-success.log`
- ข้อจำกัด: QEMU ใช้ virtio-vga จึงไม่ตรวจ VA-API/Vulkan/OpenCL บนฮาร์ดแวร์จริง
