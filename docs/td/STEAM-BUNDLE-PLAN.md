# แผน: ติดตั้ง Steam แบบ self-contained (ห้ามลง lib/XWayland ทับระบบ)

สถานะ: **แผน** — ยังไม่เริ่ม implement (รอ build/install gate รอบปัจจุบันผ่านก่อน)
Owner: Time And Time Studio · ไฟล์ที่เกี่ยวข้อง: `config/packages/*`,
`runtime/config/initrd-overlay/usr/libexec/tt-install-target`,
`build/build-usb.sh`, `build/verify-usb.sh`

## 0) ของเดิมที่ยังอยู่ใน tree (ต้องใช้ของนี้ ไม่ต้องเขียนใหม่)

ระบบ Steam เคยถูก implement ไว้แล้วและยังเหลืออยู่:

| ของเดิม | สถานะ | ใช้ทำอะไร |
|---|---|---|
| `build/build-steam32-gl.sh` | **ครบและใช้ได้** | แตก i686 RPM แล้วประกอบ `/opt/tmos/steam32-gl` (GL/GLX/EGL + gallium + llvm + X11/32-bit libs, prune เหลือ radeonsi/iris, ไม่ติดตั้ง i686 ลงระบบ) |
| `tests/test-steam32-gl.cjs` | ค้าง (ไม่ถูก wire) | สเปกเดิม: build-usb ต้องเรียก builder, desktop.sh แตก bundle + wrapper |
| `docs/TMOS-STEAM-32BIT-GL-PLAN.md` | เอกสารเดิม | สถาปัตยกรรม wrapper → `/usr/lib/steam/bin_steam.sh` → steam runtime, `LD_LIBRARY_PATH` ชนะ runtime |
| `build/build-usb.sh:412` | เหลือแค่ manifest line | `repo/install/steam-launcher.tar.gz` (optional) |
| `TMOS-data/work/TMOS/steam/steam-launcher.tar.gz` | **มีอยู่จริง (20 MB)** sha256 `649375d2f937…a1f` | archive ทางการจาก `https://repo.steampowered.com/steam/archive/stable/` มี `bin_steam.sh` + `bootstraplinux_ubuntu12_32.tar.xz` + `steamdeps` — ใช้ได้เลย ไม่ต้องโหลดใหม่ |
| `runtime/config/install/desktop.sh` | **ส่วน Steam ถูกตัดออก** | เดิมตรวจ sha256 → แตก `/opt/tmos/steam32-gl` → สร้าง `/usr/bin/steam` wrapper |
| `config/packages/desktop-profile.txt` | ไม่มี i686 inputs แล้ว | เดิมมีรายการ RPM i686 สำหรับ "ดาวน์โหลดเป็นวัตถุดิบ ไม่ติดตั้ง" |

สิ่งที่หายไปตอนย้าย GNOME → TD desktop:
1. build-usb ไม่เรียก `build-steam32-gl.sh` และไม่ stage `steam32-gl.tar.gz(.sha256)`
2. desktop.sh ไม่แตก bundle/สร้าง wrapper
3. profile ไม่มีรายการ i686 RPM ให้ resolve-packages ดาวน์โหลด (แต่ต้องไม่ลงระบบ)
4. verify-usb/เทสต์ไม่ตรวจ bundle Steam

ดังนั้นงานคือ **restore ของเดิม + เติม XWayland เข้า bundle** ไม่ใช่สร้างระบบใหม่

## 1) เป้าหมาย

1. ผู้ใช้เลือก **TD Desktop** แล้วได้ Steam พร้อมใช้งาน (ไม่ต้อง `dnf install` เพิ่ม)
2. แอป client ที่ต้องใช้ XWayland (Steam และโปรแกรมลูก) ใช้ **XWayland + ไลบรารีที่ bundle ไว้ในโฟลเดอร์ Steam เท่านั้น**
3. **ห้ามติดตั้งลงระบบเด็ดขาด**: ไม่มี `xorg-x11-server-Xwayland`, ไม่มี Mesa/libX11 รุ่น i686,
   ไม่มี 32-bit runtime ใด ๆ ในชุด `desktop-profile` / `installed-system` / RPM ของ TMOS
4. ระบบหลักยังเป็น Wayland ล้วน (td-compositor) — Steam เป็นเพียง process ที่ถูก isolate

## 2) หลักการออกแบบ

- **Bundle-first**: ทุกอย่างที่ Steam ต้องใช้อยู่ใน `/opt/tmos/steam/` (bundle เดียว)
  ```
  /opt/tmos/steam/
    bin/steam.sh              # wrapper หลัก (ตั้ง env เฉพาะ process)
    bin/xwayland              # Xwayland ที่ bundle มา (ไม่ลง RPM)
    lib64/                    # libs 64-bit ที่ Steam ต้องใช้
    lib32/                    # libs 32-bit (Steam client เป็น 32-bit)
    share/fonts/              # ฟอนต์ที่ XWayland/Steam ต้องใช้
    runtime/                  # steam runtime (pressure-vessel) ตามที่ Valve ให้มา
    VERSION                   # steam build + sha256 ของทุกไฟล์
  ```
