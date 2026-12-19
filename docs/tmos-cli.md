# tmos-cli: การทำงาน การใช้งาน และการแก้ไข

คู่มือนี้อธิบาย native CLI renderer ที่ใช้แสดงความคืบหน้าของ build/update/pack และตัวติดตั้ง `tt-install` สำหรับผู้เรียกใช้งานและผู้พัฒนา

## ส่วนประกอบและลำดับทำงาน

```text
build/update/pack script
  └─ tma_ui.sh → with-cli-box.sh
       └─ tmos-cli.sh ensure → compile/reuse TMOS-data/tools/tmos-cli
            └─ tmos-cli run → เรียกคำสั่งลูก, อ่าน event, เก็บ log และวาดหน้าจอ
                 └─ cli_core.c → primitives วาดกรอบ/แถวที่แชร์กับ tt-installer
```

- `build/tmos-cli.sh` สร้าง native binary จาก `build/tmos-cli.c`, `build/cli_core.c` และ `build/cli_core.h` ด้วย C17 และ warning แบบเข้มงวด แล้วเขียนไฟล์ชั่วคราวก่อนเปลี่ยนชื่อเป็น `TMOS_DATA_ROOT/tools/tmos-cli` หาก source ใหม่กว่า binary จะ compile ใหม่
- `App/TMB/scripts/tma_ui.sh` เป็น API ของ shell scripts สำหรับเริ่ม UI, วางแผน stage และส่ง event/progress ส่วน `build/with-cli-box.sh` เปิด run ปกติและจัดการ plain fallback
- `build/tmos-cli.c` จัดการ process ลูก, signals, terminal, event stream, log และ metadata; `build/cli_core.c` วาดกรอบ/ข้อความ/แถบ progress และคำนวณความกว้างตัวอักษร
- `installer/src/main.c` มี state machine ของตัวติดตั้งเอง แต่ใช้ `cli_core.c` สำหรับวาดส่วนกลาง จึงต้องตรวจทั้ง CLI และ `tt-install` เมื่อเปลี่ยน renderer ที่แชร์

หน้าจอขั้นตอนจะแสดงรายการที่ลงทะเบียนไว้เป็น TODO จนกว่าจะส่ง `plan_lock`; หลังล็อกแผนแล้ว stage ที่ไม่อยู่ในแผนหรือถูกส่งซ้ำเป็นข้อผิดพลาด การส่งแผนให้ครบก่อนล็อกช่วยไม่ให้จำนวนแถวเปลี่ยนระหว่างทำงาน

## ใช้งาน

### เรียกงานผ่าน `with-cli-box.sh`

นี่คือทางหลักสำหรับ shell script ที่ต้องการหน้าความคืบหน้า, log และ metadata:

```bash
build/with-cli-box.sh \
  --title 'Example check' \
  --root "$PWD" \
  --sudo none \
  -- bash -c 'printf "checking\n"; sleep 1'
```

เปลี่ยน `--sudo required` เมื่องานต้องใช้สิทธิ์ผู้ดูแลจริง อย่าใช้ `sudo` รอบทั้ง CLI; runner จะขอ authentication ก่อนเริ่มงานเมื่อจำเป็น และดูแลอายุสิทธิ์ระหว่าง run

### เรียก native runner โดยตรง

```bash
build/tmos-cli.sh run \
  --title 'Example check' \
  --root "$PWD" \
  --sudo none \
  -- bash -c 'printf "checking\n"; sleep 1'
```

รูปแบบคำสั่งคือ `tmos-cli run --title TITLE --root ROOT [--sudo=none|required] -- COMMAND [ARG...]`. `--` แบ่ง options ของ runner ออกจากคำสั่งลูก

### Stage ซ้อนสำหรับสคริปต์ลูก

ใช้ `scope` เมื่อ runner หลักกำลังทำงานอยู่และต้องการให้สคริปต์ลูกเป็น stage ย่อย:

