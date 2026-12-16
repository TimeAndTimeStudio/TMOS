# แผน: เลือก Fedora แล้วฝัง RPM ลง TMOS image

ปรับตามข้อเลือกวันที่ 2026-11-10 และบันทึกสถานะการลงมือทำปัจจุบัน เอกสารนี้ระบุเป้าหมายและเกณฑ์รับรอง; สถานะจริงและข้อจำกัดล่าสุดอยู่ใน `work.md`

## 1. ผลลัพธ์และข้อเลือกที่ยืนยันแล้ว

- สร้าง Fedora 44 image บน host Fedora 44 และ Fedora 45 image บน host Fedora 45; ค่า Fedora มาจากรุ่น host โดยอัตโนมัติ และปฏิเสธ target ที่ไม่ตรงก่อนเริ่ม build
- เมื่อ Fedora รุ่นใหม่ได้รับการเพิ่มเข้าระบบ build ให้ใช้หลักเดียวกัน: build บน host รุ่นเดียวกับ target และผ่าน preflight ของ package, runtime และ installer ก่อนเผยแพร่
- ดาวน์โหลด RPM จาก repository ทางการของรุ่นเดียวกับ host พร้อม dependencies และ metadata ลง image
- ไม่ใช้ Mock และไม่เพิ่ม target buildroot สำหรับ compile ข้ามรุ่น การใช้ installroot/chroot สำหรับทดลอง transaction, ตรวจ runtime และติดตั้งระบบปลายทางยังจำเป็น
- คง USB image และ tt-install ของโครงการ ไม่ย้ายไป Pungi/Lorax ในงานนี้
- การติดตั้งจาก USB ต้องใช้ snapshot ที่บรรจุไว้และทำได้โดยไม่ต่อเครือข่าย รวม Minimal/GNOME/Server, AMD/Intel และ Wi-Fi ตามตัวเลือกเดิม
- การอัปเดตแพ็กเกจเป็นชุดล่าสุดย้ายมาอยู่ช่วง build image; ระหว่างติดตั้งไม่ค้นหรืออัปเดตข้าม snapshot ผู้ใช้ยังอัปเดตระบบจาก Fedora repositories หลังติดตั้งได้

## 2. เลือกเวอร์ชันและรวบรวมแพ็กเกจ

- คงการเลือก Mesa → FFmpeg → libva → GmmLib ก่อน sudo; แสดง Fedora ที่ตรวจจาก host เป็น target โดยไม่ให้เลือก Fedora คนละรุ่น
- ตรวจฐานเครื่องพัฒนาจาก RPM ไม่ใช้ VERSION_ID ของ TMOS ซึ่งเป็นเวอร์ชันผลิตภัณฑ์ ไม่ใช่ Fedora
- คง `--fedora` และ `TMOS_FEDORA_RELEASE` ไว้เพื่อ automation/backward compatibility แต่รับเฉพาะค่าที่ตรงกับ host; โหมด non-interactive อนุมาน Fedora จาก host ได้
- Latest ของ Mesa/libva/GmmLib/FFmpeg ใช้ stable upstream tags (FFmpeg = stable ทุกสาย เช่น `n9.0.2`, `n8.1.3` — ไม่ปักเฉพาะสาย 8); ตรวจ pairing และ options ที่รองรับก่อน compile หากชุดที่เลือกใช้ไม่ได้ให้หยุด ไม่เปลี่ยนเวอร์ชันแทนผู้ใช้
- รวมรายการแพ็กเกจที่ build resolver และ installer ใช้เป็นสัญญาร่วม แยก base, GNOME, Server, GPU และ Wi-Fi รวมแพ็กเกจชั่วคราวสำหรับสร้าง resource และ dependencies แบบ i686 ของ Steam
- ใช้ DNF ของเครื่องพัฒนาอ่าน repository URL ของ Fedora เป้าหมายเพื่อ resolve/download โดยไม่ติดตั้งแพ็กเกจเป้าหมายทับเครื่องพัฒนา ไม่เลือก RPM จาก URL รายไฟล์โดยข้าม dependency solver
- Resolve แยกตามชุด profile/GPU/Wi-Fi ที่รองรับ แล้วรวม RPM ซ้ำเป็นไฟล์เดียว ต้องรวม dependencies ของ local TMOS RPM ด้วย ไม่ resolve AMD และ Intel Mesa เป็น transaction เดียวเพราะแพ็กเกจขัดกัน
- ใช้ --resolve --alldeps และ dependency transaction จากฐานว่าง เพื่อไม่ให้แพ็กเกจที่มีบนเครื่องพัฒนาทำให้ดาวน์โหลดขาด
- บันทึกชื่อแพ็กเกจ epoch/version/release/architecture, source repo, URL, checksum และ snapshot metadata ตรึงรายการที่ resolve แล้วก่อนดาวน์โหลด ตรวจ checksum จาก metadata และ RPM signature; หาก snapshot เปลี่ยนจนไฟล์หาไม่ได้ให้ resolve ใหม่ทั้งชุดก่อนล็อก ไม่ปนรายการเก่ากับใหม่
- สร้าง local Fedora repository ด้วย createrepo_c ภายใน staging ตรวจ signature ของ Fedora RPM และเปิด gpgcheck ส่วน local TMOS RPM คงการตรวจ checksum จาก manifest และส่งเป็น local package ตามนโยบายปัจจุบัน ไม่ปิด signature checking ของ Fedora ทั้งหมด
- ย้ายการดาวน์โหลด Steam launcher มาไว้ตอน build พร้อม checksum และฝังลง image เช่นเดียวกับ scrcpy/แอปที่ติดตั้ง ต้องไม่มี HTTP download เหลือในขั้นติดตั้ง ส่วน Steam ดาวน์โหลด runtime/เกมหลังผู้ใช้เปิดแอปเป็นพฤติกรรมหลังติดตั้ง

