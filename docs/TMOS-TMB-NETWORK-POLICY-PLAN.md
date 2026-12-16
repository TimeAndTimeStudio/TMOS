# แผน: เปลี่ยนนโยบายเครือข่าย TMB (default-deny + allowlist)

สถานะ: **ลงมือแล้ว — TMB build + package เสร็จ (2026-11-16 16:35)**
วันที่: 2026-11-16

> ผลการทำ:
> - patch `port_policy_tmb.sh` (default-deny, exact origin, ws/wss) + `local_security_tmb.sh` (ปิด HTTPS-Only)
> - ฟอร์ม compact (scheme dropdown + host + port) + DevTools removal
> - TMB build ผ่าน, `tmb-1.0.0.tar.gz` 235,681,329 B
> - รอ: build image รอบใหม่ + ทดสอบ runtime บน image (§5.2)

---

## 1) พฤติกรรมที่ต้องการ (spec)

1. **อนุญาตโดยค่าเริ่มต้นเฉพาะ `https` บนพอร์ต 443 เท่านั้น**
   (`wss` แม้พอร์ต 443 **ไม่** อนุญาตอัตโนมัติ — ต้องเพิ่มเอง)
2. **พอร์ตอื่นทั้งหมด = บล็อกทุก IP/host ไม่มียกเว้น** (รวม localhost/127.0.0.1)
3. หน้า **Allowed URL** ให้กรอกได้:
   - ช่อง **URL หรือ IP** (host/IP)
   - **Scheme เป็น dropdown**: `https` / `http` / `wss` / `ws`
   - ช่อง **Port** แยกต่างหาก
4. เข้าได้เฉพาะรายการที่อนุญาต (allowlist) เท่านั้น
5. รายการ allowlist ต้องลบได้ และแสดงรายการปัจจุบัน

> หมายเหตุ: ข้อ 2 ตีความว่า **ยกเลิกการยกเว้น loopback และ HTTPS-Only แบบเหมารวม**
> แล้วใช้ allowlist ของ TMB เป็นตัวตัดสินเพียงจุดเดียว

---

## 2) พฤติกรรมปัจจุบัน vs เป้าหมาย

| กรณี | ตอนนี้ | เป้าหมาย |
|---|---|---|
| `https://any:443` | ผ่าน | ผ่าน |
| `http://any:443` | ผ่าน (เพราะเช็คแค่พอร์ต) | **บล็อก** (ต้องเป็น https เท่านั้น) |
| พอร์ตอื่นที่ไม่อยู่ใน allowlist | บล็อก (ERR_UNSAFE_PORT) | บล็อก |
| `http://127.0.0.1:8085` | ผ่าน (HTTPS-Only ยกเว้น loopback + อยู่ใน allowlist) | **ต้องอยู่ใน allowlist เท่านั้น** (ไม่มีข้อยกเว้น loopback) |
| `http://82.26.104.228:8085` | ถูก HTTPS-Only บล็อกก่อน | ผ่านได้ถ้าเพิ่ม `http` + `82.26.104.228` + `8085` |
| การเพิ่มรายการ | ต้องพิมพ์ URL เต็ม + port | กรอก host/IP + dropdown scheme + port |

**หลักฐานโค้ดปัจจุบัน**
- `App/TMA/scripts/local_security_tmb.sh:47` บังคับ `https_only_mode_enabled=true`
- `App/TMA/scripts/port_policy_tmb.sh`:
  - `if (!network_url || url.EffectiveIntPort() == 443 || IsAllowedException(url)) return;`
  - `IsAllowedException`: เทียบ host + EffectiveIntPort + scheme-class (https/wss vs http/ws)
  - ฟอร์ม Settings: `#tmbPortUrl` + `#tmbPortNumber` (ไม่มี dropdown scheme)

---

## 3) การออกแบบใหม่

### 3.1 นโยบายเดียว (single gate)
ยกเลิกการใช้ Chromium HTTPS-Only เป็นตัวบล็อก แล้วให้ TMB throttle เป็นผู้ตัดสินทั้งหมด:

```
allowed = (scheme == https AND port == 443)
       OR (scheme, host, port ตรงกับ allowlist แบบ exact scheme)

ถ้าไม่ allowed → cancel ด้วย ERR_UNSAFE_PORT ("TMB blocks ...")
```

- ไม่มีข้อยกเว้น loopback
- **`https` พอร์ต 443 = ผ่านเสมอ** (ค่าเริ่มต้นเดียว)
- `http`, `ws`, `wss` (ทุกพอร์ตรวม 443) และ `https` พอร์ตอื่น **ต้องอยู่ใน allowlist เสมอ**
- **การจับคู่ scheme เป็นแบบ exact**: รายการ `https` ไม่ครอบ `http`, รายการ `wss` ไม่ครอบ `ws`
- ใช้กับ **ทั้ง navigation และ redirect** (throttle มี `WillRedirectRequest` อยู่แล้ว)
- รองรับ WebSocket ผ่าน scheme `ws`/`wss` ที่เลือกใน dropdown โดยตรง

