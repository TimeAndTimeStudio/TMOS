# แผน: TML — แบ่งหน้า mod, กรองเวอร์ชัน และกันกดติดตั้งซ้ำ

สถานะ: **ลงมือแล้ว (2026-11-17)** — ดูสรุปท้ายไฟล์
วันที่: 2026-11-17
อ้างอิง: `App/TML/web/js/app.js`, `App/TML/web/index.html`,
`App/TML/web/css/style.css`, `App/TML/src/server/routes.js`,
`App/TML/src/modrinth/api.js`

---

## 0) พฤติกรรมปัจจุบัน

1. **แสดงผลน้อย**
   - `runModSearch()` ขอ `limit=40` แล้ว `slice(0, 8)` → เห็นสูงสุด 8 รายการ
   - `runPackSearch()` ขอ `limit=8` ตรง ๆ
   - ไม่มี offset / ปุ่มเปลี่ยนหน้า แม้ backend `/api/modrinth/search`
     รองรับ `offset` และคืน `total` อยู่แล้ว
2. **mod ที่ไม่รองรับเวอร์ชันยังแสดง**
   - `runModSearch()` ไม่ส่ง `game=` และไม่กรอง `gameVersions`
   - กรองเฉพาะ side (`modSupportsSide`) แล้วตัด 8 รายการ
   - เพิ่งไปเจอตอนกด INSTALL ว่าไม่มีไฟล์สำหรับ Minecraft + Fabric
3. **กดดาวน์โหลดแล้วปิดทันที กดซ้ำได้**
   - ปุ่มในแถวถูก disable ตั้งแต่เปิด version picker
   - `closeVersionPicker()` (กด Cancel/คลิกพื้นหลัง) reset ปุ่มกลับเป็น INSTALL
     และ enable ทันที แม้ POST `/api/instances/:id/mods|packs` ยังทำงานอยู่
   - `pickVersionAndInstall()` ไม่มี state กันซ้ำ; POST รอบสองจึงเริ่มได้
     และอาจดาวน์โหลด/เขียนไฟล์ซ้ำ
   - resource packs และ shaders ใช้ฟังก์ชันชุดเดียวกัน จึงมีอาการเดียวกัน

---

## 1) เป้าหมาย

1. หน้า browse (Get mods / Get resource packs / Get shaders) ดึงผลลัพธ์
   ทั้งชุดที่ Modrinth คืนให้ (ไม่ตัดเหลือ 8) แล้วแบ่งหน้าฝั่ง client
   ด้วยปุ่มเลขสี่เหลี่ยมด้านล่าง ใช้ได้ทั้งตอนยังไม่พิมพ์ค้นหาและตอนค้นหา
2. ผลค้นหา mod แสดงเฉพาะที่รองรับ Minecraft เวอร์ชันของ instance
   (และ Fabric สำหรับ mods)
3. ปุ่มติดตั้งถูกล็อกจนกว่าคำขอจะจบจริง แม้ผู้ใช้ปิด modal ทันที
   ใช้กับ mods, resource packs และ shaders
4. ไม่แตะรายการที่ติดตั้งแล้ว (installed list) และไม่เปลี่ยนพฤติกรรม
   CHECK UPDATES / UPDATE ALL

---

## 2) ดึงผลทั้งหมด + แบ่งหน้าฝั่ง client

### 2.1 ค่าที่ใช้

- `const SEARCH_PAGE_SIZE = 20;`
- `const SEARCH_FETCH_LIMIT = 100;` (เพดานต่อ request ของ Modrinth)
- `const SEARCH_MAX_RESULTS = 10000;`
  เพดานตามขอบเขต offset ของ Modrinth (offset สูงสุด 10,000)
  ถ้าผลรวมจริงเกินนี้จะแจ้งว่าแสดงได้ไม่ครบ
- state แยกตาม panel:
  ```js
  const searchPaging = {
    mods: { query: '', page: 1, hits: [], total: 0, loaded: 0, loading: false },
    rp:   { query: '', page: 1, hits: [], total: 0, loaded: 0, loading: false },
    sp:   { query: '', page: 1, hits: [], total: 0, loaded: 0, loading: false },
  };
  ```
- เก็บ query/page/hits ไว้ในหน่วยความจำ; กดเปลี่ยนหน้า **ไม่ยิง API ใหม่**
- submit form → โหลดชุดใหม่, `page = 1`, ล้าง hits เดิม
- เปลี่ยน panel กลับมา → ใช้ hits/page เดิมถ้า query ไม่เปลี่ยน

