# TMGit — GitHub-Style Releases Implementation Plan

เอกสารแผนการพัฒนาฟีเจอร์ **Releases** (รูปแบบเดียวกับ GitHub Releases) สำหรับโปรเจกต์ **TMGit** โดยยังคงรักษาสถาปัตยกรรมหลักของระบบ: **100% Built-in Node.js stdlib + Git CLI เท่านั้น (ไม่ใช้ฐานข้อมูลภายนอก ไม่ใช้ npm package เสริม และป้องกัน XSS ด้วย `textContent` / `el()`)**

---

## 1. ภาพรวมฟีเจอร์ (Feature Overview)

ฟีเจอร์ **Releases** ช่วยให้ผู้ใช้สามารถประกาศเวอร์ชันสำคัญของ Repository (เช่น `v1.0.0`, `v2.1.0-beta`) พร้อมบันทึก Release Notes, ดาวน์โหลด Source Code Archive (`.zip` / `.tar.gz`) ของเวอร์ชันนั้นๆ และแนบไฟล์ Binary / Assets เพิ่มเติมได้เหมือนบน GitHub

### ความสามารถหลัก (Core Capabilities)
1. **Create Release & Git Tag:**
   - สร้าง Git Annotated Tag (หรือผูกกับ Tag/Commit ที่เลือก โดยค่าเริ่มต้นคือ `HEAD` หรือเลือกจากรายการ Commit)
   - กำหนด **Tag version** (เช่น `v1.0.0`), **Release title**, **Release notes** (คำอธิบาย)
   - ตัวเลือกสถานะ: **Pre-release** (เวอร์ชันทดสอบ) และ **Set as latest** (คำนวณอัตโนมัติหรือระบุเอง)
2. **Source Code Archives (Auto-generated via Git CLI):**
   - ทุก Release จะมีลิงก์ดาวน์โหลด `Source code (zip)` และ `Source code (tar.gz)` อัตโนมัติ
   - สร้างไฟล์แบบ Streaming สดจาก `git archive --format=zip` และ `git archive --format=tar.gz` โดยไม่ต้องเก็บไฟล์ซ้ำซ้อนบนดิสก์
3. **Release Assets (Binary / File Attachments):**
   - อัปโหลดไฟล์แนบประจำ Release ได้ (เช่น `.exe`, `.dmg`, `.apk`, `.zip`, `.pdf`)
   - แสดงขนาดไฟล์ และปุ่มดาวน์โหลด / ลบไฟล์แนบได้
4. **Release Management:**
   - แสดงรายการ Releases เรียงจากใหม่ไปเก่า พร้อม Badge `LATEST` (สีส้ม Accent) หรือ `PRE-RELEASE` (Muted/Warning)
   - แก้ไขข้อมูล Release (Title, Notes, Pre-release flag, เพิ่ม/ลบ Assets)
   - ลบ Release (ลบทั้งข้อมูล Metadata, ไฟล์ Assets, และลบ Git Tag ออกจาก Repository)
5. **Restore / Checkout from Release (บูรณาการกับ TMGit Revert):**
   - ปุ่มลัดให้สามารถกด **Restore to this release** เพื่อย้อนสถานะไฟล์ใน Repository ไปยัง Commit ของ Release นั้นได้ทันที (ใช้กลไก `revertToCommit` เดิมของ TMGit)

---

## 2. สถาปัตยกรรมการจัดเก็บข้อมูล (Storage Architecture — No Database)

เพื่อให้สอดคล้องกับกฎเหล็กของ TMGit ที่ไม่ใช้ Database และให้ข้อมูลทั้งหมดอยู่ในโฟลเดอร์ของ Repository (`data/repos/<name>/.git/`):

### 2.1 Git Tags (ใน Git Object Database)
- ทุก Release จะผูกกับ **Git Tag** จริงใน `refs/tags/<tag>`
- สร้างด้วยคำสั่ง `git tag -a <tag> <commit> -F -` (เก็บ Title เป็นบรรทัดแรกของ Tag message)
- ทำให้เวลา Clone repo ออกไปทาง Git CLI มาตรฐาน จะเห็น Tag ทั้งหมดครบถ้วน

