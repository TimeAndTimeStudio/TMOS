# แผนงาน: Progress ละเอียดทุกขั้น + UI TMB/TML

วันที่: 2026-11-14
สถานะ: **ลงมือแล้ว (2026-11-14)** — A/B/C/D ตามหัวข้อ; เหลือ calibrate weight จาก build รอบจริง
ขอบเขต: 4 งาน

- **A. build 20 stages** — ทุกขั้นต้องมี %/ตัวนับที่ละเอียด, ขั้นที่ไม่มี % ให้คำนวณจาก log
- **B. tt-installer** — แสดง progress ละเอียดแบบเดียวกับ build
- **C. TMB** — หน้า `tmb://settings/allowedPorts` กล่องชิดขอบล่าง + สีไม่ตรงหน้าตั้งค่า, และหน้า `tmb://settings/tmbPages` ต้องเปลี่ยนสีพื้นหลัง
- **D. TML** — กล่องแจ้งเตือน margin ด้านข้าง/ด้านล่างไม่เท่ากัน

---

## 1. อาการที่รายงาน และหลักฐานในโค้ด

| อาการ | หลักฐาน |
|---|---|
| `11/20 Intel Mesa 0% RUN` ค้างนาน | `build/build-intel-mesa.sh` ไม่เรียก `tma_progress_phase/update/tma_tool_progress` เลย (0 จุด) จึงไม่มี phase ให้ stage คำนวณ % — stage % = 0 จนจบ |
| `17/20 Assemble USB image` 3% → 7% ช้า | `build/build-usb.sh:22-25` ให้น้ำหนัก `usb-prepare 20 / usb-compress 30 / usb-image 30 / usb-checksum 20`; `usb-prepare` เป็น counter แค่ 20 milestone (`usb_prepare_step`, L41-44) แต่ระหว่าง milestone มีงานหนักต่อเนื่อง (copy payload ~1.5 GB, `createrepo_c` 1,340 แพ็กเกจ, branding/apps) → เลขกระโดดทีละ 1%/5% ห่างกันเป็นนาที |
| `Installing the base system` มี % ละเอียด แต่ขั้นอื่นค้าง 0% | `tt-install-target` มี phase ให้เฉพาะ dnf (`emit_phase dnf-*`, L242-245) และ GNOME (`L909-920`); ขั้นอื่น emit แค่ `commands` phase ผ่าน `set_step_plan/complete_step_task` (L116-129) ซึ่งเป็น 1 task = 0→100% |
| TMB กล่องชิดขอบล่าง | `App/TMA/assets/tmb/settings_pages.html:3` — `.tmb-custom-page { margin: 20px auto; padding: 24px; }` และไม่มี scroll container/ระยะล่างเพิ่ม; สีพื้น `#202126` hardcode |
| TMB `tmb://settings/tmbPages` สีพื้นหลังไม่ถูกต้อง | `#tmbPages` (L23) ใช้คลาส `.tmb-custom-page` ร่วมกับหน้าอื่น จึงได้พื้น hardcode `#202126` และไม่ตรงกับ surface ของหน้า Settings |
| TML toast margin ไม่เท่า | `App/TML/web/css/style.css:582-590` — `.toast-host { right: 18px; bottom: 42px; }` |

### สถิติการ emit progress ของ guest scripts (ปัจจุบัน)

| script | จำนวนจุด emit |
|---|---|
| build-intel-mesa.sh, build-libva.sh | **0** |
| build-*-rpm.sh (amd/intel mesa, intel-media, ffmpeg, gcr, logos, tms-kms, gnome-keyring) | **0** |
| build-amd-media-stack.sh, build-intel-media-stack.sh | 0 / 3 |
| collect-rpms.sh | 2 |
| build-plymouth-script-plugin.sh | 5 |
| build-initramfs.sh | 7 |
| resolve-packages.sh | 8 |
| build-usb.sh | 8 |
| build-live-root.sh | 10 |
| verify-usb.sh | 10 |
| build-amd-mesa.sh | 14 |
| install-dep-ffmpeg.sh | 10 |

→ 8 จาก 14 guest stages แทบไม่มีข้อมูลให้ UI ขยับ