### 2.2 การโหลดทั้งหมด

ฟังก์ชันกลาง `fetchAllSearchHits(panel, query, { signal })`:

1. ยิง request แรก `limit=100&offset=0`
   พร้อม `type`, `game`, และ `loader`/`side` (mods)
2. อ่าน `total_hits` แล้วตั้งเป้า `target = min(total_hits, SEARCH_MAX_RESULTS)`
3. วนขอหน้าถัดไปแบบต่อเนื่อง (ไม่ขนาน):
   `offset = 0, 100, 200, …` จนกว่า `hits.length >= target`
   หรือ response กลับมาไม่มี hit ใหม่
4. รวมผลและ deduplicate ด้วย `projectId`
5. อัปเดตข้อความโหลดระหว่างทาง:
   `Loading mods… 300/1200`
6. ถ้า `total_hits > SEARCH_MAX_RESULTS` **ไม่ต้องแสดงข้อความแจ้ง**
   (ผู้ใช้สั่งห้ามแสดง `Showing first 10,000 of …`) — ตัดเงียบที่ 10,000
7. ถ้า panel ถูกค้นใหม่ระหว่างโหลด → abort คำขอเดิมด้วย `AbortController`
   และทิ้งผลเก่า (กันผลลัพธ์ชุดเก่ามาทับ)

หมายเหตุด้านเวลา: ผลรวมระดับหลายพันรายการอาจใช้เวลาหลายวินาที
(ขอทีละ 100 แบบต่อเนื่อง) ระหว่างนั้นแสดง progress และเปิดให้กด SEARCH
คำใหม่/เปลี่ยน panel ได้ทันที; ถ้าช้าเกินไปสามารถลด `SEARCH_MAX_RESULTS`
โดยไม่ต้องแก้โครงสร้าง

ใช้ลำดับเดียวกันทั้ง `query === ''` (index `downloads`) และมีคำค้น
(index `relevance`) โดยไม่ต้องมีโค้ดแยกสองชุด

### 2.3 กรองก่อนแบ่งหน้า

- หลังโหลดครบ ให้กรอง `hit.gameVersions.includes(instance.minecraftVersion)`
  (ดู §3)
- ใช้รายการที่กรองแล้วเป็นแหล่งเดียวของการแบ่งหน้า
  (`pagedHits`, `pageCount = ceil(pagedHits.length / SEARCH_PAGE_SIZE)`)
- ถ้าผลรวมจริงต่างจาก `total_hits` ที่ API บอก ให้ยึดจำนวนที่กรองแล้ว

### 2.4 UI และปุ่มเลขหน้า

- แสดงผลเฉพาะหน้าปัจจุบัน (20 แถว) ไม่ render ทั้ง 10,000 แถว
- ใต้ผลลัพธ์มีแถบ pager:
  - ปุ่มสี่เหลี่ยมจัตุรัส ขนาดคงที่ เช่น 34×34 px, มุมโค้งเล็กน้อย
  - `PREV` / `NEXT` เป็นปุ่มสี่เหลี่ยมเช่นกัน
  - เลขหน้าแบบ window ไม่เกิน 7 ปุ่ม:
    `1 2 3 … 12 … 57` หรือ `1 … 10 11 [12] 13 14 … 57`
  - หน้าปัจจุบันมีสี accent (คลาส `.is-current`)
  - ปุ่มที่เกินช่วง disable
- ข้อความเหนือ pager: `Showing 221–240 of 1,148`
- ถ้า `pageCount <= 1` → ซ่อน pager
- ระหว่างโหลด → disable ปุ่มทั้งหมดและแสดงข้อความโหลดแทน pager
- กดเลขหน้า → เปลี่ยนเฉพาะ `page`, render ใหม่, `scrollIntoView({ block: 'nearest' })`
- CSS: `.search-pager` (flex, wrap, gap), `.search-pager button`
  (สี่เหลี่ยม, `min-width`/`height` เท่ากัน), `.search-pager .is-current`
- `ensureDefaultSearch()` ยังทำงานเหมือนเดิม เพราะผลลัพธ์มี child อยู่แล้ว

### 2.5 Cache

- เก็บผลไว้ต่อ panel + query + instance version
- เปลี่ยน instance หรือ Minecraft version → ล้าง cache
- ไม่ต้องมี TTL; กด SEARCH ซ้ำคำเดิมใช้ cache ได้
  แต่มีปุ่มบังคับโหลดใหม่ (เช่น กด SEARCH อีกครั้งขณะคำเดิม) ให้ล้าง cache ก่อน

