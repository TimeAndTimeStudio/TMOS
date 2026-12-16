# TMB: จุดเชื่อม GNOME/ระบบเดสก์ท็อปที่ไม่ใช่งานไฟล์

ตรวจซอร์สและ build configuration วันที่ 2026-11-02 โดยใช้ Chromium checkout `/home/timeandtime/chromium-tmb/src` รายการนี้เป็น static audit ไม่ใช่ผลดัก D-Bus ทุกการใช้งานจริง

Desktop Portal, xdg และ D-Bus เป็นช่องทางกลางของ Linux ผู้ให้บริการอาจเป็น GNOME หรือเดสก์ท็อปอื่น การพบช่องทางเหล่านี้ไม่ได้หมายความว่าส่งข้อมูลไปอินเทอร์เน็ต

## ผลตรวจเดิมก่อนปิดเพิ่มเติม: ส่งต่อไปแอปภายนอก

| ส่วน | พฤติกรรมใน TMB รอบนี้ | จุดอ้างอิงใน Chromium |
| --- | --- | --- |
| ลิงก์ `mailto:` | ดักใน `LaunchUrl` และ `LaunchUrlWithoutSecurityCheck` แล้วแสดงข้อความให้เปิดแอปอีเมล เขียนและส่งเอง จบก่อนเรียกตัวเปิดภายนอก | `chrome/browser/external_protocol/external_protocol_handler.cc`; แพตช์ของโครงการ `App/TMA/scripts/mailto_notice_tmb.cjs` |
| Protocol ภายนอกอื่น เช่น `tel:`, `magnet:` หรือ custom app scheme | ยังใช้ external protocol policy/dialog เดิม หากอนุญาตจะส่ง URL ให้ Desktop Portal `OpenURI` หรือ fallback `xdg-open` แอปปลายทางขึ้นกับ handler ที่ติดตั้งและตั้งค่า | `chrome/browser/external_protocol/external_protocol_handler.cc`, `chrome/browser/platform_util_linux.cc` |
| ตรวจ/ตั้ง browser หรือ scheme handler เริ่มต้น | ใช้ `xdg-settings` ซึ่งติดต่อระบบ desktop association ไม่ใช่การส่งอีเมล | `chrome/browser/shell_integration_linux.cc` |

`platform_util_linux.cc` ของ upstream ยังมี `xdg-email` เป็น fallback แต่ทางเข้าของ external protocol สองจุดถูกดักก่อนถึงมันสำหรับ `mailto:` ใน TMB การตรวจนี้ไม่ได้อ้างว่าลบ API upstream ทุกตัว หรือปิด web-based protocol handler ที่ผู้ใช้ลงทะเบียนไว้

## ผลตรวจเดิมก่อนปิดเพิ่มเติม: บริการเดสก์ท็อป

| ส่วน | ช่องทางและข้อมูล/การทำงาน | หมายเหตุ |
| --- | --- | --- |
| ธีมสว่าง/มืด | อ่าน `org.freedesktop.portal.Settings` | `ui/linux/dark_mode_manager_linux.cc` เป็นการอ่านธีม |
| การแจ้งเตือน | ส่ง notification ผ่าน `org.freedesktop.Notifications` หรือ Portal Notification | `chrome/browser/notifications/notification_platform_bridge_linux.cc`; TMB ปฏิเสธคำขอ website notifications ผ่าน `deny_notifications_tmb.cjs` แล้ว แต่ไม่ควรเหมารวมว่าการแจ้งเตือนภายใน browser ทุกชนิดหายไป |
| สถานะ idle/ล็อกจอ | ตรวจ ScreenSaver ของ freedesktop/GNOME | `ui/base/idle/idle_linux.cc` |
| กันพักจอขณะใช้งาน media/Wake Lock | GNOME SessionManager หรือ freedesktop PowerManagement/ScreenSaver Inhibit | `services/device/wake_lock/power_save_blocker/power_save_blocker_linux.cc` |
| ควบคุมสื่อจาก desktop | เปิด MPRIS service ให้ desktop อ่านสถานะสื่อและส่ง play/pause ฯลฯ | `components/system_media_controls/linux/system_media_controls_linux.cc`; ไม่ใช่ส่งลิงก์ไปเปิด media player ใหม่ |
| ตำแหน่งที่ตั้ง | มีเส้นทาง Location Portal และ NetworkManager ในซอร์ส ขึ้นกับ feature/permission/runtime | `services/device/geolocation/location_provider_linux_portal.cc`, `wifi_data_provider_linux.cc`; ยังไม่ได้ยืนยัน runtime ว่า TMB เรียกเส้นทางใดจริง |
| กุญแจเข้ารหัส | มี Secret Portal provider บน Linux ที่เปิด D-Bus ขึ้นกับการเลือก provider/runtime | `components/os_crypt/async/browser/secret_portal_key_provider.cc`; ไม่ได้ยืนยันว่ากำลังใช้ GNOME Keyring บนเครื่องนี้ |

