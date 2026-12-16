# แผนแก้ Plymouth ขึ้นช้า / จอดำ — วิเคราะห์จาก log เครื่องจริง N100

วันที่: 2026-11-22
สถานะ: **วิเคราะห์เสร็จ + แผนแก้ที่การันตีผล** (เอกสารนี้เขียนก่อนแก้โค้ด)
เครื่องที่ใช้วัด: `/home/timeandtime/Mounts/TMOSa` (ติดตั้งบน Kingston XS1000 USB SSD, Intel N100)
image ที่ติดตั้ง: `54a6a0743f674e6235239641246d50ded88e7f6c6c43456d11818494da796f6f`

---

## 1) สรุปสั้น

**จอดำไม่ได้เกิดตอน Plymouth ขึ้น แต่เกิดก่อน Plymouth ประมาณ 18 วินาที**

- `firmware` 7.9s (POST/โลโก้ผู้ผลิต)
- `loader` (GRUB) **10.3s** ← ช่วงนี้ GRUB เป็นพื้นดำ เพราะยังไม่มี background
- `kernel` 0.73s
- Plymouth เริ่มวาดโลโก้ที่ **+1.46s หลัง kernel start**
- หลังจากนั้น Plymouth แสดงโลโก้ต่อเนื่องจน GDM พร้อม (splash ถูก retain ไว้) — **ไม่มีช่วงดำระหว่าง splash → GDM ใน log นี้**

ดังนั้นวิธีที่การันตีว่า "เห็นโลโก้เร็วและไม่มีจอดำ" คือ:
1. **ใส่โลโก้ TMOS เป็น background ของ GRUB** → ช่วง 10.3s ที่เคยดำ จะเห็นโลโก้แทน
2. **ลดขนาด initramfs** (ตัด firmware GPU ที่ไม่ใช้) → ลดเวลา GRUB อ่านไฟล์จาก 10.3s
3. **ตัด app server ของ TMOS ออกจาก GDM greeter** → GDM วาดหน้าจอเร็วขึ้น และไม่แย่ง CPU/พอร์ตตอน login

> ข้อสรุปสำคัญ: อย่าไปแก้ด้วย `nomodeset`, `plymouth.enable=0`, บังคับ `simpledrm`, หรือปิด `fsck`
> เพราะจะทำให้ Plymouth หายจริง/ภาพกระพริบ/เสี่ยงไฟล์ระบบเสีย

---

## 2) หลักฐานจาก journal จริง (boot เดียวกัน)

คำสั่งที่ใช้:

```bash
journalctl -D /home/timeandtime/Mounts/TMOSa/var/log/journal \
  --no-pager -b -o short-precise
```

### 2.1 systemd-analyze summary

```
Startup finished in 7.904s (firmware) + 10.316s (loader) + 730ms (kernel)
                 + 14.720s (initrd) + 24.043s (userspace) = 57.715s
```

### 2.2 Timeline (เวลาจริง)

| เวลา | เหตุการณ์ | หมายเหตุ |
|---|---|---|
| 08:52:53.885 | kernel เริ่ม | |
| 08:52:53.915 | `simpledrm` พร้อม (fb0) | +0.03s |
| 08:52:55.05 | `i915` KMS พร้อม | +1.16s (เพราะ `rd.driver.pre=i915`) |
| **08:52:55.45** | **plymouth-start พร้อม** | **+1.46s** |
| 08:52:56.49 | เริ่ม `systemd-fsck-root` | |
| 08:52:56.53 | `TMOS: recovering journal` | ปิดเครื่องไม่สะอาด |
| **08:53:07.91** | fsck เสร็จ | ใช้ **11.4s** (อยู่ใต้ splash) |
| 08:53:08.13 | switch-root | |
| 08:53:16.60 | เริ่ม `tmos-branding` | |
| 08:53:20.06 | เริ่ม `gdm.service` | userspace 20s |
| 08:53:23.78 | greeter GNOME Shell เริ่ม | |
| 08:53:28.02 | greeter ได้ EGL/GBM (i915) | ใช้ 4.2s |
| 08:53:31.51 | `Registering display with GDM` | |
| 08:53:32.48 | plymouth ออก (`plymouth-quit-wait` จบ) | splash อยู่จนวินาทีนี้ |