---

## 2. หลักการออกแบบ

1. **ทุก phase ต้องมีตัวนับจากงานจริง** ไม่ใช้ % ตามเวลาแบบเดา
2. เลือกตัวนับตามธรรมชาติของงาน: bytes / items / percent / บรรทัด log
3. **phase ต้องสั้น** เป้าหมาย ≤ 30–60 วินาทีต่อ phase เพื่อไม่ให้ค้างที่เลขเดิมนาน
4. **weight ของ phase = สัดส่วนเวลาจริง** และต้องเก็บเวลาเพื่อ calibrate รอบถัดไป
5. **monotonic**: % ห้ามถอยหลัง; clamp ไว้ 99% จนคำสั่งจบจริง
6. **native (C) กับ guest (bash) parser ต้องรองรับชุดเดียวกัน** และมี test เทียบคู่กัน
7. ถ้าจำเป็นต้องมี smoothing ให้ทำเฉพาะ "ระหว่าง event จริงสองตัว" และไม่เกิน event ถัดไป (ไม่ใช่ ramp ตามเวลา)

---

## 3. งาน A — build 20 stages

### A1. ตัวนับ/parser ที่ต้องเพิ่ม

| ตัวนับ | ใช้กับ | แหล่งข้อมูล | ฝั่ง native | ฝั่ง guest |
|---|---|---|---|---|
| `bytes` | copy/tar/dd/curl | ขนาดไฟล์ปลายทาง หรือ output ที่รายงาน byte | `build/tmos-cli.c` (`parse_progress_line`, L1619+) | `_tma_guest_parse_line` (`App/TMA/scripts/tma_ui.sh:186-320`) |
| `items` | ไฟล์/แพ็กเกจ/RPM | นับล่วงหน้าด้วย `find | wc -l` หรือ `ls | wc -l` | มีแล้ว (L1748) | มีแล้ว |
| `percent` | โปรแกรมที่พิมพ์ % | `[ 42%]` / `42%` | มีแล้ว | มีแล้ว |
| `ninja` / `meson` | mesa, libva, media stack | `[123/456] Building ...` | มีแล้ว (L1672) | มีแล้ว |
| `dnf5` / `dnf5-packages` | resolve, base install | `[n/N] Total 42%` | มีแล้ว (L1815) | มีแล้ว |
| `squashfs-info` | mksquashfs | `file /...` | มีแล้ว (L1849) | มีแล้ว |
| `rpmbuild` **(ใหม่)** | build-*-rpm.sh | `Executing(%prep)`, `Processing files:` | เพิ่ม | เพิ่ม |
| `dracut` **(ใหม่)** | initramfs, install เข้าเครื่อง | `*** Including module: ...` | เพิ่ม | เพิ่ม |
| `relabel` **(ใหม่)** | SELinux relabel | บรรทัดต่อไฟล์ (หรือ poll จำนวนไฟล์) | เพิ่ม | เพิ่ม |
| `copy` **(ใหม่)** | `cp -a`/`tar x` ต้นไม้ใหญ่ | `cp -av`/`tar -v` นับบรรทัด | เพิ่ม | เพิ่ม |
| `count` | milestone แบบมีขอบเขตชัด | ตัวเลข N/M | มีแล้ว | มีแล้ว |

**helper ฝั่ง bash ที่ควรมี** (เพิ่มใน `App/TMA/scripts/tma_ui.sh`)

```bash
tma_copy_progress <phase> <label> <src> <dst>      # bytes: poll ขนาดปลายทางระหว่าง cp/tar
tma_items_progress <phase> <label> -- cmd...       # items: pre-count + นับ log
tma_phase_timing <phase>                            # บันทึก started/ended ลง metadata
```
> ต้อง mirror พฤติกรรมเดียวกันใน `_tma_guest_run_command` เพื่อให้ relay ใน VM ได้ผลเหมือน host

### A2. ตาราง 20 stages: ปัจจุบัน → แผน