```bash
build/tmos-cli.sh scope \
  --events "$TMOS_CLI_EVENT_FILE" \
  --parent "$TMOS_CLI_CURRENT_STAGE" \
  --entry "$PWD/build-child.sh" \
  -- bash "$PWD/build-child.sh"
```

Scope กำหนด environment สำหรับ stage ปัจจุบันให้ลูก, รอ process จบ, ส่งต่อการยกเลิก และปิด stage แม้คำสั่งลูกล้มเหลว ปกติ `tma_ui.sh` ทำส่วนนี้ให้; ใช้คำสั่งตรงเมื่อพัฒนา integration หรือทดสอบเท่านั้น

### ส่งแผนและ progress events

สร้างไฟล์ event แล้วลงทะเบียน stage ทั้งหมดก่อนล็อกแผน:

```bash
cli="$TMOS_DATA_ROOT/tools/tmos-cli"
events="$TMOS_CLI_EVENT_FILE"

"$cli" event --events "$events" --kind plan_stage --id compile --label 'Compile'
"$cli" event --events "$events" --kind plan_lock
"$cli" event --events "$events" --kind stage --id compile --label 'Compile' --state RUN
"$cli" event --events "$events" --kind phase --stage-id compile --phase-id ninja --label 'Ninja' --weight 1
"$cli" event --events "$events" --kind progress --stage-id compile --phase-id ninja --completed 3 --total 10 --unit tasks --source counter
"$cli" event --events "$events" --kind stage --id compile --label 'Compile' --state DONE
```

สถานะ stage ที่ใช้ทั่วไปคือ `TODO`, `RUN`, `DONE`, `FAIL` และ `SKIP`; ระบุ `--reason` ให้ `SKIP` เพื่อบอกเหตุผล ฟิลด์ event ที่ใช้กับ API นี้ ได้แก่ `plan_stage`, `plan_lock`, `stage`, `phase`, `progress`, `prompt`, `artifact` และ `job`

ใช้ `command` เพื่อรัน process พร้อมจับ stdout/stderr และแปลง output ที่รองรับเป็น progress:

```bash
"$cli" command \
  --events "$events" --stage-id compile --phase-id ninja \
  --label 'Ninja compile' --parser ninja --unit tasks \
  -- ninja -C out/TMB -j8 chrome
```

เมื่อใช้ parser ที่ต้องทราบจำนวนรวม เช่น `dnf5-packages` หรือ `squashfs-info`, กำหนด `TMOS_CLI_PROGRESS_TOTAL` ก่อนเรียก `command`. หากเครื่องมือไม่มีรูปแบบ progress ที่รู้จัก ให้รายงาน counter จริงผ่าน `event --kind progress`; อย่าเพิ่ม progress ตามเวลาที่ผ่านไป

รายงานไฟล์ส่งมอบด้วย `event --kind artifact --path /absolute/path/to/file.img`; runner ใช้ artifact event แสดงพาธ image ในผลสรุป

## หน้าจอและ terminal