### 2.3 สิ่งที่ "ไม่ใช่" สาเหตุ

- **Plymouth ไม่ได้ขึ้นช้าเพราะ theme ผิด** — `plymouth-start` ขึ้นที่ +1.46s และมี splash ค้างอยู่จน GDM พร้อม
- **fsck 11.4s ไม่ทำให้จอดำ** — fsck อยู่ใต้ splash (Plymouth เริ่มก่อน fsck)
- **ไม่มีช่องดำระหว่าง splash → GDM** — plymouth ออกที่ 32.48 หลัง GDM ลงทะเบียน display ที่ 31.51

### 2.4 ช่องดำจริงอยู่ตรงไหน

```
0s ── 7.9s   firmware (โลโก้ผู้ผลิต/อาจดำ)
7.9s ─ 18.2s GRUB (พื้นดำ + อ่าน initramfs 52MB จาก USB)  ← ช่องดำหลัก
18.2s ─ 20.1s kernel + i915 init (ดำ ~1.5s)
20.1s ─ 57.7s splash โลโก้ TMOS (ไม่ดำ)
```

---

## 3) ขนาด initramfs และผลต่อเวลา boot

| ไฟล์ | ขนาด | หมายเหตุ |
|---|---|---|
| `/boot/initramfs-7.3.4-300.fc45.x86_64.img` (ติดตั้งแล้ว, Intel) | **52 MB** | GRUB อ่านจาก USB |
| live `images/initramfs.img` (ทั้ง AMD+Intel) | **88 MB** | |
| AMD install (ประมาณ) | **~79 MB** | amdgpu firmware ทั้งหมด +27 MB |

สาเหตุที่ใหญ่: `dracut` ใส่ **firmware ของ GPU ทุก поколение** ไม่ใช่แค่รุ่นที่รองรับ

- `i915/` = 9.1 MB (ทั้ง ADL/TGL/RKL/…)
- `amdgpu/` = 27 MB (ทั้ง Navi 10/21/22/23/24, Vega, …)
- `xe/` = 3.4 MB (ไม่ใช้แล้ว)

จาก log เครื่อง N100 ใช้จริงเพียง 3 ไฟล์:

```
i915/adlp_dmc.bin
i915/tgl_guc_70.bin
i915/tgl_huc.bin
```

RX 6600 (Navi 23) ใช้ชุด `dimgrey_cavefish_*` + ไฟล์ประกอบ (beige_goby ที่เป็น symlink target, gc_10_3_*, sdma_5_2_*, psp_13_0_10_*) รวมไม่ถึง ~3 MB

---

## 4) วิธีแก้ที่เลือก (และเหตุผลว่าทำไมการันตี)

### 4.1 GRUB background = โลโก้ TMOS

- เพิ่ม `GRUB_BACKGROUND=/boot/grub2/tmos-grub.png`
- `GRUB_TIMEOUT_STYLE=hidden`, `GRUB_TIMEOUT=1` (ให้ GRUB วาด background ก่อน boot 1 วิ)
- คง `GRUB_TERMINAL_OUTPUT=gfxterm` และ `GRUB_GFXPAYLOAD_LINUX=keep`
- ภาพเป็น 1920×1080 พื้นดำ + โลโก้ TMOS ตรงกลาง (โลโก้เดียวกับ Plymouth)
- ตรวจแล้วว่า `grubx64.efi` ของ Fedora ที่ใช้อยู่มี `background_image`, `png`, `gfxterm` ครบ

ผล: ช่วง GRUB 10.3s จะเห็นโลโก้ ไม่ใช่พื้นดำ และต่อเนื่องเข้า Plymouth

### 4.2 ตัด firmware GPU ที่ไม่ใช้ (แก้ที่ `prune-firmware.sh`)

เพิ่ม policy ระดับ family:

- `adlp` → เก็บ `i915/adlp_*`, `i915/tgl_guc_70*`, `i915/tgl_huc*`; ลบ `xe/`
- `navi23` → เก็บ `amdgpu/dimgrey_cavefish_*`, `beige_goby_*` (symlink target),
  `gc_10_3_6_*`, `gc_10_3_7_*`, `sdma_5_2_6*`, `sdma_5_2_7*`, `psp_13_0_10_*`