---

## 3) กรองเวอร์ชันและ loader

### 3.1 Backend `/api/modrinth/search`

เพิ่ม query ที่ตรวจค่าแล้ว:

- `loader` → allowlist `fabric`
  → facet `categories:fabric`
- `side` → allowlist `client` / `server`
  → facet group เดียวแบบ OR:
  - client: `['client_side:required', 'client_side:optional']`
  - server: `['server_side:required', 'server_side:optional']`
- ยังคง facet `project_type:<type>` และ `versions:<game>` ตามเดิม
- ตอบกลับเพิ่ม `loader`, `side` ใน body เพื่อ debug

### 3.2 Frontend

- `runModSearch()` ส่ง `game`, `loader=fabric`, `side=currentModSide()`
- `runPackSearch()` ส่ง `game` ตามเดิม
- หลังได้ hits:
  - ทุกชนิด: ตัด hit ที่ไม่มี `gameVersions` หรือไม่รวมเวอร์ชัน instance
  - mods: ไม่ต้องเช็ก loader จาก hit เพราะ facet กรองมาแล้ว
    (search hit ไม่มี field loaders); ตอนติดตั้งยังกรองซ้ำเหมือนเดิม
- ข้อความว่าง:
  - mods: `No mods for Minecraft <version> + Fabric`
  - rp/sp: `No resource packs/shaders for Minecraft <version>`

### 3.3 หมายเหตุ

- การกรองฝั่ง client ทำก่อนคำนวณจำนวนหน้า
  หน้าสุดท้ายอาจมีไม่ครบ 20 รายการตามปกติ
- facet `game` ฝั่ง server ลดผลที่ไม่ตรงตั้งแต่ต้น
  และ client filter เป็น defensive check อีกชั้น
- ไม่เพิ่มการกรอง loader ฝั่ง client เพราะข้อมูล hit ไม่มี `loaders`
  และการติดตั้งมีการตรวจ `version.loaders.includes('fabric')` อยู่แล้ว

---

## 4) กันกดติดตั้งซ้ำ (mods / rp / sp)

### 4.1 State

```js
const pendingInstalls = new Map(); // key -> { button, projectId, kind, versionId }
function installKey(instanceId, kind, projectId) {
  return `${instanceId}:${kind}:${projectId}`;
}
```

### 4.2 Flow

- ตอนเปิด version picker: ปุ่มแถวยังเป็น `…` + disabled (เหมือนเดิม)
- ตอนกด INSTALL ใน modal:
  1. สร้าง key จาก instance + kind + projectId
  2. ถ้า `pendingInstalls.has(key)` → return (กันซ้ำ)
  3. `pendingInstalls.set(key, { button, projectId, kind, versionId })`
  4. ตั้งปุ่มแถวเป็น `INSTALLING…` + disabled
  5. disable ปุ่มทั้งหมดใน modal
  6. POST `/mods` หรือ `/packs`
     - กรณี `replaceFilename` (อัปเดตไฟล์เดิม) ใช้ `applyUpdate()` แต่ต้อง
       mark pending ด้วย key เดียวกันก่อนเริ่ม และ finally ลบ key เหมือนกัน
- สำเร็จ:
  - ลบ key
  - ปุ่มแถว → `INSTALLED` + disabled
  - เพิ่ม projectId ใน `installedProjects` set (ดู 4.4)
  - ปิด modal ด้วย `keepButton: true`
  - refresh list ตาม kind
- ล้มเหลว:
  - ลบ key
  - ปุ่มแถว → `INSTALL` + enabled
  - ถ้า modal ยังเปิด → แสดง `#versionPickError`
  - ถ้า modal ปิดไปแล้ว → `toast(err.message, { error: true })`

### 4.3 `closeVersionPicker()`

- รับ state ของ install ที่กำลังทำงาน:
  - ถ้า key นี้อยู่ใน `pendingInstalls` → **ห้าม** enable/reset ปุ่ม
    (คง `INSTALLING…` + disabled)
  - ถ้าไม่มีคำขอค้าง → reset เป็น `buttonDefault` ตามเดิม
- ปิด modal ระหว่างดาวน์โหลดได้ตามปกติ แต่คำขอไม่ถูกยกเลิก
  และปุ่มต้องไม่กลับมากดได้

### 4.4 กันสถานะ INSTALLED หาย

