# แผนนำทางฟอร์มติดตั้ง tt-installer: `y` / `r` / `b`

วันที่: 2026-11-19
สถานะ: **แก้โค้ดแล้ว — ยังไม่ build image**
แก้จาก: `docs/tmos-installer-reconfigure-plan-2026-11-19.md` (ฉบับก่อน)

## 1) สิ่งที่ต้องการ

หน้าตั้งค่าติดตั้งตอนนี้ถามรวดเดียวแล้วเริ่มติดตั้งทันที ต้องการให้เป็น
**wizard ทีละค่า** ที่ยืนยัน/ย้อนกลับได้:

1. เลือก disk แล้วขึ้น `y` หรือ `r`
2. หลังจากเลือกค่าในทุกขั้นถัดมา ขึ้น `y` หรือ `r` หรือ `b`
3. `b` = ย้อนกลับไปค่าก่อนหน้า เพื่อแก้ค่านั้น
4. **ไม่มี `n`** แล้ว
5. ไม่มีอะไรถูกเขียนลงดิสก์ก่อนกด `y` ที่ขั้นสุดท้าย

## 2) ความหมายของปุ่ม

| ปุ่ม | ความหมาย | มีที่ขั้น |
|---|---|---|
| `y` (หรือ Enter) | ยอมรับค่า ไปขั้นถัดไป | ทุกขั้น (ขั้น review ต้องพิมพ์ `y`) |
| `r` | กรอกค่าเฉพาะขั้นนั้นใหม่ (ค่าอื่นคงเดิม) | ทุกขั้น |
| `b` | ย้อนกลับไปขั้นก่อนหน้า โดยคงค่าที่เคยใส่ไว้เป็นค่าเริ่มต้น | ทุกขั้นยกเว้น disk |

- `r` ที่ขั้น disk = เลือก disk ใหม่; ตอนยังไม่พบ disk ให้กด Enter เพื่อสแกนซ้ำ
- `b` ไม่มีที่ขั้น disk เพราะไม่มีขั้นก่อนหน้า
- ไม่มี `n`: ทั้ง `Ctrl+C` และ `Ctrl+D` ถูกปิดระหว่างฟอร์ม
  (ไม่มีปุ่มยกเลิกจากผู้ใช้; จบฟอร์มแล้วกด `y` ที่ review เท่านั้น)
- Enter ที่รายการ disk ไม่ยกเลิก แต่ให้เลือกเลขใหม่/สแกนซ้ำ
- ค่าที่พิมพ์ไม่ตรง `y`/`r`/`b` → พิมพ์บรรทัดตัวเลือกซ้ำ ไม่ไปต่อ

## 3) ผังหน้าจอ

### 3.1 ขั้น disk

```text
----------------------------------------------------------------
  Configure installation
----------------------------------------------------------------
  minimum size   4 GiB

  No. Disk                Size
   1) /dev/sda            238.5 GiB
   2) /dev/nvme0n1        476.9 GiB

  The selected disk will be erased.
  Disk number:
```

ถ้ายังไม่พบ disk:

```text
  No eligible installation disks were detected.
  Press Enter to rescan:
```

- Enter หรือพิมพ์อะไรก็ได้ = สแกน `/sys/block` ใหม่แล้ววนกลับมาแสดงรายการ
- `Ctrl+D` ถูกปิด: พิมพ์เตือนแล้วถามซ้ำ; EOF จาก pipe/non-tty เท่านั้นที่จบ

- Enter บนบรรทัดว่างตอนยังไม่มี disk ที่เลือก = ถามเลขซ้ำ ไม่ยกเลิก
- ถ้ามี disk เดิม (กลับมาจากขั้นอื่น) prompt เป็น `Disk number [1] (Enter keeps):`

หลังเลือกเลข:

```text
  disk  /dev/nvme0n1 (476.9 GiB)  ALL DATA WILL BE ERASED
  [Y] next  [r] re-enter
```

### 3.2 ขั้นค่าอื่น