- `both` → เก็บไว้สำหรับกรณีที่ต้องมีทั้งสอง GPU; **live initramfs ไมใช้แล้ว**
  เพราะ live installer เป็น TTY-only
- เก็บ firmware ที่ไม่ใช่ GPU ทั้งหมด (intel/, rtl_nic/, CPU microcode ฯลฯ) เหมือนเดิม

เรียกจาก:
- `tt-install-target` → ตาม profile (`amd`/`intel`)
- `build/build-initramfs.sh` → **ไม่ใส่ GPU firmware/driver เลย** (TTY-only)
  - `prune-firmware.sh ... off none off`
  - `--omit-drivers` มี `amdgpu i915`
  - `--force-drivers` ไม่มี GPU
- live root ยังเก็บ firmware ไว้ให้ live system โหลด driver หลัง switch-root
  เพื่อ hardware detection; ไม่เกี่ยวกับ boot path/GRUB

ผลที่คาด:
- Intel install: ~52 MB → ~44 MB
- AMD install: ~79 MB → ~55 MB
- live: 88 MB → **~48-50 MB** (ไม่มี GPU firmware/driver; TTY ใช้ simpledrm/efifb)

และเพิ่มการตรวจหลังสร้าง initramfs:
- ต้องมี firmware ที่จำเป็นของ GPU ที่เลือก
- ต้องไม่มี firmware ของ GPU family อื่น (เช่น `navy_flounder`, `bxt_`, `xe/`)

### 4.3 ตัด TMOS app server ออกจาก GDM greeter (แก้ต้นเหตุ GDM ช้า)

พบว่า user unit ทุกตัวใช้ `ConditionUser=!gdm` แต่ Fedora 45 ใช้ user `gdm-greeter`
→ app server ทั้งชุด (TMC/TMF/TMG/TMT/TMSSH/TMS) ถูกสตาร์ทใน greeter
- แย่ง CPU/IO กับ GNOME Shell ของ GDM (EGL init ใช้ 4.2s)
- จองพอร์ต 8650–8657 ทำให้พอ user `test` login แล้ว server ของ user ฟ้อง `EADDRINUSE`
  (journal: `tmos-tmc-server ... address already in use 127.0.0.1:8650`)

แก้:
- เพิ่ม `ConditionUser=!gdm-greeter` ทุก unit
- แก้ `ExecStopPost` ให้ชี้ไฟล์ที่มีจริง: `/usr/libexec/tmos-app-server-stopped`
  (ปัจจุบันชี้ `/usr/libexec/tmos/tmos-app-server-stopped` → 203/EXEC ทุกครั้ง)
- TMS: กำหนด `Environment=WAYLAND_DISPLAY=wayland-0` เพื่อกัน race
  (`TMS runs on a Wayland session only` ที่พบ 9 ครั้ง)

ผล: GDM วาดเร็วขึ้น, login แล้ว app server ไม่พัง/ไม่แย่งพอร์ต

### 4.4 คงกลไก splash → GDM ที่มีอยู่

- `/etc/systemd/system/plymouth-quit.service.d/10-tmos-retain-splash.conf`
  ใช้ `plymouth quit --retain-splash` อยู่แล้ว — **คงไว้**
- GDM เป็นผู้quit plymouth หลัง display พร้อม (ตาม log) — ไม่ต้อง patch เพิ่ม
- เพิ่ม `console=tty0` ใน kernel cmdline เพื่อให้ console/VT ที่ Plymouth ใช้แน่นอน
  (live ใช้อยู่แล้ว; installed ยังไม่มี)

### 4.5 สิ่งที่ **ไม่ทำ**

- ไม่บังคับ `simpledrm` / `video=efifb` → ทำให้ splash หายตอน native driver เข้ามา
- ไม่ใส่ `nomodeset` → ไม่มี KMS, Plymouth ใช้ไม่ได้
- ไม่ปิด `fsck` → เสี่ยงข้อมูลเสีย; fsck อยู่ใต้ splash อยู่แล้ว
- ไม่ย้าย Plymouth ไปเริ่มก่อน udev → เสี่ยงไม่มี `/dev/dri` และ DeviceTimeout
- ไม่ลด `DeviceTimeout` → เครื่อง AMD โหลด firmware นานกว่า Intel

