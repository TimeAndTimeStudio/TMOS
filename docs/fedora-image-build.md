# Fedora image build — วิธีทำงานและสถานะ

อัปเดต 2026-11-12

## Workflow ปัจจุบัน

```text
เลือก mirror (preset เดียว) + Fedora และ media versions
→ preflight/ล็อก run manifest
→ สร้าง Fedora Cloud guest ที่ตรงรุ่นด้วย QEMU/KVM
→ ส่ง source snapshot เข้า guest
→ build/resolve RPM และ image ใน guest
→ verifier + checksum
→ ส่ง image กลับและ promote แบบ atomic
```

เครื่องพัฒนาเป็นตัวเลือกเวอร์ชัน ควบคุม VM และแสดง progress; compiler, DNF/RPM, SDK และ image assembly ทำใน guest Fedora รุ่นเป้าหมายตาม design ของ `build.sh` และ `build/run-qemu-build.sh`. Chromium shell ใช้ binary เดิมและตรวจ hash/compatibility; image build ไม่ได้ build Chromium ใหม่ตามบันทึกล่าสุด

## เวอร์ชันและ manifest

- เลือก Fedora, Mesa, FFmpeg, libva และ GmmLib ก่อนเริ่มส่วน build
- Manifest ของรอบล็อก versions, tags/commits, flags, source/checksum และ VM/guest identity เพื่อไม่ให้สคริปต์ลูกเปลี่ยนเวอร์ชันกลางรอบ
- Fedora Cloud base image ตรวจ signed CHECKSUM และ SHA-256 ก่อนนำมาใช้
- Cache/output แยกจากซอร์สที่ `TMOS-data`; ตรวจ fingerprint ก่อน reuse
- **conditional rich dep ต้องประกาศเป็น root เอง**: `dnf5 download --resolve --alldeps` ไม่คืน error เมื่อหา provider ให้ rich dependency ไม่ได้ (เช่น `selinux-policy` ต้องการ `(rpm-plugin-selinux if rpm-libs)`) — snapshot จึงเคยขาด `rpm-plugin-selinux` และ transaction ของ guest ล้มที่ "Installing the base system" ตั้งแต่ 2026-11-14; แก้โดยใส่ root package ที่จำเป็นลง `config/packages/installed-system.txt` ตรงๆ และ `verify-usb.sh` บังคับทั้ง manifest ที่ guest อ่านและ RPM ใน snapshot
- เมื่อ image build หรือ verifier ล้มเหลว ห้ามแทนที่ release ล่าสุด

## การเลือก mirror และเวอร์ชัน (อัปเดต 2026-11-12)