### 3.2 ปิด HTTPS-Only ของ Chromium
`s local_security_tmb.sh`:
- เปลี่ยน `https_only_mode_enabled` จาก `true` → **`false`**
- `https_first_mode_incognito_enabled` → `false`
- `https_first_balanced_mode_enabled` → `false`
- คง `ssl.error_override_allowed=true` ไว้ (ให้กดผ่าน cert ที่ไม่ถูกต้องได้ ถ้าจำเป็น)

เหตุผล: ถ้ายังเปิด HTTPS-Only อยู่ http ที่อยู่ใน allowlist จะถูกบล็อกก่อนถึง throttle

### 3.3 หน้า Settings → Allowed URL
ฟอร์มใหม่ (แทนฟอร์มเดิม):

| ฟิลด์ | ชนิด | กติกา |
|---|---|---|
| Host or IP | text | โดเมนหรือ **IPv4 เท่านั้น** (ไม่รับ IPv6) ห้ามมี path/query/space |
| Scheme | **dropdown** | `https` / `http` / `wss` / `ws` |
| Port | number | 1–65535 (ค่าเริ่มต้น 443) |

- ปุ่ม **Add** → บันทึกเป็น `scheme://host:port/`
- ตารางรายการ: แสดง scheme, host, port + ปุ่ม **Remove**
- Validation:
  - host ต้องเป็นโดเมนหรือ IPv4 ที่ถูกต้อง; ถ้ากรอก IPv6 (`[::1]`, `2001:...`) → ปฏิเสธ
  - ไม่มีช่อง path/query (เก็บเป็น origin เท่านั้น)
  - port ต้องเป็นเลข 1–65535
  - กัน duplicate (เทียบ scheme+host+port)
  - `https` + `443` = ค่าเริ่มต้นอยู่แล้ว → เตือนว่าไม่จำเป็น (หรือปุ่ม Add disabled)
  - `wss` + `443` **เพิ่มได้** (ไม่ใช่ค่าเริ่มต้น)
  - `http`/`ws` + `443` ยังต้องเพิ่มได้ (เพราะไม่อยู่ในค่าเริ่มต้น)
- Backend คงใช้ `tmbAddAllowedPortOrigin` / `tmbRemoveAllowedPortOrigin` / `tmbGetAllowedPortOrigins`
  แต่เปลี่ยนรูปแบบการรับค่าเป็น (host, scheme, port) หรือรับ origin ที่ normalize แล้ว

---

## 4) ไฟล์ที่ต้องแก้

| ไฟล์ | การเปลี่ยนแปลง |
|---|---|
| `App/TMA/scripts/local_security_tmb.sh` | ปิด HTTPS-Only / HTTPS-First ที่บังคับไว้ |
| `App/TMA/scripts/port_policy_tmb.sh` | เขียนใหม่ `TmbNonstandardPortThrottle` → default-deny ตามข้อ 3.1; ปรับ `IsAllowedException` ให้เทียบ scheme ตรงตัว; ปรับ Settings handler + TS UI เป็น dropdown |
| `tests/test-*.cjs` (ใหม่/เดิม) | assert marker ในสคริปต์ + ฟอร์มมี dropdown + ไม่มี `https_only_mode_enabled", base::Value(true)` |
| `TMOS-TMB-NETWORK-POLICY-PLAN.md` | อัปเดตผลหลังทำ |

**ไม่แตะ:** ระบบแจ้งเตือน (คงปิด), payload/Steam, tmesa

---

## 5) แผนทดสอบ

### 5.1 ระดับ patch (ก่อน build TMB)
- `bash -n` สคริปต์
- รัน patch กับ source tree ตัวอย่าง แล้ว grep marker:
  - `port_policy_tmb.sh` มี `TmbNetworkPolicy` / `https`+`443` / dropdown id
  - `local_security_tmb.sh` ไม่มี `https_only_mode_enabled", base::Value(true)`
- Node tests ใน `tests/` ผ่าน

### 5.2 Runtime (หลัง build TMB + image)
| ทดสอบ | คาดหวัง |
|---|---|
| `https://example.com` | เปิดได้ |
| `http://example.com` | บล็อก (ยังไม่อยู่ allowlist) |
| `https://example.com:8443` | บล็อก |
| `ws://example.com:8080` | บล็อก (จนกว่าจะเพิ่ม `ws`) |
| `wss://example.com:443` | บล็อก (จนกว่าจะเพิ่ม `wss`) |
| `wss://example.com:8443` | บล็อก (จนกว่าจะเพิ่ม `wss`) |
| เพิ่ม `wss / example.com / 8443` → `wss://example.com:8443` | เปิดได้ |
| เพิ่ม `https / 82.26.104.228 / 8085` → `https://82.26.104.228:8085` | เปิดได้ (ถ้าเซิร์ฟเวอร์มี TLS) |
| เพิ่ม `http / 82.26.104.228 / 8085` → `http://82.26.104.228:8085` | เปิดได้ |
| `http://127.0.0.1:8085` (ยังไม่อนุญาต) | บล็อก |
| เพิ่ม `http / 127.0.0.1 / 8085` | เปิดได้ |
| redirect จาก origin ที่อนุญาต → origin ที่ไม่อนุญาต | บล็อก |
| `https://any:443` | เปิดได้เสมอ |