| # | Stage | Script | ปัจจุบัน | แผน (phase / weight / parser) |
|---|---|---|---|---|
| 1/20 | Prepare host QEMU tools | `run-qemu-build.sh` | counter 2 steps | นับ tool ที่ตรวจ (items) + dnf install (dnf5) |
| 2/20 | Verify Fedora Cloud image | `run-qemu-build.sh` | ไม่มี % | download bytes (`curl -w %{size_download}`), sha256 bytes |
| 3/20 | Prepare KVM build VM | `run-qemu-build.sh` | 5 milestones | คง milestone + cloud-init/ssh log-derived + `dnf makecache` (dnf5) |
| 4/20 | Copy build inputs | `run-qemu-build.sh` | ไม่มี % | tar/cp bytes + จำนวนไฟล์ |
| 5/20 | Build environment preflight | `check-host.sh` | ไม่มี % | items = จำนวน check ที่รัน |
| 6/20 | Run pre-build checks | `preflight-tests.sh` | ไม่มี % | items = จำนวน test (4) |
| 7/20 | Build DRM libva | `build-libva.sh` | **0** | meson setup 5 / ninja 85 / install 10 (`ninja`) |
| 8/20 | Intel VA drivers | `build-intel-media-stack.sh` + `build-intel-media-rpm.sh` | 3 / 0 | ninja + `rpmbuild` 5 phase |
| 9/20 | FFmpeg dependencies | `install-dep-ffmpeg.sh` | 10 จุด | เพิ่ม dnf download/install + source clone (`git`) |
| 10/20 | AMD Mesa | `build-amd-mesa.sh` + rpm + media stack | 14 / 0 / 0 | ninja + `rpmbuild` |
| 11/20 | **Intel Mesa** ★ | `build-intel-mesa.sh` | **0** | setup 5 / compile 85 / install 10 (`meson`+`ninja`) |
| 12/20 | Resolve installer RPMs | `resolve-packages.sh` | dnf5 URL + download | เพิ่ม per-manifest counter + live-subset items |
| 13/20 | RPM checksums | `collect-rpms.sh` | 2 | items = จำนวน RPM + bytes |
| 14/20 | Build Plymouth script plugin | `build-plymouth-script-plugin.sh` | 5 | compile (`percent`) + sha256 ของ .so |
| 15/20 | Build initramfs | `build-initramfs.sh` | 7 | `dracut` (module count) + copy/verify phases |
| 16/20 | Compress live root | `build-live-root.sh` | squashfs-info | เพิ่ม copy/verify (items/bytes) |
| 17/20 | **Assemble USB image** ★ | `build-usb.sh` | 20/30/30/20, prepare counter | แตก prepare เป็น sub-phase (copy payload bytes, repo metadata items, branding/apps files) + re-weight ตามเวลาจริง |
| 18/20 | Verify USB image | `verify-usb.sh` | 10 จุด | เพิ่ม bytes/items ต่อ artifact (media.squashfs, initramfs, RPM payload) |
| 19/20 | Verify returned image | `run-qemu-build.sh` | ไม่มี % | sha256 bytes + partition checks (items) |
| 20/20 | Publish release image | `run-qemu-build.sh` | ไม่มี % | copy/rename bytes + checksum bytes |

### A3. งานแก้ต่อไฟล์ (สรุป)

- `App/TMA/scripts/tma_ui.sh`
  - เพิ่ม parser `rpmbuild`, `dracut`, `relabel`, `copy`, `bytes`
  - เพิ่ม helper `tma_copy_progress`, `tma_items_progress`
  - บันทึกเวลาเริ่ม/จบของ phase (ใช้ calibrate weight)
- `build/tmos-cli.c`
  - เพิ่ม kind ของ parser ชุดเดียวกับ bash (L1619+)
  - เพิ่ม throughput/ETA ต่อ phase (ถ้าต้องการแสดง)
- `build/build-intel-mesa.sh` (L75-81)
  - ครอบ `meson setup` / `ninja -C build` / `meson install` ด้วย `tma_tool_progress ... ninja`
- `build/build-libva.sh`, `build/build-amd-mesa.sh`, `build/build-intel-media-stack.sh`
  - ใช้ `ninja` parser แบบเดียวกัน
- `build/build-*-rpm.sh` (7 ไฟล์)
  - แตก phase: prep / build / install / files / checksum + `rpmbuild` parser