---

## 5) แผนทดสอบ (ต้องผ่าน)

### 5.1 ตรวจใน build (อัตโนมัติ)

- `grub.cfg` มี `background_image` และไฟล์ `/boot/grub2/tmos-grub.png` มีจริง
- `png` valid (1920×1080)
- initramfs ที่ติดตั้งมี firmware เฉพาะรุ่นที่เลือก
- ไม่มี `xe/`, `navy_flounder`, `bxt_`, `virtio_gpu`, `vmwgfx` ใน initramfs/live
- preflight + build ผ่าน

### 5.2 ตรวจบนเครื่องจริง N100 (ต้องทำ)

1. บูตจาก USB/NVMe แล้วถ่ายวิดีโอ 60fps ตั้งแต่กดเปิดเครื่อง
2. ตรวจว่าเฟรมแรกหลัง POST เป็นโลโก้ TMOS (GRUB) ไม่ใช่ดำ
3. ตรวจว่าโลโก้ Plymouth ต่อเนื่องและไม่หายก่อนหน้า login
4. เก็บ log:
   ```bash
   journalctl -b -o short-monotonic | grep -E "plymouth|drm|gdm|Startup finished"
   lsinitrd /boot/initramfs-$(uname -r).img | grep -E "firmware/(i915|amdgpu|xe)/" | head
   ```
5. เกณฑ์ผ่าน:
   - ไม่มีช่วงดำ > 0.5s หลัง POST จนถึงหน้า login
   - `plymouth-start` ≤ 2.0s หลัง kernel
   - ขนาด initramfs Intel ≤ 46 MB

### 5.3 ตรวจบนเครื่องจริง RX 6600

- ทำเหมือน 5.2
- ตรวจว่า `amdgpu/dimgrey_cavefish_*` อยู่ใน initramfs
- ตรวจว่าไม่มี `navy_flounder_*` / `sienna_cichlid_*` / `i915/`
- ขนาด initramfs AMD ≤ 58 MB

### 5.4 Regression

- login ปกติ: `systemctl --user status tmos-tmc-server` ต้อง active
- ไม่มี `EADDRINUSE` ใน journal
- `ExecStopPost` ไม่มี 203/EXEC
- ไม่มี app server ใน greeter (`loginctl` / journal)

---

## 6) ปัญหาอื่นที่พบใน TMOSa (นอกเรื่อง Plymouth)

| # | ปัญหา | หลักฐาน | ระดับ |
|---|---|---|---|
| 1 | app server ทุกตัวสตาร์ทใน greeter และจองพอร์ต ทำให้ user login แล้วพัง | `EADDRINUSE 8650`, `Failed with result 'exit-code'` | สูง |
| 2 | `ExecStopPost` ชี้ไฟล์ผิด | `Unable to locate executable '/usr/libexec/tmos/tmos-app-server-stopped'` | กลาง |
| 3 | TMS ต้องมี `WAYLAND_DISPLAY` แต่ไม่มีตอน start | `TMS failed to start ... WAYLAND_DISPLAY is not set` ×9 | กลาง |
| 4 | firmware Wi-Fi ถูก prune (`wifi_support=off`) | `rtw88/rtw8821c_fw.bin failed -2` | ตาม policy |
| 5 | firmware SOF audio ถูก prune | `sof_probe_work failed err: -2` | กลาง (เสียงอาจไม่ทำงาน) |
| 6 | `fsck` 11.4s เพราะปิดเครื่องไม่สะอาด | `TMOS: recovering journal` | ไม่ใช่บั๊ก |
| 7 | `tmos-first-boot-test` ทำงานช่วง boot (ครั้งแรก) | 16.6→23.2s | ต่ำ (ครั้งเดียว) |

> ข้อ 1–3 จะแก้ในรอบนี้ด้วย เพราะช่วยให้ GDM ขึ้นเร็วและ login ไม่พัง
> ข้อ 4–5 ต้องตัดสินใจ policy: ถ้าต้องการ Wi-Fi/เสียงบน N100 ต้องเก็บ `rtw88/` และ `sof*`
> (ปัจจุบัน `prune-firmware.sh` ลบทั้งคู่เมื่อ `wifi_support=off`)

