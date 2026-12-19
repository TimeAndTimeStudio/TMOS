# เบราว์เซอร์: คง TMB (Chromium) vs เขียนเองด้วย C — พร้อม DRM content (Widevine/EME)

วันที่: 2026-12-10
สถานะ: **ยืนยันแล้ว (2026-12-10) — คง TMB (Chromium) เป็นเบราว์เซอร์เดียวที่รองรับ DRM content; ไม่เขียนเบราว์เซอร์เอง**
อ้างอิง: แผนหลักข้อ Q5 (คง TMB), ข้อ 6 (ย้ายแอป), [`../tmos-desktop-c-only-plan-2026-12-10.md`](../tmos-desktop-c-only-plan-2026-12-10.md)

> ขอบเขตคำถาม: **DRM content = Widevine / EME** (การเล่นเนื้อหาลิขสิทธิ์ เช่น Netflix/Spotify/Disney+) และเทียบเฉพาะ **เบราว์เซอร์: คง TMB vs เขียนเอง**

---

## 1. สรุปผู้บริหาร (คำตอบสั้น)

**คง TMB (Chromium) ไว้** — การเขียนเบราว์เซอร์เองด้วย C **ให้เล่น DRM content ได้ในระดับใช้งานจริงเป็นไปไม่ได้ในขอบเขตโครงการนี้** เพราะ Widevine CDM เป็นไบนารีปิดของ Google ที่เราเขียนเองไม่ได้ และ EME ต้องมี JS engine + MSE + media pipeline + CDM host interface ครบทั้งสาย

ถ้าเลือก "เขียนเอง" → ต้องประกาศ **DRM content เป็นนอกขอบเขต** (เล่น Netflix/Spotify ไม่ได้) และยังต้องแบกงาน engine เบราว์เซอร์มหาศาลแม้ไม่มี DRM

---

## 2. ข้อเท็จจริงเรื่อง Widevine / EME (ตัวตัดสิน)

1. **Widevine CDM เป็น binary ปิด** (`libwidevinecdm.so`) — เราไม่สามารถ "เขียนเอง" ได้ ต้องใช้ของ Google
2. **EME เป็น JS API** — เบราว์เซอร์ต้องมี JS engine, `navigator.requestMediaKeySystemAccess`, MediaKeys/MediaKeySession, และ **MSE** (Media Source Extensions) สำหรับสตรีม
3. **CDM host interface** (`content_decryption_module.h`) — ฝั่ง host ต้อง implement ให้ CDM เรียก (allocate buffer, decrypt, decode path, clock) และต้องผ่าน **provisioning + license exchange** กับ license server ของผู้ให้บริการ
4. **Robustness / host verification** — TMB ปิด `enable_cdm_host_verification=false` (L3 software) จึงเล่นได้บน desktop ทั่วไป; ถ้าเปิดจะเข้มขึ้นและผ่านยากขึ้น
5. **Codec ลิขสิทธิ์** — เนื้อหา DRM ส่วนใหญ่เป็น H.264/AAC → ต้อง `proprietary_codecs=true` + FFmpeg branding Chrome (มี patent/licensing)
6. **การได้ CDM มา** — TMOS ดึงจาก Chrome `.deb` (`setup_widevine_tmb.sh`) ซึ่งอิงข้อกำหนด Widevine ของ Google (เป็นข้อจำกัดเชิงสัญญา ไม่ใช่แค่เทคนิค)

**นัยสำคัญ:** "เขียนเบราว์เซอร์เอง + DRM" ไม่ใช่แค่เขียนตัวเล่นวิดีโอ แต่ต้องมีทั้ง browser engine ที่ทันสมัย + EME + MSE + CDM host ที่ CDM ยอมรับ

---

## 3. สถานะจริงของ TMB ในโปรเจกต์ (หลักฐานในโค้ด)

| รายการ | หลักฐาน |
|---|---|
| Wayland-only | `App/TMB/scripts/build_tmb.sh`: `ozone_platform = "wayland"`, `ozone_auto_platforms=false` (ตัด X11) |
| เปิด Widevine | `enable_widevine = true`, `bundle_widevine_cdm = true` |
| Codec ลิขสิทธิ์ | `proprietary_codecs = true`, `ffmpeg_branding = "Chrome"` |
| Bundle CDM | `setup_widevine_tmb.sh` คัดลอก `libwidevinecdm.so` + `manifest.json` เข้า `WidevineCdm/` |
| บังคับมี CDM ตอนแพ็ก | `package_tmb.sh` assert `WidevineCdm/_platform_specific/linux_x64/libwidevinecdm.so` |
| KMS/overlay สำหรับ TMS | `tma_kms_overlay_bridge.*`, `tma_kms_preview.*`, `tma_frame_sink_capture.*` |

→ **TMB คือชิ้นส่วนที่ทำให้ TMOS เล่น DRM content ได้อยู่แล้ว** และทำงานบน Wayland-only ตรง D6

> หมายเหตุ: TMG มี content client ของตัวเองเพื่อลงทะเบียน Widevine (`tma_content_client.cc`) — ต้องยืนยันว่า TMB ลงทะเบียน CDM ถูกบนเว็บจริง (ดูข้อ 7)

---

## 4. ตารางเปรียบเทียบ