### 2.2 Release Metadata & Assets (ภายใน `.git/tmgit-releases/`)
เก็บข้อมูลส่วนขยายที่ Git Tag ปกติเก็บไม่ได้ (เช่น `prerelease` flag, รายการไฟล์ `assets`, เวลาแก้ไข) ไว้ใน `.git/tmgit-releases/` ซึ่งไม่รบกวน Working Tree ของ Git:

```text
data/repos/<repo-name>/.git/
└── tmgit-releases/
    ├── index.json                  # หรือแยกไฟล์ต่อ tag: <encoded-tag>.json
    └── assets/
        └── <encoded-tag>/
            ├── app-linux-x64.tar.gz
            └── installer.exe
```

**โครงสร้าง JSON Metadata ต่อ Release (`.git/tmgit-releases/meta/<url-encoded-tag>.json`):**
```json
{
  "tag": "v1.0.0",
  "title": "v1.0.0 — Initial Public Release",
  "notes": "- Added core upload engine\n- Added history revert",
  "commit": "a1b2c3d4e5f6...",
  "shortCommit": "a1b2c3d",
  "prerelease": false,
  "createdAt": "2026-11-19T06:00:00.000Z",
  "updatedAt": "2026-11-19T06:00:00.000Z",
  "assets": [
    {
      "name": "tmgit-portable.zip",
      "size": 1048576,
      "uploadedAt": "2026-11-19T06:01:00.000Z"
    }
  ]
}
```
> **ข้อดี:** หากมีการสร้าง Tag จากภายนอกผ่าน Git CLI ระบบยังสามารถอ่าน Tag จาก `git for-each-ref refs/tags` แล้วนำมาแสดงเป็น Release พื้นฐานได้อัตโนมัติ (Graceful fallback)

---

## 3. การทำงานระดับ Git CLI (`server/git.js`)

เพิ่มฟังก์ชันใน `server/git.js` โดยใช้ `runGit` (Argument array 100%, ไม่มี shell interpolation):

1. **`listTags(dir)`**
   - คำสั่ง: `git for-each-ref --sort=-creatordate --format=%(refname:short)%x1f%(objectname)%x1f%(*objectname)%x1f%(creatordate:iso-strict)%x1f%(subject)%x1f%(body)%x1e refs/tags`
   - คืนค่ารายการ Tags ทั้งหมดพร้อม Commit SHA ที่ชี้ไป (`%(*objectname)` สำหรับ annotated tag หรือ `%(objectname)` สำหรับ lightweight tag)
2. **`createTag(dir, tag, targetSha, message)`**
   - คำสั่ง: `git [...identityArgs(), "tag", "-a", tag, targetSha, "-F", "-"]` (ส่ง message ทาง `stdin`)
3. **`deleteTag(dir, tag)`**
   - คำสั่ง: `git ["tag", "-d", tag]`
4. **`streamArchive(dir, treeIsh, format, prefix, dest)`**
   - คำสั่ง: `git ["archive", `--format=${format}`, `--prefix=${prefix}/`, treeIsh]`
   - รองรับ `format` เป็น `"zip"` หรือ `"tar.gz"` และ pipe `stdout` เข้า HTTP Response (`dest`) โดยตรงเหมือน `streamBlob()`

---

## 4. การออกแบบ REST API (`server/releases.js` & `server/routes.js`)

ทุก Endpoint อยู่ภายใต้ Host/Origin/Header Guard (`X-TMGit-Request: 1`) และการล็อก `withRepoLock(name, ...)`:

| Method | Endpoint | คำอธิบาย |
|---|---|---|
| `GET` | `/api/repos/:name/releases` | ดึงรายการ Releases ทั้งหมด (รวมสถานะ `isLatest`, จำนวนทั้งหมด, และรายการ Assets) |
| `POST` | `/api/repos/:name/releases` | สร้าง Release ใหม่ (`{ tag, title, notes, targetCommit, prerelease }`) |
| `GET` | `/api/repos/:name/releases/:tag` | ดึงรายละเอียดของ Release ตามชื่อ Tag |
| `PATCH` / `POST` | `/api/repos/:name/releases/:tag` | แก้ไข Release (`{ title, notes, prerelease }`) |
| `DELETE` | `/api/repos/:name/releases/:tag` | ลบ Release, ลบ Git Tag, และลบโฟลเดอร์ Assets ของ Tag นั้น |
| `GET` | `/api/repos/:name/releases/:tag/archive` | ดาวน์โหลด Source code (`?format=zip` หรือ `?format=tar.gz`) แบบ Streaming |
| `POST` | `/api/repos/:name/releases/:tag/assets` | อัปโหลดไฟล์แนบ (Multipart streaming ผ่าน `multipart.js` เดิม) เข้าสู่ Release |
| `GET` | `/api/repos/:name/releases/:tag/assets/:filename` | ดาวน์โหลดไฟล์ Asset ที่แนบไว้ |
| `DELETE` | `/api/repos/:name/releases/:tag/assets/:filename` | ลบไฟล์ Asset ออกจาก Release |