---

## 7) ไฟล์ที่จะแก้

- `build/generate-branding.cjs` — สร้าง `boot/grub2/tmos-grub.png`
- `runtime/config/install/gnome.sh` — เพิ่ม `GRUB_BACKGROUND`, timeout
- `runtime/config/initrd-overlay/usr/libexec/tt-install-target` — GRUB background,
  firmware family, `console=tty0`, ตรวจ initramfs
- `build/prune-firmware.sh` — family whitelist
- `build/build-initramfs.sh` — เรียก prune แบบ `both`
- `runtime/config/gnome/etc/systemd/user/tmos-tm*-server.service` — condition/helper/TMS env
- `tests/test-prune-firmware.sh`, `tests/test-mesa-scripts.cjs` — อัปเดตความคาดหวัง
- `build/verify-usb.sh` — ตรวจ firmware/ขนาด/ไม่มี VM GPU

## 8) Rollback

- เก็บไฟล์เดิมไว้ที่ `/tmp/opencode/plymouth-backup-<timestamp>/`
- ถ้า GRUB background มีปัญหา: ลบ `GRUB_BACKGROUND` แล้ว `grub2-mkconfig`
  (ไม่กระทบการ boot)
- ถ้า firmware prune พลาด: คืนไฟล์จาก `linux-firmware` RPM
  (`dnf reinstall linux-firmware amd-gpu-firmware intel-gpu-firmware`)
- unit files: คืนจาก backup แล้ว `systemctl --user daemon-reload`

---

## 9) ลำดับงาน

1. เขียนเอกสารนี้ (เสร็จ)
2. แก้ GRUB background + branding generator
3. แก้ prune-firmware + installer/initramfs + verification
4. แก้ user units (greeter/TMS/helper)
5. อัปเดต tests + preflight
6. build image ใหม่
7. ตรวจ image/initramfs/repo ตามข้อ 5.1
8. ให้ผู้ใช้ทดสอบบน N100 + RX 6600 จริงตามข้อ 5.2–5.3
---

## 10) งานเพิ่ม: TMB พิม URL ต้องเริ่มด้วย https://

ข้อกำหนด: เมื่อผู้ใช้พิมพ์ URL ที่ไม่มี scheme ในช่อง address/search ของ TMB
ต้องตีความเป็น `https://` ตั้งแต่ต้น (ไม่ใช่เริ่ม `http://` แล้วค่อย Upgrade)

แก้ที่ `App/TMA/scripts/patch-tmb-source.cjs` ฟังก์ชัน `patchHttps`:

1. `components/omnibox/common/omnibox_features.cc`
   - เปิด `kDefaultTypedNavigationsToHttps` เป็น `FEATURE_ENABLED_BY_DEFAULT`
   - คง fallback เดิม (ถ้า HTTPS ใช้งานไม่ได้จริง ๆ จึงไป HTTP)
2. `components/url_formatter/url_fixer.cc`
   - เปลี่ยน default scheme ของข้อความที่ไม่มี scheme:
     `scheme = url::kHttpScheme;` → `scheme = url::kHttpsScheme;`
   - ทำให้ URL ที่ omnibox สร้าง (what-you-typed match) เป็น `https://host/`
     ตั้งแต่ก่อนเริ่ม navigation
3. เพิ่ม test `tests/test-tmb-https-default.cjs` และใส่ใน `build/preflight-tests.sh`

ผล: พิม `example.com` → `https://example.com/` (ไม่ใช่ `http://`)
และถ้าเว็บไม่รองรับ HTTPS จะ fallback ตามพฤติกรรมเดิม

> ต้อง build/package TMB ใหม่ (`App/TMA/scripts/build_tmb.sh` + `package_tmb.sh`)
> เพื่อให้ binary ที่ติดตั้งมี patch นี้ — ตัว patch ถูก apply ลง Chromium checkout แล้ว


---

## 11) สถานะการลงมือ (2026-11-22 17:20)

