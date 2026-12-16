# แผน: ซ่อนขั้น "Resolving version", ลบ vanilla dead code และปรับ dropdown หน้า Create

สถานะ: **แผนเท่านั้น — ยังไม่ลงมือ (รอคำสั่ง)**
วันที่: 2026-11-17
อ้างอิง: `App/TML/web/js/app.js`, `App/TML/web/index.html`,
`App/TML/src/instance/launch.js`, `App/TML/src/instance/manager.js`,
`App/TML/src/instance/validate.js`

---

## 0) ข้อเท็จจริงที่ตรวจแล้ว

1. TML **ไม่มี vanilla** ตั้งแต่ชั้น validation
   - `validate.js` บังคับ `meta.loader === 'fabric'` (`SUPPORTED_LOADER`)
   - `fabricLoaderVersion` ถูกตรวจด้วย `safeVersionId()` ซึ่ง throw เมื่อค่าว่าง
   - `create.js` ใส่ `loader: 'fabric'` เป็นค่าเริ่มต้น
   - `export.js` / `import.js` รับเฉพาะ manifest ที่เป็น Fabric
2. ดังนั้นสาขา vanilla ใน `resolveLaunchVersion()`
   (`launch.js` บรรทัด 16–24, `source: 'vanilla'`) เป็น **dead code**
   ที่ไม่มีทางถูกเรียกจากพาธปกติ
3. ขั้น `resolve` ถูกส่งจาก backend เป็น stage เริ่มต้น
   (`manager.js` บรรทัด 274) และ frontend แปลงเป็นข้อความ
   "Resolving version…" (`app.js` บรรทัด 430)
4. ขั้นนี้มักจบในไม่กี่มิลลิวินาทีบน warm launch และไม่มีการดาวน์โหลดใด ๆ
   การแสดงเป็นขั้นแยกจึงสร้างความสับสนโดยไม่ให้ข้อมูลอะไรกับผู้ใช้

---

## 1) เป้าหมาย

1. ไม่มีข้อความ "Resolving version…" ปรากฏบนหน้าจอ **ทุกกรณี**
2. ไม่มี stage `resolve` ใน contract ของ launch progress อีกต่อไป
3. ลบสาขา vanilla ที่เป็น dead code และบังคับเงื่อนไข Fabric ให้ชัดเจน
4. พฤติกรรม overlay เดิมยังอยู่: แสดงทุกครั้งที่กด Start และค้างอย่างน้อย 1000 ms
5. หน้า Create ไม่มีเวอร์ชันฝังมาก่อน: ช่อง Minecraft/Loader ว่างจนกว่าลิสต์จะโหลดเสร็จ
6. เมื่อโหลดเสร็จ เติมเวอร์ชันล่าสุดให้อัตโนมัติ และถ้าโหลดเร็วกว่า 1 วินาที
   ให้คงสถานะว่าง/loading อย่างน้อย 1 วินาทีก่อนเติม
7. ปุ่ม CREATE ถูก disable ระหว่างโหลด และกลับมา enabled เมื่อโหลดเสร็จ

**ไม่ทำ:** เปลี่ยนลำดับขั้นอื่น, เปลี่ยนข้อความขั้น `metadata`/`client`/…,
เพิ่ม vanilla support, แตะ native binary ของ TML,
เปลี่ยนพฤติกรรม dropdown อื่น (Java runtime, log level, skin ฯลฯ)

---

## 2) การเปลี่ยนแปลง

### 2.1 `App/TML/web/js/app.js`

- ลบ key `resolve` ออกจาก `LAUNCH_STAGE_LABELS`
- เปลี่ยน `paintLaunchOverlay({ launching: true, stage: 'resolve', percent: 0 })`
  เป็น `stage: 'idle'` (ข้อความ "Preparing…")
- เพิ่ม guard ใน `paintLaunchOverlay()`: ถ้า `data.stage === 'resolve'`
  ให้ **ไม่วาดทับ** คงข้อความ/เปอร์เซ็นต์ล่าสุดไว้
  (กันกรณี frontend ใหม่ไปคุยกับ backend เก่าที่ยังส่ง `resolve`)

ผลลัพธ์: ช่วง resolve ผู้ใช้เห็น "Preparing…" ต่อเนื่อง แล้วกระโดดไป
"Checking game files…" เมื่อมีความคืบหน้าจริง

### 2.2 `App/TML/src/instance/manager.js`

- เปลี่ยน progress เริ่มต้นจาก
  `{ stage: 'resolve', percent: 0, ... }`
  เป็น `{ stage: 'idle', percent: 0, ... }`

### 2.3 `App/TML/src/instance/launch.js`