## ส่วนที่ปิดตาม args.gn ของ TMB

- GTK/GLib/GIO: `use_gtk=false`, `use_glib=false`, `use_gio=false` จึงไม่ใช้ GTK UI หรือ GSettings ผ่าน GIO ของเส้นทางเหล่านี้
- ระบบพิมพ์: `enable_printing=false`, `enable_print_preview=false`, `enable_basic_print_dialog=false`, `use_cups=false`
- WebRTC PipeWire screen capture: `rtc_use_pipewire=false`

การปิด GTK/GIO ไม่ได้ปิด D-Bus หรือ Desktop Portal ทุกชนิด

## การปิดเพิ่มเติมตามคำขอผู้ใช้

แพตช์ `App/TMA/scripts/disable_desktop_handoffs_tmb.cjs` ปิดเส้นทางต่อไปนี้เฉพาะ checkout ของ TMB และเรียกทั้ง setup/build:

- External protocols ที่ไม่ใช่ไฟล์: ไม่ส่ง URL ให้ Portal/xdg; `mailto:` คงข้อความแจ้งใน TMB
- อ่านธีมเดสก์ท็อป: ใช้ dark theme ของ TMB โดยไม่ขอค่าผ่าน Settings Portal
- Desktop notifications: ไม่เริ่มบริการ แจ้งผล readiness ว่าไม่พร้อมโดยไม่ปล่อย callback ค้าง
- ScreenSaver monitor และ Wake Lock/Inhibit: ไม่เฝ้าสัญญาณและไม่ขอกันพักจอ
- MPRIS/media controls: ไม่เริ่มบริการ; เมธอดที่ notifier เรียกตรวจ properties ก่อนใช้ ป้องกัน crash เมื่อบริการถูกปิดและไม่กระตุ้น global-media-key fallback
- Global Shortcuts Portal: ไม่เริ่ม session; shortcut ภายในหน้าต่างไม่เปลี่ยน
- Location Portal และการสแกน Wi-Fi ผ่าน NetworkManager: คืน unavailable/ไม่มี scanner แทนติดต่อบริการ
- Secret Portal: คืนข้อผิดพลาดกุญแจไม่พร้อมหลังผู้ใช้ยืนยันรับผลกระทบต่อข้อมูลเดิม ไม่ลบข้อมูลและไม่เติม `--password-store=basic`
- GNOME Keyring/KWallet ผ่าน `FreedesktopSecretKeyProvider`: ปิดหลังผู้ใช้ยืนยันแยกโดยตรงแล้ว คืนข้อผิดพลาดผ่าน callback ไม่ปล่อยคำขอค้าง
- ตรวจ/ตั้ง default browser และ default scheme handler ผ่าน xdg-settings: คืน unknown/false
- Screenshot Portal ของ EyeDropper: ไม่สร้างตัวเลือกสีจากหน้าจอ (คืนไม่รองรับ) ไม่เปลี่ยน color input ปกติของหน้าเว็บ
- Dynamic Launcher Portal: ไม่ตรวจหรือสร้าง/ลบ launcher ของเว็บแอปที่ TMB ปิดการติดตั้งไว้แล้ว และคืนผล callback ว่าไม่พร้อม/ล้มเหลว

Secret Portal และ GNOME Keyring/KWallet ถูกยืนยันแยกและปิดครบแล้ว การปิดไม่ลบโปรไฟล์เดิม แต่ไม่ใช่การย้ายกุญแจเก่าไปกุญแจใหม่ ข้อมูลที่ต้องใช้กุญแจเดิมอาจอ่านไม่ได้ตามผลกระทบที่แจ้งก่อนยืนยัน

คง file chooser, เปิดไฟล์/โฟลเดอร์, downloads, file-transfer integration, Wayland/display, เสียง และอุปกรณ์ที่ browser ต้องใช้ ไม่ปิด D-Bus ทั้ง build เพราะระบบไฟล์ยังต้องใช้ Portal