| งาน | สถานะ | ไฟล์ |
|---|---|---|
| GRUB background โลโก้ TMOS | ทำแล้ว | `build/generate-branding.cjs`, `runtime/config/install/gnome.sh`, `runtime/config/initrd-overlay/usr/libexec/tt-install-target` |
| GRUB timeout 1 + hidden + `console=tty0` | ทำแล้ว | `tt-install-target` |
| prune firmware เฉพาะ adlp / navi23 | ทำแล้ว | `build/prune-firmware.sh` |
| live initramfs ใช้ family `both` | ทำแล้ว | `build/build-initramfs.sh` |
| ตรวจ firmware ใน initramfs ที่ติดตั้ง | ทำแล้ว | `tt-install-target` |
| ตรวจ firmware ใน live image | ทำแล้ว | `build/verify-usb.sh` |
| ตัด app server ออกจาก greeter | ทำแล้ว | `runtime/config/gnome/etc/systemd/user/tmos-*-server.service` |
| แก้ path `ExecStopPost` | ทำแล้ว | หน่วยเดียวกัน |
| TMS `WAYLAND_DISPLAY` | ทำแล้ว | `tmos-tms-server.service` |
| TMB default https:// | patch แล้ว + test | `App/TMA/scripts/patch-tmb-source.cjs`, `tests/test-tmb-https-default.cjs` |
| preflight | ผ่าน (`exit=0`, 143 tests) | — |
| build image ใหม่ | กำลังรัน (PID 297163) | `/tmp/opencode/build-final10.log` |
| ติดตั้ง/ตรวจ target | รอ build เสร็จ | — |
| build/package TMB | รอ build image เสร็จ (กัน RAM/CPU ชนกัน) | — |

### ผลทดสอบ prune firmware (จาก firmware จริงของ live image)

| policy | ขนาดก่อน | ขนาดหลัง | ไฟล์ที่ต้องมี |
|---|---|---|---|
| `adlp` (N100) | 43 MB | **4.4 MB** | `adlp_dmc.bin.xz`, `tgl_guc_70.bin.xz`, `tgl_huc.bin.xz` ✓ |
| `navi23` (RX 6600) | 43 MB | **4.8 MB** | `dimgrey_cavefish_ce.bin.xz`, `beige_goby_dmcub.bin.xz` ✓ |
| `both` (live) | 43 MB | **6.0 MB** | ทั้งสองชุด + ไม่มี `xe/` ✓ |

คาดว่า initramfs ที่ติดตั้งจะลดจาก ~52 MB (Intel) / ~79 MB (AMD)
เหลือ ~44 MB / ~55 MB และ live initramfs จาก 88 MB เหลือ ~55 MB

### หมายเหตุ build 10 → 11

- build 10 (PID 297163) ผ่านถึงขั้น 17/20 แต่ fail ที่ 18/20 `verify-usb`
  เพราะ path ตรวจ branding ผิด:
  `repo/branding/boot/grub2/tmos-grub.png`
  ทั้งที่ branding tree อยู่ใต้
  `repo/branding/usr/share/tmos/branding/boot/grub2/tmos-grub.png`
- แก้ path ใน `build/verify-usb.sh` แล้ว
- เพิ่ม post-prune ของ live initramfs เป็น family `both`
  (`build/prune-initramfs-firmware.sh`) เพื่อบังคับ whitelist แม้ dracut
  จะหยิบ firmware จาก host เพิ่ม
- build 11 (PID 329845) กำลังรัน

---

## 12) งานเพิ่ม: Server profile รองรับ Intel i5 gen 3 (Ivy Bridge)

- Server profile ยังเป็น **console-only** (ไม่ลง Mesa/VA-API/GNOME)
- **ไม่ force i915 เข้า initramfs** — live USB และเครื่องที่ติดตั้งแล้วใช้
  tty + simpledrm/efifb ในการบูต/console; หลัง mount root เคอร์เนลโหลด
  `i915` จาก `/usr/lib/modules` เอง
- Ivy Bridge ไม่ต้องใช้ GPU firmware จึงไม่ต้องแก้ firmware prune
- ไม่แตะ GPU policy ของ GNOME (N100/RX6600)
- เพิ่ม test `tests/test-server-i5-support.cjs` ใน preflight
- ข้อจำกัดเดิม: installer ยังต้องใช้ UEFI