- ลบสาขา `if (loaderVersion === '') { ... source: 'vanilla' ... }`
- ถ้า `loaderVersion === ''` ให้ throw `ValidationError`
  code `INVALID_INSTANCE_META` พร้อม message
  "Launching requires a Fabric loader version"
  (ไม่ fallback ไป vanilla เงียบ ๆ)
- คงโครงสร้างที่เหลือไว้: ใช้ cache ก่อน, ถ้าไม่มี/เก่าให้ `fabric.install()`
  แล้วอ่านซ้ำ, คืน `source: 'fabric'`

### 2.4 เทสต์

- อัปเดต `tests/test-tml-launch-overlay.cjs`
  - assert ว่า `LAUNCH_STAGE_LABELS` ไม่มี `resolve`
  - assert initial paint ใช้ `stage: 'idle'`
  - assert มี guard ที่ไม่วาดทับเมื่อ stage เป็น `resolve`
  - คง assert เดิมเรื่อง 1000 ms / ไม่มี delayed reveal
- เพิ่ม `tests/test-tml-launch-stage.cjs`
  - อ่าน `launch.js` และ assert ว่าไม่มี `source: 'vanilla'`
  - assert ว่า `manager.js` ไม่มี `stage: 'resolve'`
  - กัน regression ในอนาคตแบบ grep-level (ไม่ต้องรัน Electron)

---

## 3) หน้า Create: ไม่มีค่าเริ่มต้น + loading ขั้นต่ำ 1 วินาที

### 3.1 `App/TML/web/index.html`

ลบค่าเวอร์ชันที่ฝังใน markup ของหน้า Create:

- `#createMcDropdown .dropdown-value` → เนื้อหาว่าง (ลบ `1.20.1`)
- `#createMc` → `value=""`
- `#createFabricDropdown .dropdown-value` → เนื้อหาว่าง (ลบ `0.15.7`)
- `#createFabric` → `value=""`
- เพิ่ม `id="createSubmitBtn"` ให้ปุ่ม `<button class="btn btn-primary" type="submit">CREATE</button>`
  เพื่อให้ JS สั่ง disable ระหว่างโหลดได้
- เพิ่มช่อง `.dropdown-filter` ให้ dropdown Loader (เดิมมีเฉพาะ Minecraft)
  เพื่อให้พิมพ์เวอร์ชันเองได้เมื่อโหลดลิสต์ไม่สำเร็จ

คง `<p class="dropdown-empty">Loading list…</p>` ไว้ เพราะเป็นข้อความในเมนู
เมื่อผู้ใช้เปิด dropdown ก่อนลิสต์มาถึง

### 3.2 `createDropdown()` ใน `app.js`

- เพิ่ม option `blankUntilLoaded: true` ใช้เฉพาะ dropdown Minecraft/Loader
- `syncLabel()`: ถ้า `loaded === false` และ `valueInput.value === ''`
  และเป็น dropdown ที่ตั้ง flag นี้ → แสดงข้อความว่าง (ไม่ใส่ `—`)
- `setOptions()` / `markFailed()` ตั้ง `loaded = true` ตามเดิม
- ถ้า `markFailed()` และเป็น dropdown ที่ตั้ง flag นี้ → คงข้อความว่าง
  (ไม่ใส่ `—`) เพื่อไม่ให้ผู้ใช้เข้าใจว่าได้เวอร์ชันแล้ว
- dropdown อื่นไม่เปลี่ยน: ยังใช้ `—` หรือ placeholder ที่ตัวเองตั้งไว้

### 3.3 `loadCatalogOptions()`

- เปลี่ยนจาก fetch ต่อกันเป็นชุดเดียวด้วย `Promise.allSettled`
  (Minecraft + Fabric พร้อมกัน)
- เพิ่มค่าคงที่ `CATALOG_MIN_LOADING_MS = 1000`
- เริ่มจับเวลาเมื่อเริ่ม fetch; เมื่อผลครบทั้งคู่:
  - ถ้ายังไม่ครบ 1000 ms → รอส่วนที่เหลือก่อน
  - ถ้าเกิน 1000 ms แล้ว → เติมทันที ไม่หน่วงเพิ่ม
  - แล้วจึงเรียก `setOptions()` + `setDefaultFromOptions()` ของแต่ละฝั่ง
- ฝั่งที่สำเร็จตั้ง `catalogState.<kind> = true`; ฝั่งที่ fail เรียก `markFailed()`
  และคง `false` เพื่อให้เปิดหน้า Create ครั้งถัดไปลองใหม่