### กฎการตรวจสอบความถูกต้อง (Validation Rules & Error Codes)
- **`INVALID_TAG_NAME` (400):** ชื่อ Tag ต้องตรงตามแพทเทิร์น `^[A-Za-z0-9][A-Za-z0-9._/-]{0,63}$`, ห้ามมี `..`, ห้ามลงท้ายด้วย `.lock` หรือ `.`, ห้ามมีอักขระควบคุม (ตรวจสอบเสริมด้วย `git check-ref-format --allow-onelevel refs/tags/<tag>`)
- **`TAG_EXISTS` (409):** มี Tag ชื่อนี้อยู่แล้วใน Repository
- **`RELEASE_NOT_FOUND` (404):** ไม่พบ Release หรือ Tag ที่ระบุ
- **`ASSET_EXISTS` (409) / `ASSET_NOT_FOUND` (404):** จัดการไฟล์แนบซ้ำหรือไม่พบไฟล์

---

## 5. การออกแบบ UI/UX (`public/js/pages/releases.js`)

ยึดตาม Design System ของ TMGit (Dark mode `#0A0A0A`, พื้นผิว `#111`, ขอบเหลี่ยม `border-radius: 0`, สีส้ม `#FF4D00`, ฟอนต์ `Space Grotesk` + `JetBrains Mono`):

### 5.1 การเพิ่ม Tab ใหม่ในหน้า Repository (`public/js/pages/repo.js` & `main.js`)
- เพิ่มแท็บที่ 4 ต่อจาก Files: **`Upload` | `History` | `Files` | `Releases`**
- รองรับ Hash Route: `#repo/<name>/releases`

### 5.2 โครงสร้างหน้า Releases Tab
1. **Header Bar:**
   - ซ้าย: หัวข้อ `RELEASES` + Badge แสดงจำนวน Releases ทั้งหมด (เช่น `3 RELEASES`)
   - ขวา: ปุ่ม Primary **`New release`** (เมื่อคลิกจะเปิดฟอร์มสร้าง Release แบบ Inline Panel ด้านบน หรือสลับ View)
2. **Create / Edit Release Form Panel:**
   - **Tag version (Input):** เช่น `v1.0.0`
   - **Target Commit (Select Dropdown):** ดึงจากรายการ Commits ล่าสุด (ค่าเริ่มต้นคือ `HEAD (Current - <shortHash>)`)
   - **Release title (Input):** เช่น `v1.0.0 — Production Ready`
   - **Release notes (Textarea):** รองรับการพิมพ์หลายบรรทัด
   - **Assets Dropzone / File Picker (Optional):** เลือกไฟล์แนบที่จะอัปโหลดไปพร้อมกับการสร้าง Release
   - **Checkbox:** `This is a pre-release`
   - **Actions:** ปุ่ม `Publish release` (Primary) และ `Cancel` (Secondary)