- `build/build-usb.sh`
  - แตก `usb-prepare` (L41-44, 20 จุด) เป็น sub-phase:
    - payload copy (bytes)
    - repo metadata: `createrepo_c` (items = จำนวน RPM)
    - branding/apps/steam/scrcpy (items)
    - policy/no-swap/no-mdns (items)
  - ปรับ weight ใหม่หลังวัดเวลาจริง (เริ่มต้น: prepare 15 / compress 35 / image 30 / checksum 20)
- `build/build-initramfs.sh`
  - `dracut` parser: pre-count `*** Including module:` (หรือ `dracut --list-modules`)
- `build/collect-rpms.sh`
  - items = จำนวน RPM, bytes ของ manifest/checksums
- `build/verify-usb.sh`
  - เพิ่มตัวนับต่อ artifact + bytes ของ media.squashfs
- `build/run-qemu-build.sh`
  - stages 1,2,4,19,20: เพิ่ม counter/bytes ตามตาราง A2
- `build/check-host.sh`, `build/preflight-tests.sh`
  - items = จำนวน check/test

### A4. การ calibrate weight

- เพิ่ม field `started_at` / `ended_at` ต่อ phase ใน metadata (จาก event timestamp)
- หลัง build 2 รอบ ใช้สัดส่วนเวลาจริงตั้ง weight
- เป้าหมาย: phase ที่ยาวสุดไม่ควรเกิน ~35–40% ของ stage และไม่ควรมีช่วงเงียบ > 30 วิ

---

## 4. งาน B — tt-installer

### B1. ของที่มีอยู่

- Protocol: `emit_plan_stage`, `emit_phase(weight)`, `emit_progress(completed,total,unit,source)` (`tt-install-target:57-129`)
- C UI: รองรับหลาย phase ต่อ step + ถ่วงน้ำหนักแล้ว (`installer/src/main.c:153-200`)
- `run_tool` parse dnf ได้ (`tt-install-dnf-progress.sh`)
- ปัญหา: step ส่วนใหญ่มีแค่ `commands` phase (1 task) → งานเดี่ยวยาว ๆ ค้าง 0%

### B2. สิ่งที่ต้องเพิ่ม

1. shell wrapper ฝั่ง installer (คล้าย `tma_tool_progress`):

```bash
install_tool_progress <phase_id> <label> <parser> <unit> <total> -- cmd...
```

2. parser ที่ต้องรองรับ: `percent`, `items`, `bytes`, `dnf5` (มี), `dracut`, `copy`, `relabel`, `tar-v`
3. helper สำหรับงานเดี่ยว:
   - **dracut**: `dracut --list-modules | wc -l` เป็น total, นับ `*** Including module:`
   - **SELinux relabel**: pre-count `find / -xdev | wc -l` แล้วนับความคืบหน้า (หรือ parse `setfiles -v`)
   - **copy ต้นไม้ใหญ่** (media/apps/branding/gnome): `find | wc -l` + `cp -av`/`tar -v` นับบรรทัด
   - **chroot scripts** (`tmos-apply-branding`, `tmos-remove-mdns`): นับไฟล์ที่แตะ
4. C UI:
   - แสดงชื่อ phase ปัจจุบัน + % ใต้ step ที่ RUN (เช่น `dnf download 62%`, `dracut 14/58 modules`)
   - overall % ใช้ weight ต่อ step (ไม่ใช่จำนวน step เท่ากัน) เพื่อให้สะท้อนเวลาจริง
5. รักษา `set_step_plan` ให้ตรงจำนวน task จริง (เช่น กรณี getty enable ที่เพิ่งเพิ่ม 4→5)

### B3. ตาราง step ของ installer (minimal profile)