ตรวจเพิ่มตามคำขอให้ปิดส่วนที่ไม่ใช้: คง `DbusMemoryPressureEvaluatorLinux` (แจ้ง RAM ต่ำผ่าน LowMemoryMonitor/MemoryMonitor) และ `SessionEndListenerLinux` (logout/shutdown) เพราะมีหน้าที่ใช้งานจริงสำหรับจัดการหน่วยความจำและจบรอบ browser อย่างเรียบร้อย จึงไม่อ้างว่าไม่มีการติดต่อบริการเดสก์ท็อปทุกชนิดเหลือเลย

Regression ตรวจการแพตช์ซ้ำและ fail ก่อนเขียนเมื่อ source anchors เปลี่ยน พร้อมยืนยันส่วน file/portal implementation ใน `platform_util_linux.cc` คง byte-identical

## ผลตรวจชุดสุดท้ายหลังปิดเพิ่มเติม

- Build/link/package/archive จริงสำเร็จ exit 0 ใน 139 วินาที รวมแพตช์ GNOME Keyring/KWallet, Dynamic Launcher และ EyeDropper แล้ว
- Regression `tests/test-tmb-mailto.cjs` และ `tests/test-tmb-desktop-isolation.cjs` ผ่าน 2 ชุด ไม่มี skip; shell/Node syntax ผ่าน
- `gzip -t` ของ archive ผ่าน
- Bundle: `/home/timeandtime/Documents/EDIT/TMOS-data/work/apps/TMB/browser`
- Archive: `/home/timeandtime/Documents/EDIT/TMOS-data/output/apps/TMB/browser/tmb-1.0.0.tar.gz`
- SHA-256 ล่าสุด: `2602d33410c75ab90bde0282c21674ce20ee2f76c0ec26ef9a53073f183e493d`
- Build log: `/home/timeandtime/Documents/EDIT/TMOS-data/log/TMA/build/20261102-223648-38210/output.log`
- ไม่ได้ติดตั้งทับแอปในเครื่อง
- การลอง headless ด้วย bundle ปกติไม่ใช่ผล runtime ผ่าน: แม้ส่ง temporary user-data-dir แต่ singleton ตอบ `Opening in existing browser session.` จึงอาจเปิดหน้าทดสอบใน session ที่มีอยู่ และไม่มี DOM/media result กลับมา ไม่ลองซ้ำ; การทดสอบ headless ที่แยกจริงต้องใช้ binary สำหรับ fixture ตาม `check_shields_tmb.cjs` ไม่ใช่ packaged browser
- ยังไม่ได้ตรวจคลิก GUI หรือดัก D-Bus บน GNOME จริงหลังแพตช์ จึงรายงานผล source regression และ build แยกจาก runtime

## ขอบเขตรอบตรวจแรก

รอบนี้เปลี่ยนเฉพาะพฤติกรรมลิงก์อีเมล ส่วนรายการอื่นเป็นรายงานตรวจ ยังไม่ได้ปิด external protocols หรือบริการ desktop อื่น ไม่แก้ file chooser, เปิดไฟล์/โฟลเดอร์, downloads หรือ file-transfer integration ตามขอบเขตที่ผู้ใช้ระบุ

Build เรียกแพตช์อีเมลทุกครั้งผ่าน `App/TMA/scripts/build_tmb.sh` และ setup เรียกผ่าน `setup_tmb.sh` เพื่อให้ incremental build ของ checkout เดิมได้การแก้ด้วย

## ผล build รอบลิงก์อีเมล (ก่อนปิดส่วนเพิ่มเติม)

- Build/link/package/archive จริงสำเร็จ exit 0 ใช้เวลา 161 วินาที
- Regression `node --test tests/test-tmb-mailto.cjs` ผ่าน ตรวจสอง entrypoints และการแพตช์ซ้ำ
- พบข้อความแจ้งอีเมลใน UTF-16 strings ของ `tmb-bin` ที่แพ็กแล้ว; ยังไม่ได้ทดสอบคลิกใน GUI จริง
- ตรวจ `gzip -t` ผ่าน
- Bundle: `/home/timeandtime/Documents/EDIT/TMOS-data/work/apps/TMB/browser`
- Archive: `/home/timeandtime/Documents/EDIT/TMOS-data/output/apps/TMB/browser/tmb-1.0.0.tar.gz`
- SHA-256: `da754fd8919ba270cd08d6a22eb2e1c21ea2c6a513e92b19942d4a26f7436e89`
- Log: `/home/timeandtime/Documents/EDIT/TMOS-data/log/TMA/build/20261102-222100-32291/output.log`
- ไม่ได้แทนที่แอปที่ติดตั้งในเครื่อง