3. **Release Card List (รายการ Releases แบบเดียวกับ GitHub):**
   - แต่ละการ์ดแสดง:
     - **ส่วนหัวการ์ด:** ชื่อ Release Title ขนาดใหญ่ + Badges:
       - `LATEST` (`.badge.accent` สีส้ม สำหรับ Release ล่าสุดที่ไม่ใช่ Pre-release)
       - `PRE-RELEASE` (`.badge.muted` สำหรับเวอร์ชันทดสอบ)
     - **แถบข้อมูล Meta (`.mono`):** ไอคอน Tag + ชื่อ Tag (`v1.0.0`) · ไอคอน Commit + Short Hash (`a1b2c3d`) · วันที่สร้าง (`formatDate`)
     - **ส่วนเนื้อหา (Release Notes):** แสดงข้อความบันทึกแบบรักษารูปแบบบรรทัด (`white-space: pre-wrap`)
     - **ส่วน Assets Box (พับ/กางได้ หรือแสดงเป็นรายการตารางย่อย):**
       - รายการไฟล์แนบแต่ละไฟล์ (ชื่อไฟล์ + ขนาดไฟล์ + ปุ่มดาวน์โหลด + ปุ่มลบไฟล์)
       - `Source code (zip)` — ดาวน์โหลดจาก `/archive?format=zip`
       - `Source code (tar.gz)` — ดาวน์โหลดจาก `/archive?format=tar.gz`
     - **ปุ่มจัดการ (Action Buttons มุมขวาบนของการ์ด):**
       - `Edit` (แก้ไข Title/Notes/อัปโหลด Asset เพิ่ม)
       - `Restore to this release` (ย้อนเวอร์ชันไฟล์ใน Repo ไปยัง Commit ของ Release นี้)
       - `Delete` (ยืนยันผ่าน `confirmDialog` ก่อนลบ)

### 5.3 SVG Icons ที่จะเพิ่มใน `public/js/ui.js`
- `tag`: ไอคอนป้ายราคา/แท็กสำหรับ Release และเวอร์ชัน
- `package` หรือ `archive`: ไอคอนสำหรับไฟล์ Source code (`.zip` / `.tar.gz`) และ Assets

---

## 6. แผนการแบ่งเฟสพัฒนาและทดสอบ (Implementation Phases)

สถานะการดำเนินงาน: **เสร็จสมบูรณ์ 100% (ทุก Step ผ่านการทดสอบ 48/48 tests)**

1. **[x] Step 1 — Backend Git & Error Codes:**
   - เพิ่ม Error codes (`INVALID_TAG_NAME`, `TAG_EXISTS`, `RELEASE_NOT_FOUND`, `ASSET_NOT_FOUND`, `ASSET_EXISTS`) ใน `server/errors.js`
   - เพิ่มฟังก์ชัน `listTags`, `createTag`, `deleteTag`, `streamArchive` ใน `server/git.js`
2. **[x] Step 2 — Release Service & API Routes:**
   - สร้าง `server/releases.js` จัดการการอ่าน/เขียน Metadata ใน `.git/tmgit-releases/`, การเชื่อมโยงกับ Git Tags, และการอัปโหลด/ดาวน์โหลด/ลบไฟล์ Assets
   - ผูก Endpoints ทั้งหมดเข้ากับ `server/routes.js`
3. **[x] Step 3 — Frontend Releases Tab & Styling:**
   - เพิ่มไอคอน `tag` และ `archive` ใน `public/js/ui.js`
   - สร้าง `public/js/pages/releases.js`
   - อัปเดต `public/js/pages/repo.js` และ `public/js/main.js` ให้รองรับแท็บ `releases`
   - เพิ่ม CSS สำหรับ Release Card, Notes block, และ Assets list ใน `public/css/app.css`
4. **[x] Step 4 — Automated Tests (`test/releases.test.js`):**
   - ทดสอบการสร้าง Release + ตรวจสอบว่า `git tag` ถูกสร้างขึ้นจริง
   - ทดสอบการป้องกันชื่อ Tag อันตราย (`../v1`, `.lock`, ชื่อซ้ำ)
   - ทดสอบการดาวน์โหลด `Source code (zip)` และ `Source code (tar.gz)` ว่าได้ไฟล์ Archive ที่ถูกต้อง
   - ทดสอบการอัปโหลด ดาวน์โหลด และลบไฟล์ Binary Assets ใน Release
   - ทดสอบการแก้ไขและลบ Release (ตรวจสอบว่าทั้ง Tag และ Assets ถูกลบสะอาด)
   - ทดสอบการ Restore repository to a release version
   - รัน `npm test` ทั้งชุดผ่าน 48/48 tests ครบถ้วน
   - รัน `npm test` ทั้งชุดเพื่อให้มั่นใจว่าฟีเจอร์เดิม (43 tests) และฟีเจอร์ใหม่ผ่าน 100%