## 3. Build บนเครื่องพัฒนาและตรวจความเข้ากันได้

| กลุ่ม | งานที่มีอยู่และสิ่งที่ต้องตรวจ |
|---|---|
| Mesa AMD/Intel | Compile graphics drivers, EGL/GBM และ Vulkan libraries จากซอร์ส; ตรวจ dependencies และ GPU policy ของ payload |
| libva | Compile libva core และ DRM backend ที่ TMOS ใช้ |
| GmmLib/iHD | Compile GmmLib และ Intel Media Driver (iHD) สำหรับ N100; ไม่มี legacy i965 |
| FFmpeg | Compile ffmpeg/ffprobe/ffplay และ libav*/libsw* พร้อม codec/hardware options ที่โครงการกำหนด |
| Installer/CLI/helpers | Compile tt-installer, tmos-cli และ native helpers ที่บรรจุลงระบบ รวม TMS KMS broker/media engine และตัวสร้างธีม GDM |
| GNOME packages | GNOME Keyring มีการ build ที่ปรับเอง; GCR/GCR3 ปัจจุบันนำ binary ของ host มาแพ็กใหม่ จึงต้องเลิกสมมติว่าใช้ได้กับ Fedora เป้าหมายทุกชุด |
| Chromium shells/แอป | ใช้ binary ที่แพ็กไว้เมื่อผ่าน ABI/protocol/dependency และ startup checks; rebuild เฉพาะตัวที่จำเป็น ไม่ถือว่าทุก image build ต้อง compile Chromium ใหม่ |

- บันทึก host Fedora และ target Fedora ใน manifest และยืนยันว่าเลขรุ่นตรงกัน; RPM, kernel, compiler, runtime libraries และ initramfs tools จึงมาจาก Fedora ชุดเดียวกัน
- ตรวจ RPM Requires/Provides, ELF loader, SONAME และ versioned symbols เช่น GLIBC/GLIBCXX กับไฟล์จริงจาก target RPM set รวม library ที่โหลดแบบ dynamic และ native Node modules ที่บรรจุ
- ทดสอบ dependency transaction สำหรับทุก profile ที่รองรับใน disposable installroot และทำ startup checks ด้วย RPM/runtime ของ Fedora รุ่นเดียวกัน
- GNOME resource overlays/extension และแพ็กเกจดัดแปลงต้องตรวจ version/API ของเป้าหมาย; ถ้า source/provider หรือโครงสร้างที่ต้องการไม่ตรง ให้หยุดพร้อมชื่อส่วนที่ไม่รองรับ
- หาก host/target ไม่ตรงหรือพบ incompatibility ให้หยุดก่อน compile/เผยแพร่ image พร้อมระบุ Fedora รุ่น, binary/library หรือ package ที่ขาด ไม่เปลี่ยน target อัตโนมัติ
- การผ่าน ABI/startup ไม่ถือว่าผ่าน AMD/Intel hardware: KMS, VA-API, preview/export และ FPS ต้องมีผลบน GPU จริงแยกต่างหาก

## 4. Image และ tt-install