- จัดการปุ่ม CREATE ในฟังก์ชันนี้เอง
  - เริ่มโหลด: `createSubmitBtn.disabled = true`
  - จบโหลด (ครบหรือ fail อย่างน้อยหนึ่งฝั่ง): `disabled = false`
  - ถ้าทุกฝั่งสำเร็จ: ล้าง `#createError`
- กันเรียกซ้อนด้วย promise ตัวเดียว (`catalogPromise`) เผื่อผู้ใช้เปิด/ปิดหน้าถี่
- `openCreatePage()` ตั้งสถานะปุ่มตาม `catalogState` ด้วย
  (ยังไม่โหลดเสร็จ → disable, โหลดแล้ว → enable)
- ถ้า catalog โหลดไว้แล้ว (เปิดหน้า Create ซ้ำ) → เติมค่าทันที
  ไม่หน่วง 1 วินาที เพราะไม่มีสถานะ loading ให้แสดง

### 3.4 เลือกเวอร์ชันล่าสุด

- Minecraft: เรียง `ids` ด้วย `compareVersionsDesc()` ก่อน `setOptions()`
  เพื่อไม่ต้องพึ่งลำดับจาก API
- Fabric: คงการ sort แบบ desc ที่มีอยู่
- `setDefaultFromOptions()` เลือก `options[0]` ซึ่งก็คือเวอร์ชันล่าสุด

### 3.5 ระหว่างที่ยังโหลดไม่เสร็จ

- ช่อง dropdown ว่าง และยังกดเปิดได้; ในเมนูเห็น "Loading list…"
- **ปุ่ม CREATE ถูก disable ระหว่างโหลด** เพื่อกันผู้ใช้กดแล้วเจอ error
  "Pick a Minecraft version and a loader version first"
  - ตั้ง `id="createSubmitBtn"` ให้ปุ่ม CREATE ใน `index.html`
  - `loadCatalogOptions()` เปิดโหลด → `createSubmitBtn.disabled = true`
  - โหลดครบ (ทั้งสองฝั่งสำเร็จ) → `disabled = false`
  - ถ้าโหลดฝั่งใดฝั่งหนึ่ง fail → re-enable ปุ่ม
    เพราะ dropdown รับการพิมพ์เวอร์ชันเองได้
    และแสดงคำเตือนใน `#createError`
    "Couldn't load the version list — type a version manually."
- ถ้าโหลด fail: ช่องคงว่าง เปิดเมนูเห็น "Failed to load the list"
  และเปิดหน้า Create ใหม่จะลองโหลดอีกครั้ง

### 3.6 เทสต์

- เพิ่ม `tests/test-tml-create-defaults.cjs`
  - `index.html`: ไม่มี `1.20.1` / `0.15.7` ในบล็อก create,
    hidden input ทั้งสองมี `value=""`, และมี `id="createSubmitBtn"`
  - `app.js`: มี `CATALOG_MIN_LOADING_MS = 1000`, `blankUntilLoaded`,
    `Promise.allSettled`, การเรียงด้วย `compareVersionsDesc`,
    และการ `disabled = true` ระหว่างโหลด / `false` หลังโหลดเสร็จ
  - ไม่มี `setPlaceholder('1.20.1')` หรือค่า default อื่นกลับมา

---

## 4) Packaging และ image

การแก้ `src/*` ต้องอัปเดต archive ของ TML ด้วย ไม่ใช่แค่ `web/`

1. ขยาย `build/refresh-app-web.sh`
   - หลังแทน `web/` ให้แทน `src/` ด้วย **เฉพาะ TML**
   - ตรวจแล้วว่า `App/TML/src` มี 48 ไฟล์ ตรงกับ `tml-1.0.0/src/` ใน archive
     (ต่างกันแค่ directory entry) และ `run-tml.sh` รัน
     `node --experimental-default-type=module "$ROOT/src/index.js"` ตรง ๆ
     จึงเป็น JS ล้วน ไม่มี native binary ฝังใน `src`
2. รัน `./build/refresh-app-web.sh TML`
   - script อัปเดต `RESTORED-SHA256SUMS` ให้เอง
3. ตรวจ archive:
   - `tar -xzOf .../tml-1.0.0.tar.gz tml-1.0.0/src/instance/launch.js | grep vanilla` → ต้องไม่พบ
   - `tar -xzOf ... tml-1.0.0/web/js/app.js | grep "Resolving version"` → ต้องไม่พบ
   - `tar -xzOf ... tml-1.0.0/web/index.html | grep "1.20.1"` → ต้องไม่พบในบล็อก create
   - `tar -xzOf ... tml-1.0.0/web/index.html | grep "createSubmitBtn"` → ต้องพบ
   - `tar -xzOf ... tml-1.0.0/web/js/app.js | grep "CATALOG_MIN_LOADING_MS = 1000"` → ต้องพบ