- **No system mutation**: installer แตก tarball ลง `/opt/tmos/steam` เท่านั้น
  ไม่เรียก `dnf install` และไม่วางไฟล์ใน `/usr`
- **Env เฉพาะ process**: wrapper ใช้
  ```
  LD_LIBRARY_PATH=/opt/tmos/steam/lib64:/opt/tmos/steam/lib32
  STEAM_RUNTIME=... (ถ้าใช้)
  DISPLAY=:N (จาก Xwayland ที่ bundle)
  ```
  ไม่ export ค่าเหล่านี้ออกนอก process (ไม่แตะ `/etc/environment`, ไม่แตะ profile ระบบ)
- **XWayland lifecycle**: wrapper เริ่ม `bin/xwayland :N -rootless -noreset` ผูกกับ Wayland socket
  ของ td-compositor แล้วรัน Steam ด้วย `DISPLAY=:N`; ปิดพร้อม Steam (trap)
- **ตรวจสอบย้อนกลับ**: `VERSION` เก็บ sha256 ของ bundle; installer ตรวจก่อนแตกไฟล์
  และ `verify-usb` ตรวจว่า bundle ครบ + ไม่มีไฟล์ banned ใน `/usr` ของ live root

## 3) สิ่งที่ห้ามติดตั้ง (blocklist ที่ต้องบังคับใช้)

ห้ามปรากฏใน manifest ของระบบติดตั้ง และห้ามอยู่ใน RPM ของ TMOS:

```
xorg-x11-server-Xwayland
xorg-x11-server-Xorg
mesa-dri-drivers.i686 / mesa-libGL.i686 / mesa-libEGL.i686 / mesa-vulkan-drivers.i686
libX11.i686 libxcb.i686 libXext.i686 libXrandr.i686 libXi.i686 libXcursor.i686
libXfixes.i686 libXxf86vm.i686 libdrm.i686 libgbm.i686
glibc.i686 (และ -devel ใด ๆ)
```

- enforcement: เพิ่มกฎใน `tools/check-desktop-clean.sh` + เทสต์ preflight
  (`tests/test-desktop-clean.cjs` หรือเทสต์ใหม่) สแกน `config/packages/*.txt`,
  RPM file list, และ `/usr` ของ live root
- ข้อยกเว้นเดียว: ไฟล์ที่ bundle อยู่ใต้ `/opt/tmos/steam/**` (ตรวจ path ก่อน)

## 4) ของที่ต้องผลิตใน build (host/guest)

### 4.1 Steam client
- แหล่ง: Steam official bootstrap (`steam.tar.gz` / `steamcmd`) ตามที่ Valve เผยแพร่
- เก็บใน `TMOS-data/work/TMOS/fedora-<rel>/steam/` พร้อม sha256
- แตกในเครื่อง build เท่านั้น (ไม่ติดตั้งลง host)

### 4.2 XWayland + libs
- ดึงจาก RPM ของ Fedora (locked release เดียวกับ image) **โดยไม่ติดตั้ง**:
  ```
  dnf download xorg-x11-server-Xwayland mesa-* libX* ... (เฉพาะที่ต้องใช้)
  rpm2cpio <rpm> | cpio -idm --quiet -D bundle/
  ```
- เลือกเฉพาะไฟล์ไบนารี/ไลบรารีที่จำเป็น (ตัด man/docs) และบันทึก RPM NEVRA ลง `VERSION`
- ถ้า Fedora ไม่มี XWayland ในรุ่นเป้าหมาย ให้ build จาก source แล้วใส่ bundle (ไม่งั้นเลื่อน phase)

### 4.3 32-bit runtime
- Steam client 32-bit ต้องใช้ libc/libX11 ฯลฯ แบบ i686 → แตกจาก RPM i686 ลง `lib32/`
- **ห้ามติดตั้ง RPM i686 ลงระบบ**; ใช้เฉพาะไฟล์ใน bundle

## 5) การเปลี่ยนแปลงฝั่ง installer

1. `tt-install-target` (desktop profile):
   - ตรวจ asset: `install/steam-bundle.tar.zst` + `.sha256`
   - แตกไป `$target/opt/tmos/steam/` (perms 0755, owner root)
   - สร้าง launcher `/opt/tmos/apps/steam` (symlink/wrapper) + `.desktop`
   - **ไม่** เพิ่มแพ็กเกจใดใน `packages+=(...)`