```text
  1) Minimal
  2) GNOME
  3) Server (Minimal + SSH server)
  Installation type [1]: 2
  profile  GNOME   [Y] next  [r] re-enter  [b] back
```

```text
  Graphics driver target [detected]: 2
  graphics  intel   [Y] next  [r] re-enter  [b] back
```

```text
  Username: time
  username  time   [Y] next  [r] re-enter  [b] back
```

- แสดงชื่อขั้น + ค่าที่เพิ่งเลือก สั้น ๆ บรรทัดเดียว
- ไม่พิมพ์รหัสผ่านจริง: `password  ********   [Y] next ...`
- ค่าที่ไม่เกี่ยวกับ profile จะไม่ถูกถามและไม่ถูกแสดง
- กด `b` แล้วขั้นก่อนหน้าจะแสดงค่าที่เก็บไว้ทันทีพร้อม
  `[Y] next  [r] re-enter  [b] back` โดยไม่ถามค่าใหม่ก่อน
  (`r` จึงค่อยลงไปถามค่าเฉพาะขั้นนั้น)

### 3.3 ขั้นสรุปก่อนติดตั้ง

```text
----------------------------------------------------------------
  Review installation
----------------------------------------------------------------
  disk           /dev/nvme0n1  (476.9 GiB)   ALL DATA WILL BE ERASED
  type           GNOME
  graphics       intel
  wi-fi          on
  bluetooth      off
  tmgit          -
  name           Time And Time
  username       time
  hostname       tmos
  password       ********

  [Y] install   [b] back to password
```

- `b` ที่ขั้นนี้ย้อนไปขั้น password โดยแสดง `********` พร้อม
  `[Y] next  [r] re-enter  [b] back`; `y` = คงรหัสเดิม, `r` = ล้างแล้วถามใหม่,
  `b` = ย้อนต่อและล้างรหัสที่เก็บไว้
- `y` = เขียนไฟล์รหัสผ่านชั่วคราว แล้วเรียก `tt-install-target`
- Enter ว่างที่ review **ไม่** เริ่มติดตั้ง ต้องพิมพ์ `y` เท่านั้น
- ก่อนวาดให้เรียก `clear_install_screen()` เพื่อเริ่มที่บรรทัดบน
  (ฟังก์ชันนี้เงียบเมื่อไม่มี tty ตาม test เดิม)

## 4) ลำดับขั้น

```text
0  disk
1  profile
2  graphics      (gnome)
3  wi-fi         (gnome + intel)
4  bluetooth     (gnome + intel)
5  tmgit         (server)
6  name
7  username
8  hostname
9  password
10 review
```

ขั้นที่มีเงื่อนไขถูกคำนวณสดจากค่าปัจจุบัน ไม่เก็บ list ตายตัว:

```c
static bool tt_step_visible(enum tt_step step, const struct tt_install_settings *s);
static enum tt_step tt_step_next(enum tt_step step, const struct tt_install_settings *s);
static enum tt_step tt_step_prev(enum tt_step step, const struct tt_install_settings *s);
```

ผลที่ต้องได้:

| สถานการณ์ | พฤติกรรม |
|---|---|
| `b` จาก profile | กลับไป disk และแสดง disk เดิมทันที (`r` ค่อยถามเลขใหม่) |
| เปลี่ยน gnome → minimal | ข้าม gpu/wi-fi/bluetooth และ reset ค่าเป็น `none`/`off` |
| `b` จาก name (หลัง profile=server) | กลับไป tmgit และแสดงค่าเดิม |
| `b` จาก password | กลับไป hostname และแสดงค่าเดิม; password ถูกล้าง |
| `b` จาก review | กลับไป password และแสดง `********` (ยังไม่ล้าง) |
| `b` ที่ password (revisit) | ย้อนต่อและล้าง password |
| `r` จากขั้นไหนก็ได้ | ถามค่าเฉพาะขั้นนั้นใหม่ ค่าอื่นคงเดิม |
| `r` ที่ review | ไม่มีแล้ว — review มีแค่ `y` และ `b` |

## 5) โครงสร้างข้อมูล