### 12.1) Live media เป็น TTY-only จริง

- live initramfs: ไม่มี GPU firmware/driver
- live root: prune GPU firmware + `gpu-policy/live` blacklist `amdgpu`/`i915`
- `detect_install_gpu()` เปลี่ยนไปอ่าน PCI class/vendor
  (`/sys/bus/pci/devices`) จึง detect ได้โดยไม่ต้องโหลด driver
- `tt-wait-display` ไม่รอ native DRM driver แล้ว (tty พร้อมใช้ทันที)
- firmware ของ GPU ยังถูกติดตั้งลง target จาก RPM payload ตามปกติ

### 12.2) Live media offline + ไม่มีเสียง/เน็ตเช็ค

- `installer/src/main.c`: ลบ `attempt_wired_dhcp()`/`nmcli`/Wired network
  และเปลี่ยน label เป็น `(offline)`
- `tt-installer.service`: ไม่มี `NetworkManager`/`tt-live-hardware-ready`
- `build/build-live-root.sh`: ไม่ติดตั้ง NetworkManager config/enable
  และลบ `kernel/sound`, `drivers/soundwire`, `intel/sof*` ออกจาก live root
- live initramfs: `--omit-drivers` มี `snd snd_hda_intel snd_usb_audio`
- target ที่ติดตั้งยังมี audio/NetworkManager ตาม profile

### 12.3) Target audio: standard + Intel SOF test option

- GNOME Intel target: `alsa-sof-firmware` + `alsa-ucm` + PipeWire/WirePlumber
- Installer step `SOF audio firmware` (Intel GNOME only):
  - `Keep (standard)` default
  - `Remove (test)` removes SOF firmware/package after install, keeps PipeWire/ALSA
- AMD target: HDA/HDMI + PipeWire; no SOF needed
- Live media remains audio-free (TTY/offline)

### 12.4) Live USB = simpledrm only

- live initramfs: `--omit-drivers` ตัด `amdgpu/i915/xe/nouveau/radeon/...`
  และ `--force-drivers simpledrm`
- live root: ลบ `kernel/drivers/gpu/drm/{amd,i915,xe,nouveau,radeon,ast,
  mgag200,udl,gud,vgem,virtio,qxl,vmwgfx,vboxvideo,hyperv,vkms,cisrus,gma500}`
  เหลือเฉพาะ `simpledrm` (built-in, ไม่มีไฟล์ .ko)
- `verify-usb.sh` บังคับว่า live root ต้องไม่มี native/VM GPU driver
  และยอมรับ `simpledrm` แบบ built-in
- เหตุผล: live installer เป็น TTY/offline ใช้ framebuffer พอ; target
  ยังติดตั้ง GPU driver/firmware ตามเครื่องจริง

### 12.5) Target จอดำก่อน Plymouth

- target initramfs: `--force-drivers "simpledrm <amdgpu|i915>"` เพื่อให้มี
  framebuffer ก่อน native DRM driver โหลด
- GRUB: `GRUB_BACKGROUND=/boot/grub2/tmos-grub.png`, `GRUB_TIMEOUT=0`,
  `console=tty0`, `gfxpayload=keep`; เติม `GRUB_BACKGROUND` หลัง `gnome.sh`
  เขียน `/etc/default/grub` ทับ แล้วจึงรัน `grub2-mkconfig` ครั้งสุดท้าย

### 12.6) Root cause: AMD install firmware step FAIL

- อาการ: `Keeping firmware for amd graphics and wired LAN` FAIL 44%
- log: `AMD RX 6600 firmware (dimgrey_cavefish) is missing after firmware pruning.`
- สาเหตุจริง: `[[ -e $target/usr/lib/firmware/amdgpu/dimgrey_cavefish_ce.bin* ]]`
  ไม่ expand glob ภายใน `[[ ]]` จึงทดสอบชื่อ literal ที่มี `*` และ fail
  ทั้งที่ไฟล์ `.bin.xz` อยู่ครบ (พิสูจน์ซ้ำได้: `compgen -G` pass, `[[ -e ...* ]]` fail)
- แก้: เพิ่ม `firmware_present()` ที่ใช้ `compgen -G` และใช้กับทั้ง
  AMD (dimgrey) และ Intel (adlp_dmc, tgl_guc_70, tgl_huc)
