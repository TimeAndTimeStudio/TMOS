# TD contract — `module.conf`

ทุกโมดูลของ TD (18 ตัว) มีไฟล์ `App/TD/modules/<module>/module.conf` เป็นสัญญาระหว่างโมดูล
รูปแบบ: บรรทัดละ `key = value`, `#` = คอมเมนต์, ค่าที่เป็นรายการคั่นด้วย `,`

| key | จำเป็น | ความหมาย |
|---|---|---|
| `name` | ใช่ | ชื่อโมดูล ต้องตรงกับชื่อไดเรกทอรี เช่น `libtd-core` |
| `kind` | ใช่ | `lib` หรือ `prog` |
| `version` | ใช่ | เวอร์ชันโมดูล (ต้องตรงกับ `Version` และ pin ใน `versions.json`) |
| `soname` | lib เท่านั้น | เช่น `libtd-core.so.1` (versioned soname = ABI major) |
| `abi_version` | lib เท่านั้น | เลข ABI ที่ `td_module_guard` ตรวจ |
| `provides` | ใช่ | ชื่อ capability ที่โมดูลให้ (ปกติ = `name`) |
| `deps` | ใช่ | รายการ `provides` ของโมดูลที่ต้องมี (ว่างได้) |
| `services` | prog | systemd unit / desktop entry ที่ติดตั้ง (`default` = systemd default target) |
| `pkgconfig` | ไม่ | ชื่อ pkg-config module (คั่นด้วย `,`) ที่โมดูลต้อง link เช่น `wayland-server` — ใช้ได้เฉพาะ lib ที่อยู่ใน allowed-ABI list (`tools/check-deps.sh`) |
| `test-pkgconfig` | ไม่ | pkg-config module เพิ่มเติมสำหรับเทสต์เท่านั้น (ไม่ link เข้าโมดูล) เช่น `wayland-client` |
| `degrade-note` | ใช่ | ถ้าถอดโมดูลนี้จะเสียอะไร (graceful degradation) |

## การตรวจ (บังคับตอน build)

`tools/validate-module-conf.sh` (เรียกโดย `make validate`) ปฏิเสธเมื่อ:

- ขาดไฟล์ที่ต้องมี (`Version`,`module.conf`,`build.sh`,`pack.sh`,`update.sh`,`src/`,`tests/`)
- ขาด key ที่จำเป็น หรือ `kind`/`name` ไม่ถูกต้อง
- **dep ชี้ไปยัง `provides` ที่ไม่มีโมดูลใดให้**
- **มี dependency cycle**
- มีสองโมดูล `provides` ชื่อเดียวกัน
- `pkgconfig`/`test-pkgconfig` ระบุ module ที่ `pkg-config` หาไม่เจอ

## ตัวอย่าง

```
name = libtd-config
kind = lib
version = 0.1.0
soname = libtd-config.so.1
abi_version = 1
provides = libtd-config
deps = libtd-core
services =
degrade-note = settings cannot be read/written; apps fall back to compiled defaults
```