- ค่าเริ่มต้นใช้กล่อง progress เมื่อมี controlling TTY, `TERM` ไม่ใช่ `dumb` และหน้าจออย่างน้อย 14 แถว × 64 คอลัมน์ หากเงื่อนไขไม่ครบจะใช้ plain mode; `TMOS_CLI_MODE=plain` บังคับ plain mode
- กล่องใช้ alternate screen และ reset scroll region/origin mode ก่อนวาด เพื่อไม่ให้ scroll region จากคำสั่งก่อนหน้าตัดพื้นที่วาด เมื่อจบจะคืน buffer, terminal modes และ cursor
- renderer ประกอบ frame ก่อนเขียนลง terminal: เริ่ม frame ด้วยการซ่อน cursor (`\033[?25l`) และ**คงซ่อนไว้ตลอด**ที่กล่องครองหน้าจอ — ไม่มีการ show กลับระหว่าง frame (เคยทำให้ cursor กระพริบค้างที่แถวล่างทั้ง build); การย้ายตำแหน่งใช้ CUP แทน newline เพื่อไม่ให้จอเลื่อน สุดท้ายคืน cursor (`\033[?25h`) พร้อมปิด alternate screen ตอนออกจากกล่อง
- locale ที่รองรับ UTF-8 ใช้กรอบ Unicode; locale ที่ไม่รองรับใช้ ASCII. `NO_ATTR=1` ปิด attributes เช่น bold/color โดยไม่เปลี่ยน layout
- ระหว่างงานกล่อง progress terminal input ถูกกรองผ่าน termios (ตัด `ICANON/ECHO/ISIG` ฯลฯ) เพื่อไม่ให้ตัวอักษรตกเข้า process ลูก; ทุกอย่างใช้ escape ANSI/DEC มาตรฐาน (`\033[?1049`, `\033[?25l/h`, `\033[?12l/h`, `\033[?6l`, `\033[r`) โดยไม่พึ่งพา OSC ใดๆ ของ multiplexer; เมื่อจบงานแบบ interactive ต้องกด Enter เพื่อปิดผลลัพธ์ ส่วน batch ที่ stdin/stdout ไม่ใช่ TTY จะไม่รอ Enter
- **ขัดจังหวะด้วย Ctrl+C (SIGINT)**: ส่ง SIGINT ไปยัง process group ของงานลูกทันที; ถ้าลูก (เช่น QEMU ที่ค้าง หรือ ssh/dnf ที่ค้าง) ยังไม่ตายภายใน 3 วินาที จะส่ง `SIGTERM` ไปทั้ง process tree (รวม process group ที่ซ้อนกัน เช่น tmos-cli `command`) และภายใน 8 วินาทีจะส่ง `SIGKILL` — กด Ctrl+C ซ้ำครั้งที่สอง = force quit ทันที. หน้าจอ "Press Enter to close" ยังปิดได้ด้วย Ctrl+C
- หากคำสั่งลูกขอรหัสผ่าน จะส่ง foreground terminal ให้ prompt ก่อน แล้วนำกลับไปให้ runner หลัง prompt ปิด

## Environment และไฟล์ผลลัพธ์

| ตัวแปร | หน้าที่ |
|---|---|
| `TMOS_SOURCE_ROOT` | ระบุต้นไม้ source ที่ใช้ค้น CLI และค่าเริ่มต้นของ data root |
| `TMOS_DATA_ROOT` | ราก tools/logs/cache/output; ค่าเริ่มต้นจากตำแหน่ง source ตาม wrapper |
| `TMOS_CLI_MODE` | กำหนด `plain` เพื่อบังคับโหมดข้อความ; หากไม่ใช่ `plain` ระบบเลือกจาก TTY/ขนาด terminal |
| `TMOS_CLI_SUDO_POLICY` | `none` หรือ `required`; wrapper ของแต่ละงานกำหนดตามสิทธิ์ที่ต้องใช้ |
| `TMOS_CLI_OWNER` | กลุ่มงานใน path log เช่น `TMOS`, `TMF` หรือ `TMS` |
| `TMOS_CLI_OPERATION` | ชื่องานย่อยใน path log เช่น `build`, `update` หรือ `pack` |
| `NO_ATTR` | ตั้งเป็น `1` เพื่อปิด text attributes ในกล่อง |

ตัวแปรภายใน runner เช่น `TMOS_CLI_SESSION`, `TMOS_CLI_RUN_DIR`, `TMOS_CLI_LOG_FILE`, `TMOS_CLI_EVENT_FILE`, `TMOS_CLI_CURRENT_STAGE` และ `TMOS_CLI_MODE_EFFECTIVE` ถูกส่งต่อไปยัง shell scripts เพื่อให้รายงาน progress; โดยทั่วไปไม่ควรกำหนดเองจาก command line

สำหรับ run ปกติ ผลอยู่ใน:

```text
TMOS_DATA_ROOT/log/<owner>/<operation>/<run-id>/
├── output.log       # stdout/stderr ของคำสั่งลูก
├── events.jsonl     # stage, phase, progress, prompt และ artifact events
└── metadata.json    # เวลา, exit code, สถานะ, stages, phases และ artifacts
```