| เกณฑ์ | คง TMB (Chromium) | เขียนเองด้วย C |
|---|---|---|
| **DRM content (Widevine/EME)** | ✅ ทำได้ (bundle CDM + EME + MSE) | ❌ ไม่ practical — ต้องมี JS engine+MSE+CDM host ครบ; เสี่ยงผิดสัญญา Widevine |
| **Codec H.264/AAC** | ✅ `proprietary_codecs` + FFmpeg Chrome | ⚠️ ต้องเขียน/พึ่ง FFmpeg + patent |
| **เว็บสมัยใหม่ (HTML/CSS/JS/WASM)** | ✅ เต็ม | ❌ ต้องสร้าง engine ใหม่ (หลายแสน LOC/หลายปี) |
| **ความเข้ากันได้กับเว็บจริง** | ✅ | ❌ แทบเป็นไปไม่ได้ที่จะเทียบ |
| **ตรง D2 "C only"** | ⚠️ C++ (ยกเว้นไว้แล้วโดย Q5) | ✅ (แต่ได้เฉพาะ shell ของตัวเอง) |
| **ขนาด/ความ minimal** | ❌ ใหญ่ (Chromium) | ✅ เล็ก |
| **งานพัฒนา** | ✅ เสร็จแล้ว | ❌ มหาศาล (เกินงานย้าย 121k JS หลายเท่า) |
| **Security update** | ⚠️ ต้องตาม Chromium | ✅ เราคุมเอง (แต่ต้องเขียนเองทั้งหมด) |
| **Wayland/dmabuf/KMS** | ✅ ทำแล้ว | ⚠️ ต้องทำใหม่ |
| **Hardware video decode (VA-API)** | ✅ มีใน Chromium | ❌ ต้องทำเอง |
| **Fullscreen/protected path** | ✅ | ❌ |
| **การบำรุงรักษาระยะยาว** | ⚠️ build/แพตช์ Chromium | ❌ ต้องดูแล engine เองตลอด |

---

## 5. ทางเลือกที่ 3 (ถ้าอยากลดการพึ่ง Chromium)

- **คง TMB ไว้เป็นเบราว์เซอร์ DRM/เว็บเต็ม** + เขียน "viewer เบา ๆ" ด้วย C สำหรับหน้า TMOS ภายใน (ไม่ต้อง DRM) — แต่ไม่ได้ลด Chromium ออก
- ใช้ engine อื่นแทน (WebKitGTK/Servo/Gecko) — **ขัด D2** (GTK/C++/Rust) และยังต้องพึ่ง CDM อยู่ดี
- **ตัด DRM ออกจาก scope** แล้วเขียนเบราว์เซอร์เอง — เป็นทางเดียวที่ "ไม่มี Chromium" แต่ยอมเสีย Netflix/Spotify และยังต้องแบก engine

---

## 6. ผลต่อการตัดสินใจ/แผน

- **Q5 (คง TMB เป็นแอป C++ เดียว) ยังคงเหมาะสม** — เหตุผลหลักคือ DRM content + เว็บสมัยใหม่
- ถ้าผู้ใช้ต้องการ "ไม่มี Chromium จริง ๆ" → ต้องเพิ่ม decision ใหม่: **DRM content = นอกขอบเขต**
- TMB ยังถือเป็น **1 ใน 18 โมดูล?** — ไม่ใช่: TMB เป็นแอปแยก (Q5) ที่ประกอบเข้า image ตอน M8 เหมือนเดิม
- ไม่กระทบเฟส M0–M7 (TD core ไม่ผูกกับเบราว์เซอร์); กระทบแค่ข้อความใน Q5/ข้อ 6 และเกณฑ์ผ่านข้อ 8 (ถ้าตัด DRM)

---

## 7. สิ่งที่ต้องยืนยันก่อนสรุป (หลักฐานที่ยังขาด)

- [ ] TMB ลงทะเบียน Widevine CDM สำเร็จบนเว็บจริง (เปิด `chrome://media-internals` / ทดสอบ EME)
- [ ] เล่นเนื้อหา DRM ตัวอย่าง (เช่น หน้าทดสอบ Widevine / บริการที่อนุญาต) บน **AMD RX 6600** และ **Intel N100** (Wayland)
- [ ] H.264/AAC เล่นได้ (proprietary_codecs) ทั้งใน DRM และไม่ DRM
- [ ] บันทึกเวอร์ชัน Chrome ที่ใช้ดึง CDM + manifest (CDM version/host version) เพื่อทำซ้ำได้
- [ ] ตรวจข้อกำหนด Widevine ว่าการ redistribute CDM ใน image TMOS อยู่ในขอบเขตใด (เชิงสัญญา)

---

## 8. ข้อเสนอ

1. **คง TMB (Q5 เดิม)** — ระบุชัดว่าเป็นชิ้นเดียวที่ให้ DRM content/web เต็ม และเป็น C++ ได้ตามข้อยกเว้น → **ยืนยันแล้ว 2026-12-10**
2. เพิ่มบันทึกในแผน: **"DRM content (Widevine/EME) รองรับผ่าน TMB เท่านั้น; การเขียนเบราว์เซอร์เองไม่ครอบ DRM"** → ใส่เป็น decision DRM1 แล้ว
3. ทำ checklist ข้อ 7 เป็นงานตรวจในเฟสที่เกี่ยวข้อง (M2/M8/M9) → ใส่ใน M8/M9 แล้ว
4. ไม่สำรวจ "เขียนเบราว์เซอร์เอง" ต่อ — ปิดประเด็นนี้