| Step | ปัจจุบัน | แผน |
|---|---|---|
| Checking graphics stack | tasks + rpm checks | items (5 RPM checks) |
| Checking Fedora repositories | tasks | items |
| Partitioning | 7 tasks | items ต่อพาร์ทิชัน + `parted` |
| Formatting | 4 tasks | items ต่อ mkfs |
| Installing base system | dnf download/transaction ✅ | เพิ่ม post-check items |
| Configuring Plymouth | 1 task | items = ไฟล์ theme ที่ copy |
| Creating user account | 3-4 tasks | คงเดิม |
| Graphics/media stack | 5 tasks | rpm -q items + scrcpy copy (files/bytes) |
| GNOME profile | dnf phases ✅ | เพิ่ม copy tree (items) |
| System SSH packages | tasks | dnf remove (dnf5) |
| Firmware prune | 1 task | items = ไฟล์ firmware |
| Wi-Fi policy | 1 task | items |
| Applying system config | 5 tasks | branding/mdns scripts (items), getty enable |
| First-boot diagnostics | tasks | items + sha256 check |
| Boot target | tasks | grub/efibootmgr counters |
| initramfs + UEFI | 2 tasks | **dracut parser + relabel parser + grub/efibootmgr** (ตัวใหญ่สุด) |
| Installation complete | 1 | — |

---

## 5. งาน C — TMB settings pages (`allowedPorts` + `tmbPages`)

ไฟล์: `App/TMA/assets/tmb/settings_pages.html`

### ปัญหา
- `.tmb-custom-page` (L3) ใช้ `margin: 20px auto; padding: 24px` และไม่มี scroll container
- เมื่อ `#tmbPortExceptions` มีรายการเยอะ กล่องจะยาวจนชิดขอบล่างของ view
- พื้นหลัง hardcode `#202126` ไม่ตรงกับ card ของหน้า Settings
- `#tmbPages` (L23) ใช้คลาสเดียวกัน จึงได้พื้นหลังผิดไปด้วย

### C1. หน้า `allowedPorts` — ระยะขอบ/scroll
1. ครอบเนื้อหาด้วย container ที่ scroll ได้:

```css
.tmb-custom-page {
  margin: 20px auto 40px;      /* เว้นล่างชัดเจน */
  padding: 24px 24px 32px;
  background: var(--cr-card-background-color, #202124);
  border: 1px solid var(--cr-separator-color, #585960);
  border-radius: 8px;
  max-height: calc(100vh - 120px);
  overflow-y: auto;
  scrollbar-gutter: stable;
}
#tmbPortExceptions { margin: 16px 0 8px; }
#tmbPortExceptions li:last-child { margin-bottom: 8px; }
```

2. ใช้สี token เดียวกับหน้า Settings (`--cr-card-background-color`, `--cr-primary-text-color`, `--cr-secondary-text-color`) แทน hex — **ต้องตรวจชื่อ token จริงจาก stylesheet ของ Chrome Settings ก่อนลงมือ** แล้วค่อย pin ชื่อที่ใช้ได้
3. เว้นระยะระหว่างฟอร์มกับรายการ (`margin-top: 24px` ที่ `#tmbPortForm`) และระยะล่างของรายการ
4. คง idempotent patch ใน `App/TMA/scripts/port_policy_tmb.sh` (patch_block เดิม)
5. ทดสอบ: patch ซ้ำไม่เปลี่ยนไฟล์ + CSS มี token + เปิดด้วยรายการ 30 แถวแล้วมีระยะล่าง ≥ 24px

### C2. หน้า `tmbPages` — เปลี่ยนสีพื้นหลัง

ปัจจุบัน `#tmbPages` (L23) ใช้คลาส `.tmb-custom-page` ร่วมกับหน้าอื่น จึงได้พื้นหลัง hardcode `#202126` และไม่ตรงกับ surface ของหน้า Settings

แนวทาง:
1. เปลี่ยนพื้นหลังของ custom pages ทั้งชุดให้ใช้ token เดียวกับหน้า Settings (จากข้อ C1) — จะแก้ `#tmbPages` ไปพร้อมกันโดยอัตโนมัติ
2. ถ้าต้องการให้ `tmbPages` ต่างจากหน้าอื่น ให้ override เฉพาะหน้า ไม่ใช้ hex:

```css
#tmbPages {
  background: var(--cr-card-background-color, #202124);
  border-color: var(--cr-separator-color, #585960);
}
```