- **mirror เลือกได้ตัวเดียวจาก preset** (`official` / `huawei` / `freedif` ใน `config/mirrors.json`): ใช้กับทุกอย่างในรอบนั้น (ตรวจ release, ดาวน์โหลด Cloud image, repo guest, RPM resolution). ไม่มี fallback และ **ไม่มี custom URL** — `--mirror ID` หรือ prompt เท่านั้น
- **ไม่มี Bodhi**: แหล่งเดียวของรายชื่อ Fedora release คือสแกน `releases/` ของ mirror ที่เลือก (`tmos_mirror_release_dirs`, grep `href="NN/"` ไล่จากมากไปน้อย) แล้วกรอง ≥44 + ตรวจ `Everything/repodata/repomd.xml` และ Cloud image มีจริง `TMOS_FEDORA_RELEASES_JSON` + `TMOS_FEDORA_SKIP_REPO_CHECK=1` ใช้เฉพาะ test/CI
- **prompt เวอร์ชันเรียบง่าย**: แสดง `1) Latest stable: …` / `2) Enter …` (ไม่มีบรรทัด "Current:"); tag "latest" มาจาก `git ls-remote --tags` ของแต่ละโปรเจกต์ แล้วล็อก tag+commit ลง manifest (รายละเอียดใน `build/select-build-versions.sh`)
- **FFmpeg ตาม stable ล่าสุดข้ามสาย**: `tmos_latest_ffmpeg_tag` กรอง `^n[0-9]+\.[0-9]+(\.[0-9]+)?$` (เฉพาะ stable release tag ทุกสาย) — resolve ผ่าน `git ls-remote` แล้ว `sort -V` เลือก tag สูงสุด ไม่ปักเฉพาะสาย 8; ล่าสุดที่เช็คจริง (2026-11-12) = `n9.0.2` (`n8.2-dev`/`n9.1-dev` เป็น -dev ไม่ถือเป็น release; `n8.0` flag เหลือเป็น default ตอนไม่มี manifest แค่ prompt ให้เลือกได้)
- **กล่อง progress ของ host**: `./build.sh` (host) ห่อ QEMU controller ด้วย `with-cli-box.sh`/`tmos-cli run` — ทุก 19 stage และการดาวน์โหลด Cloud image แสดง % live (bytes); version selection ยังอยู่ใน terminal ตรงๆ ก่อนกล่อง. ขั้น 3 (`Prepare KVM build VM`) แสดง % แบบละเอียด: การ boot VM รายงาน percent ตาม milestone จริงที่อ่านจาก serial console (kernel → systemd/cloud-init → sshd → SSH login แทนนับ attempt/180) และแยก `dnf makecache` ออกจาก repo write เป็น phase ของตัวเองพร้อมสตรีม % จริงจาก output ระหว่างดาวน์โหลด metadata. ถ้า terminal ไม่ใช่ TTY/เล็กกว่า 14×64/`TERM=dumb` จะตกเป็น plain mode (ยังมี log เต็ม)
- **% ขั้นตอนใน guest (relay)**: ขั้น 4–17 (งาน build ภายใน VM) ไม่เหลือ 0% ค้างจนจบ step — guest ใส่ `tma_ui.sh` relay ไว้: เมื่อมี `TMOS_GUEST_PROGRESS_FILE` สคริปต์ลูกจะเท `PHASE <phase> <label> <weight>` และ `PROGRESS <phase> <done> <total> <unit>` ลง `progress.tsv` เดียวกันกับ RUN/DONE (คีย์เป็น `tmos-N` จาก `TMOS_GUEST_STEP` ที่ `run_step` export), และ `tma_tool_progress` ฝั่ง guest จะ mirror parser ของ native (`percent`/`ninja`/`git`/`items`/`squashfs`/`squashfs-info`/`dnf5` — โดย `squashfs-info` จะนับบรรทัด `-info` ต่อ inode กับ `TMOS_CLI_PROGRESS_TOTAL` แบบ throttle ราย % เพื่อไม่ให้ phase กระโดด 0→100%) เพื่อสตรีม % จาก output จริง; ขั้น black-box ที่ไม่มี % ให้ใช้ `tma_progress_update ... counter` ซึ่ง advance ตัวเลข deterministic (`N/M` ตรงๆ เช่น เช็ค preflight 1/4..4/4) ผ่าน parser `count` ที่เพิ่มใน `_tma_guest_parse_line` — ไม่มี % ตามเวลา แล้วปิด `100/100` เมื่อจบแบบ clean. host ใน `run-qemu-build.sh` อ่านทีละบรรทัด (dedupe ด้วย `guest_phase_seen`, หยุดส่งหลัง `DONE`) แล้ว forward ไปเป็น phase/`pct` ของ stage `guest-N` — กล่องจึงเห็น % เลื่อนตามตัวเลขจริง ไม่ต้อง rebuild renderer/C
- **RAM**: `run-qemu-build.sh` บังคับ `MemAvailable ≥ VM memory + 2 GiB` (default 16 → ต้อง ~18 GiB); เครื่องที่มี RAM เหลือน้อยใช้ `--vm-memory 8 --vm-cpus 4`
- **boot disk ต้องเขียนได้**: `build-disk.qcow2` เป็น `0644` — ห้ามแปลงเป็น `0444` (qemu-img resize + QEMU เปิดแบบเขียน; 0444 ทำให้ตายด้วย `Permission denied`) ค่า 0644 อยู่ที่ `build/run-qemu-build.sh` หลังตรวจ checksum

## ผล Fedora 45 ล่าสุด

สร้าง image ใน Fedora 45 Cloud guest บน QEMU/KVM เมื่อ 2026-11-12 ด้วย Mesa `26.3.0`, FFmpeg `n8.1.3`, libva `2.24.1`, GmmLib `22.10.2`, Intel media `26.3.5`. TMB ใช้ Chromium binary ที่ build ใหม่ในรอบเดียวกัน; manifest บันทึก hash ของ shell นี้ไว้