4. rebuild image รอบถัดไป (image ปัจจุบัน `e5d9afd3…` ยังไม่มีทั้ง fix overlay
   1 วินาทีและ fix รอบนี้ เพราะ archive ถูก refresh หลัง build)

---

## 5) ขั้นตรวจรับ

1. `node --test tests/test-tml-launch-overlay.cjs tests/test-tml-launch-stage.cjs
   tests/test-tml-create-defaults.cjs` ผ่าน
2. ติดตั้ง image ใหม่ แล้วเปิด TML
3. กด Start instance ที่มี Fabric profile แล้ว (warm launch)
   - overlay ต้องขึ้นทุกครั้ง
   - ต้องไม่เห็นคำว่า "Resolving version" แม้แต่แวบเดียว
   - overlay ต้องอยู่ครบอย่างน้อย 1 วินาที
4. ลบ Fabric profile ของ instance (cold resolve) แล้วกด Start
   - ระหว่างสร้าง profile ต้องเห็น "Preparing…" ไม่ใช่ "Resolving version…"
   - หลังจากนั้นต้องเห็นขั้น `Checking game files…` ตามปกติ
5. ทดสอบ instance ที่ metadata ผิด (ไม่มี `fabricLoaderVersion`)
   - ต้องได้ error `INVALID_INSTANCE_META` ไม่ใช่เปิดแบบ vanilla
6. หน้า Create ครั้งแรกหลังเปิดแอป (ยังไม่มี cache)
   - ปุ่ม CREATE ต้อง disabled ตั้งแต่เปิดหน้า
   - ช่อง Minecraft/Loader ต้องว่าง ไม่มี `1.20.1`/`0.15.7`
   - เปิดเมนูระหว่างรอ ต้องเห็น "Loading list…"
   - หลังครบ ~1 วินาที ต้องเติมเวอร์ชันล่าสุดทั้งสองช่อง
     และปุ่ม CREATE ต้องกลับมา enabled
   - เทียบกับรายการ release ล่าสุดของ Mojang ว่าตรงกัน
7. เปิดหน้า Create ซ้ำ → ต้องเติมค่าทันที (ไม่หน่วงอีก 1 วินาที)
   และปุ่ม CREATE enabled ทันที
8. จำลองเน็ตช้า → เมื่อโหลดเสร็จต้องเติมทันที ไม่บวกเวลาหน่วงอีก
9. ตัดเน็ตแล้วเปิดหน้า Create → ช่องว่าง เปิดเมนูเห็น "Failed to load the list"
   ปุ่ม CREATE กลับมา enabled และขึ้นคำเตือน
   "Couldn't load the version list — type a version manually."
   และเปิดหน้าใหม่แล้วลองโหลดอีกครั้ง

---

## 6) ความเสี่ยงและทางถอย

| ความเสี่ยง | การจัดการ |
|---|---|
| frontend ใหม่เจอ backend เก่าใน image เก่า | guard ไม่วาดทับเมื่อ stage เป็น `resolve` |
| archive ถูกแทน `src` แล้วเพี้ยน | เทียบรายการไฟล์ก่อน/หลัง และรัน health + Start หนึ่งครั้ง |
| มี instance เก่าที่ `fabricLoaderVersion` ว่าง | ไม่มีในระบบจริงเพราะ validation/import บังคับอยู่แล้ว; ถ้าเจอจะได้ error ชัดเจนแทนการเปิดเกมผิดวิธี |
| ลืม rebuild image | เช็ก sha256/เวลา archive เทียบกับเวลา build ก่อนติดตั้ง |
| ผู้ใช้กด CREATE ก่อนลิสต์โหลดเสร็จ | ปุ่ม CREATE disabled ระหว่างโหลด; ฝั่งโหลด fail จึง re-enable พร้อมคำเตือนให้พิมพ์เวอร์ชันเอง |
| การหน่วง 1 วินาทีทำให้รู้สึกช้า | หน่วงเฉพาะครั้งแรกที่ต้อง fetch จริง; ครั้งถัดไปใช้ cache และเติมทันที |
| ค่า default หายจนผู้ใช้ไม่รู้จะเลือกอะไร | หลังโหลดเสร็จเติมเวอร์ชันล่าสุดให้อัตโนมัติ |

ทางถอย: สำรองไฟล์ 4 ไฟล์ (`web/js/app.js`, `web/index.html`,
`src/instance/manager.js`, `src/instance/launch.js`) ก่อนแก้
(โปรเจกต์นี้ไม่ใช้ git) แล้วค่อย refresh archive กลับ
