# ส่งต่องาน TMS DRM/KMS ไปเครื่องอื่น

อัปเดต: 3 พฤศจิกายน 2026 — อ่านไฟล์นี้ก่อน แล้วอ่าน `work.md` สำหรับรายละเอียดหลักฐานและประวัติการแก้

สารบัญสถานะหัวข้อโครงการทั้งหมดอยู่ที่ [`docs/README.md`](docs/README.md); เอกสารนี้ยังคงเน้น handoff เฉพาะงาน TMS DRM/KMS.

## เป้าหมายและขอบเขต

ย้ายการจับหน้าจอ TMS บน AMD/Wayland ไป DRM/KMS เท่านั้น ไม่มี Portal/PipeWire video fallback ใช้ FFmpeg และ shared libraries ของแพ็กเกจ TMOS สำหรับ codec/RTMP ส่วน PipeWire ใช้เสียง คงโหมดกลาง 30/60 FPS ค่าเริ่มต้น 30 และ preview ภายใน TMS ผ่าน GPU

**งานยังไม่เสร็จทั้งระบบ**: มีทั้งงานซอร์สที่เหลือและการทดสอบ AMD/VAAPI จริง ห้ามสรุปว่าผ่าน 60 FPS จาก fixture หรือจากค่า FPS ที่ร้องขอ

- ไม่เริ่ม build Chromium หรือ image เต็มอัตโนมัติ ผู้ใช้จะเริ่มเอง
- ไม่แก้แอป TMS ที่ติดตั้งอยู่โดยอัตโนมัติ
- คง Chromium codec flags ของ TMS เป็นปิด: `media_use_ffmpeg`, `media_use_openh264`, `proprietary_codecs`, `use_vaapi`
- ห้ามแก้ปัญหาสิทธิ์ด้วยการรัน Node เป็น root, ปิด Polkit/session checks หรือ chmod อุปกรณ์ DRM ให้ทุกคนเขียนได้

## การย้ายไฟล์

1. คัดลอกต้นไม้ซอร์ส TMOS ปัจจุบันทั้งหมด รวมไฟล์ใหม่ อย่าอาศัยเพียง clone/commit เดิม: เครื่องทำงานรอบนี้ใช้ `.git` placeholder ซึ่ง `git status` ใช้งานไม่ได้ จึงไม่มีหลักฐานว่าการแก้ทั้งหมดอยู่ใน commit
2. เก็บ `HANDOFF.md` และ `work.md` ไปด้วย ไม่ต้องย้ายไบนารีหรือสคริปต์ชั่วคราวจาก `/tmp` ให้สร้างใหม่ด้วยคำสั่งด้านล่าง
3. ข้อมูล build อยู่แยกจากซอร์ส โดยปริยายเป็น `../TMOS-data` ตั้ง `TMOS_DATA_ROOT` เป็น absolute path บนเครื่องใหม่
4. Native engine ต้องใช้ SDK FFmpeg ที่ตรงกับ TMOS: `TMOS-data/sdk/amd-media/ffmpeg` หรือ completed verified cache ที่ `TMOS-data/cache/ffmpeg` ตรวจ symlink หลังย้าย ไม่คัดลอก temporary SDK ที่อ้างพาธ `/tmp` ของเครื่องเก่า
5. Chromium checkout/output เป็นข้อมูลภายนอก ต้องใช้รุ่นและ generated headers ที่เข้ากันได้ รอบ syntax test เดิมใช้ Chromium 155 ไม่ใช่หลักฐานว่ารุ่นอื่นเข้ากันได้

เครื่องมือที่ต้องมีตามชุดตรวจ: Node.js (เดิมทดสอบรุ่น 22), C/C++ compiler, pkg-config, development headers ของ EGL/GLES/libdrm/Vulkan/libva และ FFmpeg SDK; broker ใช้ GLib/Polkit และการทำ RPM ต้องมี rpmbuild ส่วน syntax check Chromium ต้องมี Ninja และ checkout/output ที่เตรียมไว้แล้ว

## สิ่งที่ทำแล้ว