```c
struct tt_install_settings {
    char disk_name[128];
    uint64_t disk_size_bytes;
    char profile[16];      /* minimal | gnome | server */
    char gpu[16];          /* none | amd | intel */
    char wifi[8];          /* on | off */
    char bluetooth[8];     /* on | off */
    char tmgit[8];         /* on | off */
    char full_name[128];
    char username[32];
    char hostname[64];
    char password[256];
};

enum tt_step { TT_STEP_DISK, TT_STEP_PROFILE, TT_STEP_GPU, TT_STEP_WIFI,
               TT_STEP_BLUETOOTH, TT_STEP_TMGIT, TT_STEP_NAME, TT_STEP_USERNAME,
               TT_STEP_HOSTNAME, TT_STEP_PASSWORD, TT_STEP_REVIEW, TT_STEP_COUNT };

enum tt_action { TT_ACTION_NEXT, TT_ACTION_RESTART, TT_ACTION_BACK };
```

ฟังก์ชัน:

```c
static void tt_settings_defaults(struct tt_install_settings *s);
static enum tt_action tt_confirm_step(const char *label, const char *value,
                                      bool allow_back);
static enum tt_action tt_step_disk(struct tt_install_settings *s, bool revisit);
static enum tt_action tt_step_profile(struct tt_install_settings *s, bool revisit);
...
static enum tt_action tt_step_password(struct tt_install_settings *s, bool revisit);
static enum tt_action tt_step_review(struct tt_install_settings *s);
static int configure_installation(struct tt_install_settings *s);
```

ลูปหลัก:

```c
enum tt_step step = TT_STEP_DISK;
for (;;) {
    enum tt_action action = run_step(step, &settings);
    if (action == TT_ACTION_NEXT)      step = tt_step_next(step, &settings);
    else if (action == TT_ACTION_BACK) step = tt_step_prev(step, &settings);
    else if (action == TT_ACTION_RESTART) { /* step ถามค่าเดิมซ้ำเอง */ }
    if (step == TT_STEP_COUNT) break;   /* review ตอบ y แล้ว */
}
```

## 6) การจัดการสถานะที่ต้องระวัง

| กรณี | ต้องทำ |
|---|---|
| `r` | แต่ละ step วนถามค่าเดิมซ้ำ; ไม่ `memset` struct และไม่สแกนดิสก์ใหม่ |
| `b` จาก profile → disk | เก็บ disk เดิมไว้เป็นค่าเริ่มต้นถ้ายังอยู่ในรายการ |
| disk เดิมหายไป | ไม่มีค่าเริ่มต้น บังคับเลือกเลขใหม่ |
| disk ถูก mount ระหว่างฟอร์ม | `collect_install_disks()` กรองออกอยู่แล้ว จึงไม่ปรากฏ |
| profile เปลี่ยน | reset gpu/wifi/bluetooth/tmgit ที่ไม่เกี่ยวกับ profile |
| `b` ออกจาก password | `memset` password ก่อนถาม hostname |
| `Ctrl+D` บน terminal | `clearerr` แล้วถามซ้ำ (ไม่ยกเลิก) |
| EOF จาก pipe/non-tty (ไม่มี tty) | จบแบบยกเลิกเพื่อไม่ให้ automation วนไม่จบ; ผู้ใช้จริงกดไม่ได้ |
| `Ctrl+C` ระหว่างฟอร์ม | ติดตั้ง `SIG_IGN` ให้ไม่ทำอะไร |
| ข้อความยาวเกิน buffer | พิมพ์เตือนแล้วถามใหม่ ไม่ยกเลิก (`tt_read_wizard_line`) |
| password ว่างแล้วกด Enter | ไม่นับเป็นครั้งที่ผิด ถามใหม่ไม่จำกัด |
| password ผิดจริง 3 ครั้ง | `EXIT_FAILURE` ไม่เริ่มติดตั้ง (ไม่เขียนดิสก์) |
| ไม่พบ disk ที่ติดตั้งได้ | แสดงข้อความแล้วรอ Enter เพื่อสแกนซ้ำ (ไม่ยกเลิก) |
| Ctrl+C | `SIG_IGN` ระหว่างฟอร์ม (ไม่ยกเลิก) และไม่มีไฟล์ชั่วคราวค้าง |