plain fallback อาจมีเพียง `output.log` และ `metadata.json` แบบสรุป โดยไม่สร้าง event stream เต็มรูปแบบ ดู path `Full log` จากหน้าผลลัพธ์เป็นหลัก

## พัฒนาและแก้ปัญหา

| อาการ | จุดตรวจและแนวทาง |
|---|---|
| CLI binary ไม่มีหรือเก่า | รัน `build/tmos-cli.sh ensure`; ตรวจ `cc` และ permission ของ `TMOS_DATA_ROOT/tools`. binary เป็น generated output ห้ามแก้แทน source |
| ไม่มี compiler | `ensure` คืน exit 127; wrapper ใช้ plain fallback ถ้าสามารถรันงานต่อได้ ติดตั้ง C compiler ผ่านขั้นเตรียมเครื่องที่โครงการกำหนด หากต้องการ native renderer |
| ต้องใช้ sudo แต่ไม่มี prompt | ต้องมี controlling `/dev/tty`; เรียกผ่าน GNOME Terminal/TTY และกำหนด `--sudo required`. ห้ามส่งรหัสผ่านผ่าน environment หรือ log |
| กล่องไม่แสดง | ตรวจ `TMOS_CLI_MODE`, `TERM`, stdin/stdout TTY และขนาด terminal; `TERM=dumb`, ไม่มี TTY หรือขนาดต่ำกว่า 14×64 จะเป็น plain mode |
| progress ค้าง/เป็น 0 | ตรวจว่า stage ID ตรงกับ ID ใน `plan_stage`, ส่ง `plan_lock`, phase/progress ใช้ stage ID เดียวกัน และ `total` มากกว่า 0; parser บางชนิดต้องตั้ง `TMOS_CLI_PROGRESS_TOTAL` |
| stage ไม่ปิดหรือแผนผิด | ดู `metadata.json` (`plan_locked`, `plan_error`, `stages`) และ `events.jsonl`; ตรวจ parent, event order, สถานะ terminal ของทุก stage |
| terminal เพี้ยนหลังยกเลิก | ตรวจเส้นทาง signal/cleanup และรันทดสอบ cancellation/restore; หลีกเลี่ยง `kill -9` กับ runner เพราะไม่เปิดโอกาสให้คืน termios/alternate screen |
| ตัวอักษรไทยหรือกรอบผิด | ตรวจ locale/UTF-8 และจำนวนคอลัมน์ terminal; ทดสอบ ASCII fallback และ wide/combining characters แยก |

จุดแก้ตามความรับผิดชอบ:

- เพิ่ม/แก้ process, signal, event parsing หรือ metadata ใน `build/tmos-cli.c`
- แก้ width, clipping, border, row layout และ shared frame rendering ใน `build/cli_core.c` กับ `build/cli_core.h`; เปลี่ยนจุดนี้ต้องตรวจ `tt-install` ด้วย
- แก้ compile/rebuild behavior ของ native binary ใน `build/tmos-cli.sh`; แก้การเริ่ม run/plain fallback ใน `build/with-cli-box.sh`
- ปรับการเรียกใช้จาก build/update/pack scripts ผ่าน `App/TMB/scripts/tma_ui.sh` ไม่ควรสร้าง renderer ซ้ำเฉพาะแอป

## ทดสอบ

จาก root ของ source tree:

```bash
node --test tests/test-cli-renderer.cjs tests/test-cli-runner.cjs
node --test tests/test-write-usb-ui.cjs
node --test App/TMT/tests/term.test.js
make -C installer test
```

การทดสอบครอบคลุมการวาดตามขนาด, UTF-8/ASCII, `NO_ATTR`, แผนที่ยังไม่ล็อก, resize, nested scopes, parsers, sudo policy, Ctrl+C, batch ไม่รอ Enter, terminal buffer/modes และตัววาดร่วมของ installer. หากแก้ shared rendering ให้รันชุด installer ด้วย