- `projectAlreadyInstalled()` ใช้ `instancesState.checks` ซึ่งอาจยังไม่มี
  โปรเจกต์ที่เพิ่งติดตั้ง (เฉพาะ path ที่ไม่ใช่ replace)
- เพิ่ม `installedProjects` (Set) key `${instanceId}:${kind}:${projectId}`
  - เติมเมื่อติดตั้งสำเร็จ
  - `projectAlreadyInstalled()` เช็ก set นี้ก่อน checks
  - key มี instanceId อยู่แล้ว จึงไม่ต้องล้างเมื่อสลับ instance

---

## 5) ไฟล์ที่ต้องแก้

| ไฟล์ | สิ่งที่แก้ |
|---|---|
| `App/TML/src/server/routes.js` | `/api/modrinth/search` รับ `loader`, `side`; สร้าง facets |
| `App/TML/web/js/app.js` | `fetchAllSearchHits` (วน offset 100), paging state + pager สี่เหลี่ยม, `runModSearch`/`runPackSearch` ส่ง game/loader/side, กรอง hit, `pendingInstalls`, `installedProjects`, `closeVersionPicker`, `pickVersionAndInstall` |
| `App/TML/web/css/style.css` | `.search-pager` และสถานะ disabled/current |
| `tests/test-tml-browse-pagination.cjs` | regression test ใหม่ |
| `tests/test-tml-install-pending.cjs` | regression test ใหม่ |

ไม่ต้องแก้ `index.html` ถ้า pager สร้างด้วย JS
(ยกเว้นต้องการ container id คงที่ — ไม่จำเป็น)

---

## 6) เทสต์

### 6.1 `tests/test-tml-browse-pagination.cjs`

- `app.js` มี `SEARCH_PAGE_SIZE = 20`, `SEARCH_FETCH_LIMIT = 100`,
  `SEARCH_MAX_RESULTS = 10000`
- มี `fetchAllSearchHits` และวน `offset` ด้วย `SEARCH_FETCH_LIMIT`
- mods ส่ง `game=`, `loader=fabric`, `side=`
- ไม่มี `slice(0, 8)` ใน search paths
- มีฟังก์ชัน render pager, ข้อความ `Showing` และคลาส `.is-current`
- เปลี่ยนหน้าไม่เรียก API (pager ใช้ `hits` ในหน่วยความจำ)
- `routes.js` มี `loaderRaw`/`sideRaw`, `categories:fabric`,
  `client_side:required`, `server_side:required`

### 6.2 `tests/test-tml-install-pending.cjs`

- มี `pendingInstalls = new Map()`
- `pickVersionAndInstall` มี guard `pendingInstalls.has(...)`
- `closeVersionPicker` ไม่ reset ปุ่มเมื่อ key ยัง pending
- มี `installedProjects` และ `projectAlreadyInstalled` เช็ก set นี้
- ครอบทั้ง `mods` และ `packs` (kind ถูกส่งเข้า key)

### 6.3 เทสต์เดิม

- `tests/test-tml-launch-*.cjs`, `test-tml-create-defaults.cjs` ต้องยังผ่าน
- full suite ต้องไม่เพิ่ม flake ใหม่

---

## 7) Packaging และ image

1. `./build/refresh-app-web.sh TML` (สคริปต์แทนทั้ง `web/` และ `src/`)
2. ตรวจ archive:
   - `web/js/app.js` มี `SEARCH_PAGE_SIZE`, `SEARCH_FETCH_LIMIT`
   - `src/server/routes.js` มี `client_side:required`
   - `web/index.html` ไม่เปลี่ยน
3. rebuild image รอบถัดไป

---

## 8) ขั้นตรวจรับ

1. เปิด instance → Get mods → ยังไม่พิมพ์ค้นหา
   - ระบบโหลดผลชุดใหญ่ (เห็นข้อความ `Loading mods… n/total`)
   - เมื่อเสร็จเห็น 20 รายการ + ปุ่มเลขสี่เหลี่ยม `1 2 3 …` ด้านล่าง
   - ทุก mod รองรับ Minecraft เวอร์ชัน instance + Fabric
   - กดเลขหน้าแล้วผลเปลี่ยนทันทีโดยไม่ขึ้นสถานะโหลด
2. พิมพ์คำค้นแล้ว SEARCH
   - ได้ผลชุดใหม่ เริ่มที่หน้า 1
   - เปลี่ยนหน้าได้เหมือนเดิม และ query เดิมยังอยู่
   - ไม่มีข้อความแจ้งเพดานผลลัพธ์ (ตัดเงียบที่ 10,000)