- แก้ EXIT trap ที่ถูกเขียนทับ: `copy_installer_log_on_exit` ถูก `cleanup`
  ทับ ทำให้ไม่มี log; ตอนนี้ `cleanup` เขียนทั้ง `tmos-installer.log`
  และ (เมื่อ fail) `tmos-install-error.log`

### 12.7) GDM สามจุดก่อน prompt

- ซ่อน `prompt._spinner` และเพิ่มการซ่อน/ทำลาย `dialog._spinner`
  (`LoginDialog`) พร้อม override `startSpinning`/`stopSpinning`
- Plymouth ตอน shutdown ไม่ถูกกระทบ (คนละส่วน)

### 12.8) Root cause: live Plymouth ไม่แสดง logo (แก้ที่ `UseSimpledrm`)

Plymouth 26 (Fedora 45) **ไม่ใช้ SimpleDRM ทันที**:

```c
if (!manager->device_timeout_elapsed &&
    !verify_drm_device (manager, device)) {
        ply_trace ("ignoring since we only handle SimpleDRM devices after timeout");
        return false;
}
```

- live initramfs มีแต่ `simpledrm` (built-in) ไม่มี `amdgpu/i915`
- plymouth จึงรอ `DeviceTimeout=8` วินาที ก่อนจะยอมใช้ simpledrm
- live boot ถึง `plymouth-quit` ภายใน ~6 วินาที → `on_show_splash: no displays available`
  → ไม่มี logo ตอน boot
- ตอน shutdown plymouthd ไม่ได้ถูกจำกัดด้วย boot timeout แบบเดียวกัน จึงเห็น logo

แก้:
- live: `UseSimpledrm=1` ใน
  `runtime/config/initrd-overlay/etc/plymouth/plymouthd.conf`,
  `runtime/config/live-root/etc/plymouth/plymouthd.conf`,
  `runtime/config/initrd-overlay/usr/share/plymouth/plymouthd.defaults`
- target ที่ติดตั้ง: `UseSimpledrmNoLuks=1` (ไม่มี LUKS) เพื่อให้ logo ขึ้นทันที
  บน simpledrm แล้ว plymouth สลับไป native DRM (`amdgpu`/`i915`) เมื่อพร้อม
- พิสูจน์แล้วด้วย QEMU: ใส่ overlay `UseSimpledrm=1` ใน initramfs ของ live image
  แล้ว boot → เห็น TMOS mark ตอน boot (ก่อนหน้านี้มีแต่ TianoCore → TTY)

### 12.9) Remove SOF (test) ต้องเก็บ ALSA UCM

- เดิม `packages+=(alsa-sof-firmware alsa-ucm)` ถูกข้ามทั้งคู่เมื่อเลือก Remove
  ทำให้ target ไม่มี `/usr/share/alsa/ucm2` (audio config หาย ไม่ใช่แค่ SOF)
- แก้: ติดตั้ง `alsa-ucm` เสมอ, ติดตั้ง `alsa-sof-firmware` เฉพาะ Keep
- test option ยังลบ SOF firmware/package หลังติดตั้ง แต่ PipeWire/ALSA/UCM อยู่ครบ

### 12.10) เพิ่มตัวเลือก VM GPU

- Installer GPU step: `1) AMD`, `2) Intel N100`, `3) VM (virtual GPU)`
- ตรวจจับอัตโนมัติจาก PCI vendor: `0x1234` QEMU stdvga/bochs,
  `0x1af4` virtio-gpu, `0x1b36` QXL, `0x15ad` VMware, `0x80ee` VirtualBox
- Target:
  - GPU firmware policy = `none` (ลบ `amdgpu`/`i915`/`xe` ทั้งหมด)
  - initramfs force-drivers = `simpledrm virtio_gpu bochs vmwgfx`
  - dracut omit native GPUs (`amdgpu i915 xe ...`) แต่เก็บ hypervisor DRM
  - Mesa ใช้ `tmos-amd-mesa` (llvmpipe) เพราะไม่มี vendor GPU
- ใช้สำหรับทดสอบ Plymouth บน target ใน QEMU โดยไม่ต้องมี passthrough GPU