ไฟล์รหัสผ่าน `/run/tmos-install-password.XXXXXX` สร้าง **หลัง** review
ตอบ `y` เท่านั้น จึงไม่มีไฟล์ค้างเมื่อกด `r` หรือ `b`

## 7) ไฟล์ที่ต้องแก้ (ยังไม่ลงมือ)

| ไฟล์ | การเปลี่ยนแปลง |
|---|---|
| `installer/src/main.c` | เพิ่ม struct/enum, แตก `preview_disk_selection()` เป็น step handler + loop, เพิ่ม `tt_confirm_step()` |
| `installer/tests/test_installer.c` | เพิ่ม unit test ตามข้อ 8 |
| `tt-install-target` | ไม่แก้ (argv/env เดิมทุกตัว) |
| `runtime/config/initrd-overlay/*` | ไม่แก้ |

ขนาดโดยประมาณ: +180 / -80 บรรทัด ใน `main.c`
ไม่เพิ่ม dependency และไม่แตะ ABI ของ `tt-install-target`

## 8) Tests ที่ต้องเพิ่ม

1. `test_confirm_step_parsing`
   - `y`, `Y`, `yes`, Enter → NEXT
   - `r`, `R` → RESTART
   - `b`, `B` → BACK (เมื่อ `allow_back`)
   - `b` เมื่อ `allow_back=false` → invalid แล้วถามซ้ำ
   - `n` → invalid (ต้องไม่ถูกตีความเป็นอะไร)
2. `test_step_visibility`
   - minimal: ไม่มี gpu/wifi/bluetooth/tmgit
   - gnome+amd: มี gpu ไม่มี wifi/bluetooth
   - gnome+intel: มี gpu/wifi/bluetooth
   - server: มี tmgit
3. `test_step_next_prev_skip_conditionals`
   - `b` จาก name ข้ามขั้นที่ซ่อนอยู่ไปขั้นที่มองเห็นจริง
4. `test_back_from_password_clears_password`
5. `test_restart_only_reasks_current_field`
   - `r` ที่ profile/password กลับมาถามเฉพาะค่านั้น ค่าอื่นคงเดิม
   - disk prompt ตอบว่างตอนยังไม่มี disk ต้องถามซ้ำ
6. `test_review_hides_password`
   - capture stdout: ไม่มีรหัสผ่านจริง, มี `ALL DATA WILL BE ERASED`
7. `test_cancel_before_password_file`
   - Enter ที่รายการ disk แล้วไม่มีไฟล์ `/run/tmos-install-password.*`
8. คง test เดิมทั้งหมด (safe token, bounded input, event tracking, status)

## 9) ผลกระทบและความเสี่ยง

| ความเสี่ยง | ระดับ | ทางลด |
|---|---|---|
| ฟอร์มยาวขึ้น (10 ขั้น + บรรทัดยืนยัน) | ต่ำ | บรรทัดยืนยันสั้น 1 บรรทัด, จอ 24 แถวพอ |
| กด `b` แล้วค่าเดิมหลุด | กลาง | เก็บ struct ไว้ ไม่ reset ตอน back |
| conditional step ทำให้ `b` กระโดดผิด | กลาง | คำนวณ prev จากค่าปัจจุบันทุกครั้ง + test ข้อ 3 |
| ไม่มี `n` แล้วผู้ใช้หาทางออกไม่เจอ | ต่ำ | ตั้งใจปิดทั้ง `Ctrl+C`/`Ctrl+D`; ต้องจบฟอร์ม (kiosk installer) |
| ลืม zero password ตอน back/re-enter | กลาง | zero ก่อนถาม password รอบใหม่ และก่อนออกจาก password step |
| non-tty ค้างที่ลูป | กลาง | EOF = cancel ทุก prompt |