3. ตรวจ contrast ของลิงก์ (`#ff7818`) และหัวข้อ (`#eeeef0`) บนพื้นใหม่; ถ้าพื้นใหม่สว่างขึ้นให้เปลี่ยนลิงก์เป็น token `--cr-link-color` หรือสีที่ผ่าน contrast ≥ 4.5:1
4. รักษา idempotency ของ `patch_block` ใน `App/TMA/scripts/port_policy_tmb.sh`
5. ทดสอบ: เปิด `tmb://settings/tmbPages` แล้วพื้นหลังตรงกับหน้า Settings (เทียบสีที่ screenshot/ดีไซน์) และลิงก์อ่านได้ชัด

---

## 6. งาน D — TML notification margin

ไฟล์: `App/TML/web/css/style.css` (L580-610)

```css
:root { --toast-margin: 24px; }
.toast-host {
  position: fixed;
  right: var(--toast-margin);
  bottom: var(--toast-margin);   /* เท่ากับด้านข้าง */
  ...
}
```

- ระยะขวา = ล่าง = 24px
- คง `gap: 8px`, `max-width: 360px`
- เพิ่ม test ตรวจ CSS ว่า `right` และ `bottom` ใช้ค่าเดียวกัน
- ตรวจด้วยการเปิดหน้า TML แล้วยิง toast หลายอัน

---

## 7. ลำดับลงมือ (ประมาณการ)

1. **A1/A3 (parser + helper + tests)** — ครึ่งวัน: เพิ่ม kind ใหม่ทั้ง native/guest + unit tests
2. **A2 guest scripts** — 1 วัน: mesa/libva/rpm/initramfs/usb
3. **A2 host stages 1-4, 19-20** — ครึ่งวัน
4. **B (installer)** — 1 วัน: wrapper + ตาราง phase + C UI + ทดสอบใน QEMU
5. **C (TMB) + D (TML)** — ครึ่งวัน
6. **รอบ build จริง + demo ติดตั้ง** — ~40 นาที build + ~10 นาทีติดตั้ง (ทำ 2 รอบเพื่อ calibrate weight)

---

## 8. เกณฑ์ผ่าน (acceptance)

### Build
- ไม่มี stage ใดขึ้น `RUN` แล้วค้างที่ 0% นานเกิน 60 วิ
- ระหว่าง stage ที่มีงานต่อเนื่อง เลข % ต้องขยับ (หรือ phase label เปลี่ยน) อย่างน้อยทุก 15 วิ
- % ต้อง monotonic และจบที่ 100/100
- ขั้นที่ไม่มี % ธรรมชาติ (เช่น Intel Mesa) ต้องมี phase/ตัวนับจริง

### tt-installer
- ทุก step ที่ RUN ต้องมีตัวเลข/phase เคลื่อน ไม่ปล่อย 0% จนจบ
- ขั้น dracut/relabel ต้องมี % จาก log
- overall % ต้องไม่กระโดดผิดสัดส่วน (ใช้ weight)

### TMB
- เพิ่มรายการ allowedPorts 30 แถวแล้ว กล่องมีระยะล่าง ≥ 24px และ scroll ได้
- สีพื้น/ตัวอักษรตรงกับหน้า Settings
- `tmb://settings/tmbPages` ใช้สีพื้นหลังเดียวกับหน้า Settings (หรือ token ที่กำหนด) และลิงก์มี contrast ผ่าน

### TML
- toast ด้านขวาและด้านล่างห่างขอบเท่ากัน (24px)

### Regression
- `node --test tests/test-mesa-scripts.cjs tests/test-cli-runner.cjs tests/test-build-version-selection.cjs`
- `bash build/preflight-tests.sh`
- build รอบเต็ม + `verify-usb` ผ่าน + ติดตั้ง/บูต demo ได้

---

## 9. ความเสี่ยง / ข้อควรระวัง

