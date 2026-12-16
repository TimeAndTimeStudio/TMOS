# TD contract — config store และไฟล์ config

แต่ละโมดูลมี namespace ของตัวเอง และไฟล์ config ของตัวเอง:

```
runtime/config/td/<module>/td-<module>.conf
```

## รูปแบบไฟล์

บรรทัดละ `key = value`, `#` = คอมเมนต์, บรรทัดว่างข้ามได้ ค่าที่ serialize
จะเรียง key ตามตัวอักษร (deterministic — diff ได้)

```
# td-shell config (written by td-config)
animations = false
theme = apps
```

## API (`libtd-config`, `td-config.h`)

| ฟังก์ชัน | หน้าที่ |
|---|---|
| `td_config_new(namespace)` | สร้าง store (ตรวจ ABI ของ `libtd-core`) |
| `td_config_load/save` | parse/serialize กับ path |
| `td_config_load_or_empty` | เหมือน load แต่ไฟล์หายไม่ถือเป็น error |
| `td_config_get/get_str` | อ่านค่า (+ fallback) |
| `td_config_set/unset` | ตั้ง/ลบ (set แจ้ง watcher) |
| `td_config_watch/unwatch` | subscribe การเปลี่ยนค่า (key เจาะจง หรือ `NULL` = ทุก key) |
| `td_config_parse_int/bool` | แปลงข้อความเป็น int/bool (ตรวจรูปแบบ) |
| `td_config_get_int/bool`, `td_config_set_int/bool` | อ่าน/เขียนค่าชนิดมี type (+ fallback) |
| `td_config_schema_defaults/validate` | เติมค่า default ของ schema / ตรวจชนิดค่าที่ตั้ง |
| `td_config_get_version/set_version`, `td_config_migrate`, `td_config_apply_renames` | track เวอร์ชัน schema (key `config-version`) + migration ค่าเก่า |
| `td_power_policy_*`, `td_power_at` | นโยบาย dim/blank/lock/suspend จาก idle (สำหรับ `td-settingsd`) |
| `td_kbd_*` | เลย์เอาต์คีย์บอร์ด en/th + สลับด้วย Ctrl+Space (`grp:ctrl_space_toggle`) |
| `td_media_*` | แปลง media key (เสียง/ความสว่าง) → action/target/delta/mute |
| `td_panels_*` | registry panel ของ Settings (4.6.6: เปิดแค่ Wi-Fi/Network + Mouse) |
| `td_shortcut*`/`td_shortcuts_*` | ตาราง shortcut ที่ตั้งได้ (`shortcut-<action>` → text `chord = action` ให้ keymap) |
| `td_feature*`/`td_features_*` | feature toggle (animations/overview-blur/topbar-hidden/notifications) จากค่าที่บันทึก |
| `td_config_core_abi_ok` | ตรวจว่า `libtd-core` ABI เข้ากัน |

ค่าตั้งต้นที่ compiled ในตัวแอปใช้เมื่อไฟล์ config ไม่มี key นั้น
(ห้ามยึด path ของเครื่องเดิม)

## เทสต์

`libtd-config/tests/test-config.c` ครอบ round-trip (save→load), get/set/unset,
fallback, watcher (เจาะจง + wildcard), และ ABI guard

เทสต์เพิ่มเติม: `test-config-schema.c` (typed int/bool + schema defaults/validate),
`test-config-migrate.c` (schema version + migration + rename helper),
`test-power.c` (นโยบาย power/idle/blank/lock), `test-kbd.c` (เลย์เอาต์ en/th +
Ctrl+Space)