2. `build/build-usb.sh`: stage bundle ลง `repo/install/steam-bundle.tar.zst`
3. `build/verify-usb.sh`: ตรวจ
   - มี bundle + sha256 ตรง
   - `repo/packages` ไม่มี RPM ที่อยู่ใน blocklist
   - live root ไม่มี `/usr/bin/Xwayland`, ไม่มี `libX11.so.6` แบบ i686
4. `tests/`: เทสต์ใหม่
   - `test-steam-bundle.sh`: ตรวจโครงสร้าง bundle, sha256, ไม่มีไฟล์นอก `/opt/tmos/steam`
   - `test-desktop-clean.cjs`: ตรวจ blocklist ตามข้อ 3
   - QEMU gate: ติดตั้ง desktop → `/opt/tmos/steam/bin/steam.sh --version` ทำงาน,
     `rpm -q xorg-x11-server-Xwayland` ต้อง fail, `find /usr -name 'libX11.so.6'` ต้องไม่เจอ i686

## 6) การทดสอบรับรอง (QEMU)

1. `installation-smoke --profile desktop --gpu amd` → ติดตั้งสำเร็จ
2. `installed-system-smoke` → บูตแล้ว:
   - `/opt/tmos/steam/bin/steam.sh --version` (หรือ `steamcmd +quit`) ไม่พัง
   - `ldd /opt/tmos/steam/bin/xwayland` ชี้ libs ใน bundle เท่านั้น
   - `systemctl --failed` ว่าง
   - ไม่มีไฟล์ banned ใน `/usr`
3. รัน Steam ผ่าน XWayland บน td-compositor (screenshot/วินโดว์ปรากฏ)
4. Hardware (RX 6600 / N100): **NOT RUN** จนกว่าจะรันจริง

## 7) ความเสี่ยง / ข้อตัดสินใจที่ต้องขอ owner

- **ลิขสิทธิ์ Steam**: การ redistribute client ต้องเป็นไปตาม EULA ของ Valve
  (ทางเลือก: ดาวน์โหลดตอน install ครั้งแรก — แต่ขัดหลัก offline; ต้องเลือก)
- **Steam Runtime (pressure-vessel)**: ต้องใช้ user namespaces/bwrap; ถ้า seccomp/selinux
  บล็อก อาจต้องอนุญาตเฉพาะ path ของ steam
- **XWayland เวอร์ชัน**: ต้องเข้ากับ td-compositor (Wayland protocol) — ต้องทดสอบ
- **ขนาด**: bundle (Steam + XWayland + 32-bit libs) ประมาณ 600 MB–1.5 GB
  → ผลต่อขนาด USB image และเวลา squashfs
- **GPU**: RX 6600 ต้องใช้ Mesa AMD จากระบบ (มีอยู่แล้ว) — ไม่ต้อง bundle Mesa 64-bit
  แต่ lib32 ของ Mesa สำหรับ Steam ต้องอยู่ใน bundle เท่านั้น

## 8) ลำดับงาน (phases)

| Phase | งาน | เกณฑ์ผ่าน |
|---|---|---|
| P0 | เขียน blocklist + เทสต์ preflight (ยังไม่เพิ่ม Steam) | preflight เขียว, ไม่มีของ banned ใน manifest |
| P1 | `build/build-steam-bundle.sh` ประกอบ bundle + sha256 | รันซ้ำได้, hash ตรง, ไฟล์อยู่นอก `/usr` |
| P2 | installer แตก bundle + launcher + verify-usb | ติดตั้ง QEMU ผ่าน, ไฟล์ครบ, ไม่มี dnf เพิ่ม |
| P3 | XWayland + 32-bit runtime + รัน Steam จริง | Steam เปิดวินโดว์บน td-compositor |
| P4 | hardware acceptance | RX 6600 / N100 รันจริง (NOT RUN จนถึงตอนนั้น) |

## 9) ไฟล์ที่จะแตะ

```
config/packages/desktop-profile.txt        (คงเดิม: ไม่มี steam package)
runtime/config/initrd-overlay/usr/libexec/tt-install-target
build/build-usb.sh
build/verify-usb.sh
build/build-steam-bundle.sh                (ใหม่)
tools/check-desktop-clean.sh
tests/test-steam-bundle.sh                 (ใหม่)
tests/test-desktop-clean.cjs               (ใหม่/อัปเดต)
docs/td/STEAM-BUNDLE-PLAN.md               (ไฟล์นี้)
```

## 10) สถานะปัจจุบัน

- Steam ยังไม่ถูกติดตั้ง; installer เพิ่งเลิกบังคับไฟล์ `steam-*` ที่ build ไม่ผลิต (commit `0afbee5`)
- แผนนี้คือทางกลับมาของ Steam แบบไม่แตะระบบ — ต้องได้รับคำยืนยันเรื่องลิขสิทธิ์/วิธีได้มา
  ของ client ก่อนเริ่ม P1