- **parser ผิดรูปแบบ** → % ถอยหลัง/กระโดด: ต้อง clamp monotonic และมี test กับ log ตัวอย่างจริง
- **นับไฟล์ซ้ำ (find 2 รอบ)** บนต้นไม้ 1.5 GB: ใช้เวลาไม่มาก แต่ควรวัด; ถ้าหนักให้ใช้ `du`/`find -printf` ครั้งเดียว
- **guest relay**: ต้องอัปเดต `_tma_guest_parse_line` และ close-list ให้ครบ ไม่งั้น % จะค้างเฉพาะใน VM
- **installer C buffer**: phase label/บรรทัด log มี limit (`TT_MAX_LOG_LINE`, `TT_MAX_INSTALL_PHASES`) — ต้องตรวจขนาด
- **weight ผิด** ทำให้ stage ดูเหมือนค้าง: ต้อง calibrate จาก metadata จริง
- **TMB patch block**: ต้อง idempotent กับ source tree ที่ patch ไปแล้ว (build_tmb รันซ้ำได้)

---

## 10. คำถามเปิด (ตัดสินตอนลงมือ)
1. ต้องการ ETA (เวลาที่เหลือ) ใน UI ด้วยหรือแสดงแค่ %/ตัวนับ
2. TMB ต้องรองรับธีมสว่าง (light) ด้วยหรือใช้ token อย่างเดียวพอ
3. installer overall % ควรถ่วงน้ำหนัก step ตามเวลาจริง หรือคงจำนวน step เท่ากัน
4. ถ้า dracut ไม่มี `--list-modules` ใน environment เป้าหมาย จะใช้จำนวนไฟล์ใน initramfs แทนได้หรือไม่
5. `tmbPages` ต้องการพื้นหลังสีเดียวกับหน้า Settings, โปร่งใส (blend กับพื้นหลัง Settings), หรือสีเฉพาะหน้า

---

## 11. บันทึกการลงมือ (2026-11-14)

| งาน | ไฟล์ | สิ่งที่ทำ |
|---|---|---|
| A | `build/build-intel-mesa.sh` | เพิ่ม phase setup 3 / compile 95 / install 2 และครอบ `meson setup`, `ninja`, `meson install` ด้วย `tma_tool_progress ... ninja` |
| A | `build/build-libva.sh` | phase setup 3 / compile 95 / install 2 + `ninja` parser |
| A | `build/build-usb.sh` | แตก plan เป็น 10 phase (dep-amd-mesa 3, dep-intel-mesa 3, dep-libva 1, dep-intel-media 2, dep-ffmpeg 3, dep-rpm 6, prepare 2, compress 35, image 30, checksum 15); dependency builds ผ่าน `auto` parser, RPM 9 ตัวนับแบบ counter |
| A | `build/build-initramfs.sh` | ครอบ dracut ด้วย parser `dracut` (นับ `*** Including module:`) + `--verbose` |
| A | `build/tmos-cli.c` | เพิ่ม parser `dracut` (native) + ใช้ `TMOS_CLI_PROGRESS_TOTAL` |
| A | `App/TMA/scripts/tma_ui.sh` | เพิ่ม case `dracut` ใน guest parser, reset counter, close-list (รวม `auto`) |
| B | `runtime/config/initrd-overlay/usr/libexec/tt-install-target` | เพิ่ม `install_progress_run` (parsers dracut/relabel/percent/ninja); ครอบ dracut ของ installed kernel และ SELinux `setfiles -v`; ประกาศ phase `initramfs-dracut 15` + `initramfs-relabel 10` ตั้งแต่ต้น step |
| C | `App/TMA/assets/tmb/settings_pages.html` | `.tmb-custom-page` margin 20px auto 40px, padding 24px 24px 32px, scroll container, สีจาก token `--cr-card-background-color` ฯลฯ; `#tmbPages` override พื้นหลัง; ระยะล่างของ `#tmbPortExceptions` |
| D | `App/TML/web/css/style.css` | `.toast-host` right/bottom = 24px เท่ากัน |
| test | `tests/test-mesa-scripts.cjs`, `tests/test-build-version-selection.cjs`, `tests/test-cli-runner.cjs`, `tests/test-tmb-locked-settings-page.cjs`, `tests/test-ui-css.cjs`, `build/preflight-tests.sh` | อัปเดต/เพิ่ม regression assertions + preflight ครอบ test ใหม่ |

ผลตรวจ: `bash build/preflight-tests.sh` ผ่าน 38/38 + fixtures ครบ, `node --test tests/test-mesa-scripts.cjs` 22/22, `test-cli-runner` 14/14