- Broker แยกสิทธิ์ root, ตรวจผู้เรียก/session/Polkit และส่ง DMA-BUF ผ่าน Unix socket มีหลักฐานเครื่องจริงว่ารายการจอและ capture หนึ่งเฟรมสำเร็จ
- Native media engine C17, EGL/GLES compositor, Vulkan GPU-copy fallback สำหรับ EGL import ไม่ผ่าน พร้อม explicit layout, ownership/fence และ cleanup
- แยก lifetime ของ output frame ไม่เขียน texture ทับขณะ encoder/preview ยังถืออยู่; ยังไม่ได้ปรับเป็น reusable pool
- Preview IPC จำกัด 3 outstanding frames แยก ACK คืน buffer ออกจาก compositor presentation feedback; FPS ไม่ได้นับจากการคืน buffer
- Native FrameSink overlay bridge, crop/resize geometry, origin restriction และ native version/ABI guards
- Screen/Android ใช้ environment/socket paths กลาง ป้องกัน race จาก start/stop เก่า และปฏิเสธเปลี่ยน FPS ระหว่างส่งสตรีม
- เชื่อม build/pack/update กับ native binaries และ Vulkan; update/pack จะปฏิเสธ shell เก่าที่ไม่มี bridge โดยตั้งใจ อย่าถอด guard เพื่อให้ผ่าน

Protocol ที่ต้องตรงกัน:

| ส่วน | ค่าปัจจุบัน |
| --- | --- |
| Shell diagnostic | `TMS_GPU_BRIDGE=3 preview=2 overlay=2` |
| Media identity prefix | `TMS_KMS_MEDIA_PROTOCOL=4 preview=2` |
| GPU compositor ABI | `3` |
| Broker capture protocol | `1` |

## ผลตรวจล่าสุดและข้อจำกัด

- JavaScript ล่าสุด: **143 ผ่าน, 0 ล้มเหลว, 0 ข้าม** หลังเปลี่ยน overlay เป็น native
- Native fixtures 12 ชุดผ่าน: privacy pause/resume, KMS protocol, Polkit types, FFmpeg DRM frame, overlay socket, preview socket, scrcpy protocol, Vulkan copy, output lifetime, overlay geometry, frame clock และ preview timing
- Native engine/library/probe คอมไพล์ C17 พร้อม `-Wall -Wextra -Werror` ผ่าน
- Pack/update fixture ผ่านในต้นไม้ชั่วคราว โดยใช้ placeholder Chromium executable ไม่ได้ build หรือทดสอบ Chromium จริง
- TMA 6 translation units ผ่าน syntax check กับ Chromium checkout เดิม ไม่ได้ link หรือเปิด UI จริง
- Vulkan mock ผ่าน ASan/UBSan ด้วย Chromium Clang runtime โดยปิด LeakSanitizer; mock ไม่พิสูจน์ driver/GPU lifetime
- Runner รอบนี้ไม่มี `/dev/dri` จึงไม่มีผล AMD/VAAPI เพิ่มจากรอบนี้

หลักฐาน AMD เดิม: RX 6600/NAVI23, amdgpu/Wayland; DP-1 และ HDMI-A-1 1080p60 จับ HDMI ได้ XR30 + AMD DCC modifier `0200000018767b03` แต่ EGL ตอบ `EGL_BAD_MATCH` การ import/bind ผ่าน temporary Vulkan probe เดิมใช้ driver-selected layout จึงยังไม่พิสูจน์ explicit layout หรือ pixel correctness ของเส้นทางใหม่

พาธ card/render node/display ID เป็นของแต่ละเครื่อง ต้อง enumerate ใหม่ ห้ามยึด `card1`, `renderD128` หรือ ID จากเครื่องเดิม

## รอบล่าสุด: โค้ดสามส่วนทำแล้ว แต่ยังรอการตรวจจริง