- Release: `/home/timeandtime/Documents/EDIT/TMOS-data/output/TMOS/usb/tmos-1.0.0-x86_64.img`
- SHA-256: `8a216d71d3e932fc6aa10b0779ad748463529bbe93e8b27f0062925c9b2b97e4`
- Manifest: `/home/timeandtime/Documents/EDIT/TMOS-data/output/TMOS/build-manifest.json`
- Guest build log: `/home/timeandtime/Documents/EDIT/TMOS-data/work/TMOS/qemu-build/20261112T022432Z-22045/guest-build.log`
- `build/verify-usb.sh` รายงาน `Verified single-partition UEFI USB image`; ตรวจ checksum ของไฟล์ release และ `build/usb-image.cjs check` ผ่าน โฟลเดอร์ release มี `.img` หลักไฟล์เดียว

การ build ใน guest และ USB verifier ผ่าน แต่ **ยังไม่ได้บูต image ใน installer-test VM หรือติดตั้งจน first boot** และไม่ได้ทดสอบ AMD/Intel KMS, VA-API, OpenCL หรือ Wi-Fi บนฮาร์ดแวร์จริง

รอบนี้ guest สร้างและตรวจ image สำเร็จ แต่ finalizer ของ host อ่าน Intel Mesa manifest จาก `usr/share` ทั้งที่ payload จริงอยู่ที่ `share`. แก้พาธใน `build.sh` และเพิ่ม regression test หลังจากนั้นกู้ image ที่ verifier ผ่านแล้วจาก guest, ตรวจ SHA-256/partition อีกครั้ง และเผยแพร่ image พร้อม manifest. จึงไม่จำเป็นต้องคอมไพล์ image ซ้ำเพื่อแก้เฉพาะ metadata finalizer. การแทนที่ตัว image ใช้ temporary file, verify แล้ว `rename`; checksum และ manifest เปลี่ยนตามทีละไฟล์ ไม่ใช่ atomic transaction เดียวกัน

ข้อจำกัด: รอบนั้นยืนยันการ build และตรวจเนื้อหา image ไม่ได้ยืนยันว่าติดตั้ง image ใน VM แยกจน first boot สำเร็จ หรือทดสอบ AMD/Intel KMS, VA-API และ OpenCL. ตรวจ `work.md` และ manifest ของ output ก่อนใช้ เพราะ artifact เก่ากว่าซอร์สได้

## ขั้น build ที่เห็นใน UI

เปอร์เซ็นต์รวมมาจาก progress ของงานจริงของแต่ละ phase (เช่นจำนวนแพ็กเกจ, bytes, compile units หรือ files ที่ตรวจ) ไม่ใช่เวลาที่ผ่านไป `compressed live root` คือสร้าง filesystem root ของ installer แล้วบีบอัดลง SquashFS; `assemble UEFI USB image` คือรวม boot files, RPM repository และ compressed live root ลงไฟล์ image; verifier ตรวจเนื้อหาหลังประกอบ

สถานะละเอียดและเกณฑ์ทดสอบคงอยู่ใน [work.md](../work.md), [สรุปสถานะโครงการ](project-status-2026-11-12.md), [คู่มือเริ่มงานบนเครื่องใหม่](development-handoff.md) และ [แผน offline image](plan-fedora-offline-image.md)


## Build controller: guest unit monitoring (2026-11-17)

`build/run-qemu-build.sh` no longer uses a long-lived `systemd-run --wait` SSH
session (Fedora 45 can drop that control connection while the unit keeps
running). It now starts the transient unit without `--wait`, follows the
journal for logs, and polls `LoadState`/`ActiveState` over short-lived SSH
sessions until the unit leaves the running states. The final verdict requires
`LoadState=loaded`, `ActiveState=inactive`, `Result=success` and
`ExecMainStatus=0`; `Result`/`ExecMainStatus` alone are not trusted because
they report success/0 by default while a unit is still running.

## Offline payload guard (2026-11-17)

`build/resolve-packages.sh` now rejects an RPM snapshot that cannot complete
the base-system transaction:

- `pkgconf-pkg-config` must exist (otherwise `libgpg-error-devel` is
  uninstallable).
- `libgpg-error` must not own any `/usr/lib64/libgpgme.so*` file.
- `gpgme` and `libgpg-error` non-directory file lists must not overlap.

This catches the old `libgpgme.so.11` transaction-test conflict before the
image is assembled. Current Fedora 45 snapshots use `gpgme` 2.x
(`libgpgme.so.45`) and `libgpg-error` 1.61 (`libgpg-error.so.0`).