3. ค้น mod ที่มีเฉพาะเวอร์ชันอื่น → ต้องไม่แสดง
4. Get resource packs และ Get shaders
   - โหลดผลทั้งหมดและแบ่งหน้าแบบเดียวกัน
   - ทุกอันมีเวอร์ชันตรงกับ instance
5. กด INSTALL → เลือกเวอร์ชัน → กด INSTALL แล้วปิด modal ทันที
   - ปุ่มแถวยังเป็น `INSTALLING…` และกดไม่ได้
   - เมื่อเสร็จปุ่มเป็น `INSTALLED` และกดไม่ได้
   - ไม่มีไฟล์ซ้ำใน instance
6. ทำซ้ำกับ resource pack และ shader
7. ตัดเน็ตระหว่างติดตั้ง → ปุ่มกลับเป็น `INSTALL`,
   มี toast error และกดใหม่ได้
8. สลับ instance → สถานะ INSTALLED ของ instance ก่อนไม่รั่วมาที่ instance ใหม่

---

## 9) ความเสี่ยงและทางถอย

| ความเสี่ยง | การจัดการ |
|---|---|
| facet `side` ผิดรูปแบบจนผลว่าง | ทดสอบกับ Modrinth จริงก่อน; ถ้าไม่รองรับ ให้ถอด side facet และกรองฝั่ง client แทน |
| `total_hits` ไม่ตรงกับจำนวนที่กรองฝั่ง client | คำนวณจำนวนหน้าจาก hits ที่กรองแล้ว ไม่ใช้ `total_hits` ตรง ๆ |
| โหลดผลจำนวนมากใช้เวลานาน/กิน rate limit | ขอทีละ 100 แบบต่อเนื่อง, แสดง progress, เพดาน 10,000 ตาม offset ของ API และแจ้งเมื่อถูกตัด |
| หน่วยความจำโตถ้าเปิดหลาย panel/หลายคำค้น | cache ต่อ panel+query เดียว; คำค้นใหม่แทนที่ชุดเก่า |
| คำขอเก่ามาทับผลใหม่ | `AbortController` + request id ต่อ panel |
| ปุ่มค้าง `INSTALLING…` ถ้า promise ไม่จบ | ใช้ `try/finally` ลบ key และ reset ปุ่มเสมอ |
| ผู้ใช้ปิด modal แล้ว error มองไม่เห็น | toast เมื่อ modal ไม่ได้เปิดอยู่ |
| archive ใหม่แต่ image เก่า | ตรวจเวลา archive เทียบเวลา build ก่อนติดตั้ง |

ทางถอย: สำรอง `web/js/app.js`, `web/css/style.css`,
`src/server/routes.js` ก่อนแก้ (โปรเจกต์นี้ไม่ใช้ git)
แล้ว refresh archive กลับ

---

## 10) สรุปการลงมือ (2026-11-17)

- `web/js/app.js`
  - `fetchAllSearchHits()` วน `offset` ทีละ 100, dedupe ด้วย `projectId`,
    หยุดที่ `min(total, 10000)`, abort ได้ผ่าน `AbortController`
  - `searchState` + `renderSearchPage()` / `renderSearchPager()`:
    20 แถวต่อหน้า, ปุ่มเลขสี่เหลี่ยม, `…` gap,
    เปลี่ยนหน้าโดยไม่ยิง API
  - `runModSearch()` / `runPackSearch()` ใช้ `runBrowseSearch()` ร่วมกัน
  - กรอง `gameVersions` ของ instance ก่อนคำนวณหน้า
  - `pendingInstalls` / `installedProjects` + `try/finally` ใน
    `pickVersionAndInstall()`; ปิด modal ระหว่างโหลดไม่ทำให้ปุ่มกลับมากดได้
- `src/server/routes.js`: `/api/modrinth/search` รับ `loader`/`side`
  (allowlist) แล้วสร้าง facet `categories:<loader>` และ
  `[<side>_side:required, <side>_side:optional]`
- `web/css/style.css`: `.search-pager`, `.search-pager-buttons`,
  `.search-page` (34×34), `.search-page.is-current`, `.search-page-gap`
- เทสต์ใหม่: `tests/test-tml-browse-pagination.cjs`,
  `tests/test-tml-install-pending.cjs`
- full suite: 162/162 ผ่าน
- archive: `TMOS-data/output/apps/TML/tml-1.0.0.tar.gz`
  sha256 `d35dd682ed07535512a31578c28cdabd8fd030e0514e2c18bd109ace78d546ca`