1. **Lock/pause/black/resume:** broker ไม่ตัด connection เมื่อ session เดิมล็อก/inactive/unknown และไม่ export ภาพ ตรวจซ้ำหลัง DRM/Polkit แล้วทิ้ง FD หากล็อกระหว่างงาน Client รับสถานะพักแบบไม่มี FD และใช้ connection เดิมต่อได้ Media engine ส่งเฟรมดำบน GPU ทั้ง screen/Android ระหว่างพัก
2. **Android เงียบ:** แยกการรับ/ถอด H.264 ออกจากรอบผสมภาพ เก็บ GPU surface ล่าสุดหนึ่งเฟรม ใช้นาฬิกา monotonic/poll เพื่อยังตรวจ lock แม้มือถือไม่ส่ง packet แยก decoded/repeated frames จาก output FPS
3. **Overlay PNG:** ลบ external browser/CDP screenshot, route PNG และ pump แล้ว รวม CPU compositor/frame helpers ที่ไม่ใช้ Backend เก็บ configuration เท่านั้น (`configured` ไม่อ้างว่าได้รับภาพแล้ว) ภาพมาจาก FrameSink ภายใน shell จำกัด 4 layers
4. **Preview/editor:** ย้าย Views DMA-BUF layer ใต้ HTML พร้อมช่องโปร่งใสตามพิกัด native และวาดเฉพาะ editor outlines เหนือภาพผสม ไม่ซ้อนภาพ overlay รอบสอง ช่อง preview ที่หลุด viewport จะซ่อน กรอบ editor ไม่มี canvas ภาพหรือ opacity ซ้ำ และแก้ lazy-start ให้ตามสถานะล่าสุด ตัว raw MediaStream API ตามแผนแรกยังไม่ได้ทำ
   เพิ่ม watchdog: ล้าง surface เมื่อ connection ขาดหรือ import ไม่ผ่าน ปฏิเสธเฟรมเก่า/เวลาอนาคต และซ่อนภาพเมื่อเกิน 250 ms ตามนาฬิกาขณะที่ UI timer ทำงาน เปลี่ยนเข้า/ออกช่วงพักแล้ว reset คิว preview แม้มี lease ค้างครบ เพื่อไม่ให้เฟรมเก่าขวางภาพดำ ทั้ง latency จริงและกรณี UI ติดงานยังต้องตรวจบนเครื่องจริง
5. **Compatibility:** ต้อง build TMS shell ใหม่ให้เป็น GPU bridge 3; media protocol 4, preview/overlay 2, GPU compositor ABI 3 และ broker RPM source release 16 ไม่ได้ติดตั้งอัปเดตระบบหรือแอปอัตโนมัติ

หลักฐานล่าสุด: JavaScript 143 ผ่าน; native fixtures 12 ชุดผ่าน; pack/update fixture ผ่านโดยใช้ placeholder Chromium; syntax-check TMA 6 units ผ่าน รวมตรวจลบ payload เก่าจาก bundle/archive ไม่มี full Chromium build หรือภาพ GPU จริงจาก runner นี้

Log รอบล่าสุดอยู่ `/tmp/tms-lock-overlay-{js,native,package,chromium-syntax}.log` ต้องรันใหม่หลังย้ายเครื่อง Native fixture จำลอง session/Polkit/DRM และ GL จึงไม่พิสูจน์ pixels หรือ frame rate

## งานที่ต้องทำต่อ

- ตรวจ XR30/AMD DCC explicit memory layout และ GPU copy/pixels บน AMD จริง
- ให้ผู้ใช้เริ่ม build/link TMS shell แล้วตรวจความโปร่งใส editor hit-testing, crop/resize และ native FrameSink overlay จริง (HTML/CSS/Canvas/WebGL)
- ตรวจ lock/unlock, สลับผู้ใช้, session unknown, broker disconnect และมือถือเงียบจริง รวมเวลาจน preview/RTMP เป็นภาพดำและคืนภาพได้ Broker มี synchronous session checks สองครั้งต่อ active frame จึงต้องวัดต้นทุนก่อนสรุปว่าได้ 60 FPS
- ตรวจ Android PTS/reconnect, decode/output/repeated metrics, VAAPI encode, preview, PipeWire audio/DSP/AAC และ RTMP ด้วย TMOS runtime จริง
- ทดสอบตามเกณฑ์ฮาร์ดแวร์ท้ายไฟล์ พร้อมพิจารณา raw MediaStream bridge หากต้องการให้ตรงสถาปัตยกรรมเดิม แทน Views surface ปัจจุบัน

จุดอ่านโค้ดก่อนเริ่ม:

| งาน | ไฟล์ |
| --- | --- |
| Session/auth/capture | `App/TMS/src/kms/tms-kms-broker.c`, `protocol.h`, `client.c`, `client.h` |
| Screen/Android/encode loop | `App/TMS/src/media/tms-kms-media.c` |
| GPU import/copy | `App/TMS/src/media/kms-gpu-compositor.c`, `kms-vulkan-copy.c` |
| Preview IPC | `App/TMS/src/media/preview-frame-socket.c` |
| Chromium preview/overlay | `App/TMB/tma/browser/tma_kms_preview.cc`, `tma_frame_sink_capture.cc`, `tma_kms_overlay_bridge.cc`, `tma_platform_delegate.cc` |
| Native overlay configuration / editor | `App/TMS/src/overlay/renderer.js`, `src/server/routes.js`, `web/js/web-overlay.js` |
| Build/runtime guards | `App/TMS/scripts/build-kms-media.sh`, `check-native-bridge.sh`, `check-ffmpeg-runtime.sh` |