---

## 6) การ build/rollout

1. patch สคริปต์ (ข้อ 4)
2. rebuild TMB ผ่าน pipeline เดิม:
   `App/TMA/scripts/build_tmb.sh` → `setup_tmb.sh` → `package_tmb.sh`
   (ใช้ Chromium source tree เดิม; เวลาขึ้นกับว่าจะ build เฉพาะ target ที่เปลี่ยนหรือทั้ง tree)
3. ตรวจ `TMOS-data/work/apps/TMB/browser` ว่าเป็น binary ใหม่
4. build image 1 รอบ (stage-tmos-apps จะ pack TMB เข้า media ตาม `config/app-versions.json`)
5. ติดตั้ง/ทดสอบบนเครื่องจริงตามตาราง 5.2

---

## 7) ความเสี่ยง + ทางถอย

| ความเสี่ยง | ผล | บรรเทา |
|---|---|---|
| ปิด HTTPS-Only → ลดความปลอดภัย | ผู้ใช้อาจเปิด http ได้ถ้าอนุญาตเอง | default-deny + allowlist เท่านั้น |
| localhost ที่เคยใช้ได้จะถูกบล็อก | เครื่องมือ dev ภายในใช้ไม่ได้จนกว่าจะเพิ่ม | เตรียม **seed allowlist** สำหรับบริการที่มีอยู่ (ต้องตัดสินใจ) |
| redirect ไป origin ที่ไม่อนุญาต | หน้าเว็บพังบางส่วน | เป็นพฤติกรรมตามสเปก; เพิ่ม origin ที่ต้องการ |
| websocket (ws/wss) | ถ้าไม่เพิ่มใน allowlist จะถูกบล็อก | มี dropdown `ws`/`wss` ให้เลือกเพิ่มได้โดยตรง |
| เว็บ IPv6-only | เพิ่มใน allowlist ไม่ได้ | ระบุเป็นข้อจำกัดที่ยอมรับ (ตามมติ) |
| Chromium อาจ upgrade/downgrade scheme เอง | http ที่อนุญาตอาจถูกเปลี่ยนเป็น https | ปิด https-first modes (ข้อ 3.2) |
| เวลา build TMB นาน | rollout ช้า | build เฉพาะ target ที่เปลี่ยน (ninja) ถ้าทำได้ |

**Rollback:** คืนไฟล์ 2 สคริปต์จาก backup, rebuild TMB, build image ใหม่

---

## 8) คำถามที่ต้องตัดสินใจก่อนทำ

1. ~~`http://host:443`~~ **สรุปแล้ว:** อนุญาตเฉพาะ `https` บน 443; `http`/`ws`/`wss` ต้องเพิ่มเองทั้งหมด
2. ~~`ws://` / `wss://`~~ **สรุปแล้ว:** เพิ่มใน dropdown (`ws`/`wss`) และจับคู่แบบ exact scheme
3. ~~seed allowlist~~ **สรุปแล้ว:** ไม่ seed — เริ่มจากว่างทั้งหมด
   และ **ห้ามแก้ระบบ host** (ดูข้อ 10)
4. ~~path~~ **สรุปแล้ว:** ไม่มี path — เก็บเฉพาะ scheme + host + port
5. ~~IPv6~~ **สรุปแล้ว:** ไม่รองรับ IPv6 — รับเฉพาะโดเมนและ IPv4

---

## 9.1) ข้อกำหนดเพิ่ม: ห้ามแตะระบบ host

- **ห้าม** แก้ `/opt/tmos/apps/tmb` บนเครื่อง host
- **ห้าม** แก้โปรไฟล์ TMB ของ host เช่น `~/.config/time-mini-browser/**`
  (รวม allowlist ที่มีอยู่ 13 รายการ)
- แก้เฉพาะ **source/patch ใน repo** (`App/TMA/scripts/...`) และ build artifact
  ที่จะถูก pack ลง image (`TMOS-data/work/apps/TMB/browser` → media)
- การทดสอบทำกับ **image ที่ติดตั้งใหม่** (หรือ VM/เครื่องจริงที่ติดตั้งจาก image) เท่านั้น
- allowlist เริ่มต้น = **ว่าง** (ผู้ใช้เพิ่มเองในระบบที่ติดตั้ง)

## 9) เฟสงาน (ประมาณ)

| เฟส | งาน | เวลา |
|---|---|---|
| 1 | แก้ `local_security_tmb.sh` + throttle ใหม่ | 40 นาที |
| 2 | แก้ Settings UI/handler (dropdown) | 40 นาที |
| 3 | tests + patch dry-run | 20 นาที |
| 4 | rebuild TMB (Chromium) | 1–3 ชม. (ขึ้นกับ incremental) |
| 5 | build image + ทดสอบตามตาราง | 1 ชม. |