- Kernel image, kernel modules, firmware และ boot assets ต้องมาจาก Fedora RPM snapshot ที่ล็อกไว้; host กับ target ต้องเป็น Fedora รุ่นเดียวกัน และตัว verifier ต้องตรวจชุด kernel/modules ที่นำไปบรรจุ
- ประกอบ initramfs ด้วย host tools/kernel ของ Fedora รุ่นเดียวกับ target พร้อมตรวจ firmware และ kernel modules ที่ใส่ลงไป
- เก็บ Fedora RPM repository กับ local TMOS packages และ installer assets แยกหมวดใน image พร้อม manifest/checksums และ profile package lists ใช้ staging แยกตาม run/Fedora/fingerprint
- tt-install ตรวจ package closure, checksum, metadata และ payload ของตัวเลือกที่เลือกก่อน format เปลี่ยนขั้น Checking Fedora repositories เป็นการตรวจ local package repository ไม่บังคับให้ Ethernet ใช้งานได้
- ทุก transaction ระหว่างติดตั้งเปิดเฉพาะ file:// repository ใน USB รวม GNOME cleanup และ Server/Wi-Fi; mount media ให้ chroot อ่านได้แบบ read-only แล้วถอดเมื่อเสร็จ
- ติดตั้งเฉพาะชุดที่ผู้ใช้เลือก: GNOME เท่านั้นที่ได้ Mesa/VA-API/FFmpeg/TMS KMS, Vulkan loader และ `ocl-icd` เฉพาะ AMD; Minimal/Server ไม่มี graphics stack และ openssh-server มีเฉพาะ Server
- ข้าม phase online update โดยรายงาน SKIP พร้อมเหตุผล ใช้ TODO ที่ล็อกครบและ progress จากจำนวนแพ็กเกจ/bytes/transaction จริงตามเดิม
- หลังติดตั้งค่อยสร้าง Fedora online repository config ที่อ้างอิง key ในระบบปลายทาง; ห้ามเหลือ repo URL หรือ GPG key ที่อ้าง /run/install/media หลังถอด USB
- คง Enter reboot เมื่อสำเร็จ และ Enter ปิดผลเมื่อไม่สำเร็จ รวมการบันทึก log/unmount และพฤติกรรมไม่มี TTY ตามเดิม
- เผยแพร่ release .img พร้อม checksum/manifest แบบ atomic เมื่อ verifier ผ่านเท่านั้น รอบที่ล้มเหลวต้องไม่ทับ release ก่อนหน้า

## 5. ทดสอบและส่งมอบ

- ทดสอบ host/target ตรงกันที่ Fedora 44 และ 45, mismatch ที่ 44→45, repo ขาด, retry/cancel, stable/latest, non-interactive, tag/pairing ผิด, cache ต่างรุ่น และสอง build พร้อมกัน
- ทดสอบ dependency closure จาก RPM database ว่าง รวม i686, custom package conflicts, missing package, checksum/signature เสีย และ snapshot ที่เปลี่ยนระหว่าง resolve/download
- ทดสอบ RPM/ELF dependency checks และความล้มเหลวจาก package ที่ไม่เข้ากัน โดยต้องระบุสาเหตุและไม่เผยแพร่ image
- ติดตั้งใน QEMU/KVM แบบเปิดหน้าต่าง โดยปิด network ของ VM ทดสอบ AMD/Intel × Minimal/GNOME/Server รวม Intel+GNOME Wi-Fi เปิด/ปิด และ Enter reboot ตรวจ SSH/firewall และ first boot ตาม profile
- ทดสอบ USB/RPM ขาดก่อน format, media หลุดระหว่างติดตั้ง และความล้มเหลวหลัง format ต้องมี log/exit status ที่อ่านได้
- ตรวจแอปจริงและ assets จาก bundle; ทดสอบ GNOME password dialog เดิมด้วย Enter/เมาส์ในสถานะตรวจรหัส/ผิดพลาด รวม scaling โดยไม่บันทึกรหัสผ่าน
- ตรวจ verifier, SHA-256, package/build manifests, ไม่มี SDK ใน image และ release directory มี .img หลักหนึ่งไฟล์; เก็บ QEMU images แยก
- รายงานผล fixtures, image/QEMU และ AMD/Intel จริงแยกกัน การดาวน์โหลด RPM หรือผ่าน ABI checks เพียงอย่างเดียวไม่ใช่ผลรับรองฮาร์ดแวร์

แผนนี้แทนที่แผนที่บังคับ Fedora เป้าหมายเท่ากับ host และแผน compile ผ่าน Mock/target buildroot/Pungi/Lorax ก่อนหน้า ส่วนข้อกำหนดแอป, Intel, Wi-Fi, Server, Plymouth ภาพนิ่ง และการแก้ GNOME Polkit ที่อนุมัติไว้ยังต้องทำต่อจนผ่านการตรวจของตน