## คำสั่งตรวจบนเครื่องใหม่

รันจาก root ของซอร์ส TMOS ตั้งพาธข้อมูลให้ตรงเครื่องก่อน คำสั่งชุดนี้ไม่ build Chromium/image และไม่เขียน USB:

```bash
export TMOS_DATA_ROOT="$(cd .. && pwd)/TMOS-data"
tms_check_dir="$(mktemp -d "${TMPDIR:-/tmp}/tms-handoff.XXXXXX")"
printf 'Test outputs: %s\n' "$tms_check_dir"

find App/TMS/tests -type f -name '*.test.js' -print0 | xargs -0 node --test

for fixture in \
  App/TMS/tests/kms/run-client-protocol-fixture.sh \
  App/TMS/tests/kms/run-privacy-pause-fixture.sh \
  App/TMS/tests/kms/run-polkit-subject-fixture.sh \
  App/TMS/tests/media/run-ffmpeg-drm-frame-fixture.sh \
  App/TMS/tests/media/run-overlay-frame-socket-fixture.sh \
  App/TMS/tests/media/run-preview-frame-socket-fixture.sh \
  App/TMS/tests/media/run-frame-clock-fixture.sh \
  App/TMS/tests/media/run-preview-timing-fixture.sh \
  App/TMS/tests/media/run-scrcpy-protocol-fixture.sh \
  App/TMS/tests/media/run-kms-vulkan-copy-fixture.sh \
  App/TMS/tests/media/run-gpu-output-lifetime-fixture.sh \
  App/TMS/tests/media/run-overlay-geometry-fixture.sh; do
  bash "$fixture" || break
done

bash App/TMS/scripts/build-kms-media.sh "$tms_check_dir/tms-kms-media"
bash App/TMS/tests/media/run-native-package-fixture.sh
```

Socket fixtures ต้องได้รับอนุญาตให้ bind/connect Unix socket และบางชุดต้องมี SDK/development libraries หากคำสั่งล้มเหลวให้ตรวจ dependency ก่อน ไม่ถือว่าผ่านจากผลเครื่องเก่า

Syntax check เพิ่มเติมเมื่อมี Chromium checkout/output ที่พร้อมแล้ว (แทนพาธตัวอย่าง):

```bash
node App/TMS/tests/media/check-chromium-bridge.cjs \
  /path/to/chromium/src /path/to/chromium/src/out/Default
```

สคริปต์นี้อ่าน compiler command ของ `obj/tma/tma_shell/tma_platform_delegate.o` จาก output เดิมผ่าน `ninja -t commands` และตรวจซอร์สปัจจุบันเท่านั้น ไม่สร้าง target

## คำสั่งเตรียม probe สำหรับ AMD จริง

ใช้ terminal เดิมที่ตั้ง `tms_check_dir` ไว้:

```bash
cc -std=c17 -O2 -Wall -Wextra -Werror \
  App/TMS/src/kms/client.c App/TMS/src/kms/tms-kms-client.c \
  -o "$tms_check_dir/tms-kms-client"

cc -std=c17 -O2 -Wall -Wextra -Werror \
  $(pkg-config --cflags egl glesv2 libdrm vulkan) \
  App/TMS/src/kms/client.c \
  App/TMS/src/media/kms-gpu-compositor.c \
  App/TMS/src/media/kms-vulkan-copy.c \
  App/TMS/src/media/tms-kms-gpu-probe.c \
  -o "$tms_check_dir/tms-kms-gpu-probe" \
  $(pkg-config --libs egl glesv2 libdrm vulkan)

"$tms_check_dir/tms-kms-client" --list
"$tms_check_dir/tms-kms-gpu-probe" --gpu-only
```

หลังเลือก display ID ใหม่จากรายการ ใช้ `--capture DISPLAY_ID` กับ client และ `--compose-once DISPLAY_ID` กับ GPU probe ตรวจ explicit modifier layout, pixels, synchronization และ `vulkanCopies` หากใช้ fallback อย่าเดา auxiliary plane offsets เพื่อให้ import ผ่าน

Broker บนเครื่องใหม่ต้องติดตั้งแยกอย่างได้รับอนุญาต: source packaging คือ `build/build-tms-kms-rpm.sh`, service/policy อยู่ `runtime/config/tms-kms/` คาดหวัง service `tms-kms-broker.service` และ socket `/run/tmos/tms-kms-broker.sock` ของ root:render mode 660 อย่าคัดลอก `/run` หรือสมมติว่าการติดตั้งเครื่องเก่าจะติดไปด้วย

