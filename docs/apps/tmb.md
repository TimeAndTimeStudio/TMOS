# TMB — Browser (modified Chromium, built by TMA)

อัปเดต 2026-11-19 · archive: `output/apps/TMB/browser/tmb-1.0.0.tar.gz`

## สิ่งนี้คืออะไร

TMB คือ browser shell ที่ปรับจาก Chromium ของ TMA — **ไม่มีโฟลเดอร์ `App/TMB`** โค้ด/สคริปต์อยู่ที่ `App/TMB/scripts/*_tmb.*` และ Chromium checkout อยู่ **นอก workspace** (ค่าเริ่มต้น `$HOME/chromium-tmb/src`; ปรับได้ด้วย `TMB_SRC`/`TMB_OUT`/`DEPOT_TOOLS`)

## Extension policy

TMB ไม่รองรับ browser extension/theme:
- ปุ่ม Add to Chrome / Download extension ใน Chrome Web Store จะถูกบล็อก
- ไฟล์ `.crx` ถูก cancel และขึ้นกล่อง "Not supported"
- Web Store install API ถูกปฏิเสธ (`NOT_PERMITTED`)
- patch: `App/TMB/scripts/block_extension_installs_tmb.cjs`

## โฟลเดอร์/ไฟล์ที่เกี่ยวข้อง

| พาธ | หน้าที่ |
|---|---|
| `App/TMB/scripts/build_tmb.sh` | build `//chrome:chrome` |
| `App/TMB/scripts/package_tmb.sh` | stage runtime ไป `work/apps/TMB/browser` |
| `App/TMB/pack.sh browser` | แพ็ก `tmb-1.0.0.tar.gz` (ตรวจ tmb/tmb-bin/TMB.desktop/tmb.svg/icudtl.dat/resources.pak) |
| `App/TMB/scripts/remove_google_ui_links_tmb.cjs` | ลบ browser-owned Google UI links (รายละเอียดใน [tmb-google-ui-links.md](../tmb-google-ui-links.md)) |
| `App/TMB/scripts/block_extension_installs_tmb.cjs` | บล็อก CRX/Web Store extension install + แจ้ง Not supported |
| `App/TMB/scripts/brand_*.sh` / `*_tmb.*` | การปรับ UI ที่เหลือ (brand, shields, settings, handoffs, dark scheme ฯลฯ) |

## Patch / Build / Package

```bash
# แก้ patch ที่ remove_google_ui_links_tmb.cjs หรือ *_tmb.* อื่นๆ
# build (jobs ตามแกน CPU)
bash App/TMB/scripts/build_tmb.sh --jobs 8
# stage + แพ็ก (ทีละขั้น)
bash App/TMB/scripts/package_tmb.sh
bash App/TMB/pack.sh browser
```

## Test / ตรวจก่อนใช้

- `node --test tests/test-tmb-*.cjs` (root) + ชุด relevant ใน `App/TMB/scripts`
- ตรวจ archive/hash: `tmb-bin` ใน build output ต้องตรงกับที่อยู่ใน archive (มี `build/audit-chromium-shells.cjs verify`)
- GUI จริง: error page, About, extension/settings, download + file chooser/show-in-folder ยังต้องทำงาน (ดู [project-status](../project-status-2026-11-12.md))
- แพ็กใหม่ **ไม่เท่ากับ** ติดตั้งทับในเครื่องพัฒนา — ต้องยืนยันบนระบบเป้าหมาย

## ข้อควรระวัง

- อย่า build ทับ/ใช้ cache ที่ไม่ใช่ของเครื่องนั้นโดยไม่ตรวจ fingerprint (Chroma build huge; cache ย้ายเครื่องไม่ได้)
- ขอบเขตการลบ Google UI ok ลิงก์อยู่ใน [tmb-google-ui-links.md](../tmb-google-ui-links.md); patch นี้ไม่บล็อก URL Google ที่ผู้ใช้เปิดเอง

ดูกฎร่วมระหว่างแอปที่ [developing-apps.md](../developing-apps.md) และภาพรวม shell ที่ [tma.md](tma.md)

## Typed URL defaults to HTTPS (2026-11-22)

- Address/search input without a scheme is resolved as `https://` from the
  start. `components/url_formatter/url_fixer.cc` now defaults schemeless input
  to `url::kHttpsScheme` instead of `url::kHttpScheme`.
- `components/omnibox/common/omnibox_features.cc` keeps
  `kDefaultTypedNavigationsToHttps` enabled, so the existing HTTPS-first
  navigation and fallback behavior still applies.
- Patch owner: `App/TMB/scripts/patch-tmb-source.cjs` (`https`) called by
  `App/TMB/scripts/https_typed_navigation_tmb.sh`.
- Regression test: `tests/test-tmb-https-default.cjs` (in preflight).
- The patch is applied to the Chromium checkout; a new TMB incremental
  build/package (`build_tmb.sh`, `package_tmb.sh`, `pack.sh browser`) is needed
  for the installed browser binary to include it.