ไม่แตะ: profile gating, graphics policy, `resolv.conf` fallback,
`server-apps`, `gzip|cpio`, `TMSteam.desktop` — อยู่ใน `tt-install-target`

## 10) ลำดับงานเมื่อได้รับอนุมัติ

1. เพิ่ม struct/enum + `tt_settings_defaults()`
2. เพิ่ม `tt_confirm_step()` และ step visibility/next/prev
3. แยก step handler ทีละขั้นจากโค้ดเดิม (คงข้อความ validation เดิม)
4. เปลี่ยน `preview_disk_selection()` เป็นลูป
5. เพิ่ม tests ข้อ 8 แล้วรัน `make -C installer test`
6. รัน `bash build/preflight-tests.sh`
7. รออนุมัติก่อน build image

## 11) สถานะ

- แผนปรับตามคำสั่งแล้ว: ตัด `n`, เพิ่ม `b`, ยืนยันทุกขั้นด้วย `y`/`r`
  (ล่าสุด: `r` = กรอกใหม่เฉพาะค่านั้น, review ไม่มี `r`, disk Enter ต้องถามซ้ำ,
  ไม่พบ disk มี rescan, `Ctrl+C`/`Ctrl+D` ถูกปิด, ไม่มีปุ่มยกเลิกจากผู้ใช้)
- แก้ `installer/src/main.c` แล้ว: เพิ่ม `tt_install_settings`, `tt_step_*`,
  `tt_confirm_step()`, conditional next/prev และหน้าสรุป review
- เพิ่มเทสต์ใน `installer/tests/test_installer.c` ครบตามข้อ 8
  (parsing, visibility, skip, password clear, per-field re-enter, empty Enter,
  overlong input, explicit review y, cancel)
- `make -C installer test` และ `bash build/preflight-tests.sh` ผ่านทั้งหมด
- ยังไม่ build image

## 12) ทางเลือกที่ยังเปิดอยู่

ถ้าไม่ต้องการหน้าสรุปสุดท้าย (ข้อ 3.3) สามารถให้ `y` ที่ขั้น password
เริ่มติดตั้งทันที ซึ่งตัดขั้น `TT_STEP_REVIEW` ออกได้
แต่จะเสียจุดยืนยันครั้งสุดท้ายก่อนลบดิสก์

## 13) บันทึกการลงมือ (2026-11-19)

- `installer/src/main.c`: แทน `preview_disk_selection()` ด้วย
  `configure_installation()` + step handler; ค่าเริ่มต้นยังเป็น Minimal,
  Wi-Fi off, Intel Bluetooth on, TMGit off
- `b` จาก review กลับไป password และล้างรหัสผ่านเดิม
- `r` จากขั้นใดก็ได้ reset ค่าทั้งหมดและสแกน disk ใหม่
- EOF ทุก prompt = ยกเลิก (ไม่สร้างไฟล์รหัสผ่าน)
- ไฟล์ `/run/tmos-install-password.XXXXXX` สร้างหลัง review ตอบ `y` เท่านั้น

## 14) บันทึกการลงมือ (2026-11-20) — revisit mode

- ทุก step รับ `bool revisit`; `configure_installation()` เปิด `revisit_mode`
  เมื่อมี `TT_ACTION_BACK` ครั้งแรก จากนั้นขั้นที่已回答แล้วจะแสดงค่าเดิมก่อน
- `y` = คงค่าเดิมและไปต่อ, `r` = ลงไปถามเฉพาะขั้นนั้น, `b` = ย้อนต่อ
- `tt_step_disk`, `tt_step_username`, `tt_step_hostname`, `tt_step_password`
  เพิ่ม guard ค่าเดิม; disk เป็นขั้นแรกจึงไม่มี `b`
- password: `y` คงรหัส, `r` ล้างแล้วถามใหม่, `b` ล้างก่อนย้อน
- เพิ่มเทสต์ revisit ใน `installer/tests/test_installer.c`
  (`y` คงค่า, `r` ถามใหม่, `b` ย้อน, password keep/clear) และ guard ใน
  `tests/test-installer-options.cjs`
