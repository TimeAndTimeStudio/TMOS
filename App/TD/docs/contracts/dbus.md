# TD contract — D-Bus interfaces

TD **เขียน wire protocol เอง** (ไม่ link `libdbus` — แผน Q1) และตั้งชื่อ
interface ของเราเองโดยฝัง version ไว้ในชื่อ เพื่อให้อัปเดตโมดูลแยกกันได้

## รูปแบบชื่อ

```
th.tmos.TD.<Name><Version>
```

- bus: system หรือ session ตามโมดูล
- `<Name>` = ชื่อ interface แบบ CamelCase
- `<Version>` = เลขหลักเดียว (เพิ่มเมื่อ interface หักหลัง)

## ตาราง interface (นิยามตามเฟสที่สร้างจริง)

| interface | เจ้าของโมดูล | เฟส |
|---|---|---|
| `th.tmos.TD.Settings1` | `td-settingsd` | M5 |
| `th.tmos.TD.Portal1` | `td-portal` | M7 |
| `th.tmos.TD.Tray1` | `td-trayd` | M7 |
| `th.tmos.TD.Session1` | `td-session` | M6 |
| `th.tmos.TD.Audio1` | `td-settingsd` (`libtd-audio`) | M5/M7 |

> ตารางนี้จะเติม method/signal/property จริงเมื่อถึงเฟสที่ implement (M5+)
> M0 ล็อกเฉพาะ *naming scheme* และตำแหน่งไฟล์ schema

## ไฟล์ schema

เก็บ XML introspection ต่อโมดูลที่ `App/TD/modules/<module>/dbus/<Interface>.xml`
(สร้างเมื่อ implement จริง) — ใช้เป็นสัญญาเดียวกับที่ `libtd-dbus` serialize