## เกณฑ์ปิดงานที่ยังต้องผ่าน

- ไม่มี runtime Portal/PipeWire video, CDP PNG หรือ CPU full-frame composition เหลือ; Chromium codec flags ยังปิด
- ทดสอบ Android VAAPI decode, GPU composition, preview, FFmpeg VAAPI encode และ RTMP copy video + AAC/PipeWire/DSP ด้วย runtime TMOS จริง
- ตรวจ close/crash/disconnect/lock/unlock/hotplug แล้ว process, socket, FD และ frame leases คืนครบโดยไม่หยุดโปรเซสอื่น
- AMD/Wayland จอ ≥60 Hz: ภาพเคลื่อนไหวมีเลขเฟรม 1080p60 ทดสอบหน้าจอ/Android/overlay แยกและพร้อมกัน หลัง warm-up วัดอย่างน้อย 2 นาที capture/encode/preview ≥59 FPS, drops ≤1% และไม่ใช้เฟรมซ้ำผ่านเกณฑ์
- Preview latency P95 ≤150 ms; A/V sync ≤80 ms หลัง 10 นาที; soak 30 นาที รวม direct scanout และสองจอเลือกทีละจอ
- บันทึกผล fixture, Chromium build และ hardware แยกกัน พร้อมแก้ `work.md` ทุกครั้งที่มีหลักฐานใหม่

Log การทดสอบรอบก่อนอยู่ `/tmp/tms-js-regression.log`, `/tmp/tms-native-regression.log`, `/tmp/tms-native-package-fixture.log`, `/tmp/tms-chromium-bridge-syntax.log` ซึ่งอาจหายเมื่อย้ายเครื่อง ให้รันทดสอบและเก็บ log ใหม่ ไม่อ้างว่าไฟล์เหล่านี้ติดมากับซอร์ส

## ข้อความสำหรับเริ่มแชทบนเครื่องใหม่

> อ่าน HANDOFF.md และ work.md ก่อน แล้วตรวจซอร์ส/ข้อกำหนด AGENTS.md ของเครื่องนี้ ทำงาน TMS DRM/KMS ต่อจากรายการงานซอร์สที่ค้าง โดยไม่เปิด Chromium codec flags ไม่ fallback Portal ไม่ build Chromium/image เต็มหรือแก้แอปติดตั้งอัตโนมัติ แยกผล fixture ออกจาก AMD จริง และอย่าสรุป goal เสร็จจนผ่านเกณฑ์ฮาร์ดแวร์

## เครื่องมือเตรียมวัดผลเพิ่มเติม (3 พฤศจิกายน 2026)

เพิ่ม `App/TMS/scripts/summarize-media-status.mjs` อ่าน JSONL จาก status FD ของ native engine โดยใช้ `monotonicNs` แบบ string กับตัวนับจริง อ่านวิธีเก็บข้อมูลที่ `docs/tms-media-telemetry.md` ค่าเริ่มต้น warm-up 120 วินาทีและวัด 120 วินาที ปฏิเสธข้อมูลรีเซ็ต/ขาดช่วง/พักจับภาพ ผลผ่าน telemetry ยังระบุ `hardwareAcceptance: unverified` เสมอ ต้องตรวจภาพใหม่ สี latency และเสียงแยก เครื่องมือไม่ติดตั้งหรือเริ่ม build ให้อัตโนมัติ

## อัปเดตการ build จริง — 7 พฤศจิกายน 2026

ผู้ใช้สั่ง build image และสำรองโปรเจกต์ จึงอนุญาตให้ build Chromium ที่จำเป็นในรอบนี้แล้ว TMS shell คอมไพล์/link และ pack ผ่านจริง (`TMOS-data/log/TMOS/build/20261107-094017-107288/`, `TMOS-data/log/TMS/pack/20261107-094211-107578/`) และตรวจ bridge 3 ผ่าน ข้อมูลเก่าที่บอกว่ายังไม่ build shell เป็นผลจากรอบก่อน

แก้ GN visibility ที่มี anchor ซ้ำ, เปลี่ยน dependency ไป public media target, เปลี่ยน parser พิกัดเป็น bounded decimal และ IPC buffers เป็น Chromium span แล้ว เทส project 35 และ TMF/TMS 256 ผ่าน การ build นี้ไม่ใช่การยืนยันภาพ/60 FPS/VAAPI บน AMD จริง ยังต้องทดสอบฮาร์ดแวร์ตามรายการเดิม Image และ backup ดูรายงาน release ประจำวันที่นี้
