# TD contract — library ABI guard

ทุกไลบรารีของ TD มี **soname แบบ versioned** (`libtd-<name>.so.<abi>`) และ
ส่งออกฟังก์ชันข้อมูลโมดูลหนึ่งตัว ให้ผู้ใช้ตรวจก่อนใช้งาน (แบบเดียวกับ native
bridge/ABI guard ของ TMS)

## Header: `td-module.h`

```c
#define TD_MODULE_ABI_MAGIC 0x54444d31u /* "TDM1" */

typedef struct {
  uint32_t magic;       /* ต้องเท่ากับ TD_MODULE_ABI_MAGIC */
  uint32_t abi_version; /* ตรงกับ module.conf abi_version */
  const char *name;     /* เช่น "libtd-core" */
  const char *version;
} td_module_info;

int td_module_guard(const td_module_info *info,
                    uint32_t expected_magic, uint32_t expected_abi);
const char *td_module_strerror(int rc);
```

ผลลัพธ์: `TD_MODULE_OK`(0) หรือค่าลบ `TD_MODULE_ERR_NULL/MAGIC/ABI`

## กติกา

1. ไลบรารีนิยาม accessor ชื่อเฉพาะของตนเองผ่าน `TD_MODULE_DEFINE(sym,...)`
   เช่น `td_core_module_info()`, `td_config_module_info()`
2. ผู้ใช้ **ต้อง** เรียก `td_module_guard(...)` เทียบ magic + ABI ก่อนใช้ API
   และปฏิเสธ (ไม่ทำงาน) เมื่อ ABI ไม่ตรง — ดู `td_config_new()` ที่ตรวจ
   `libtd-core` ABI ก่อนสร้าง store
3. `soname` เพิ่ม major เมื่อ ABI หักหลัง (breaking) → consumer เก่าจะถูก
   ปฏิเสธ ไม่ใช่ใช้ผิดเงียบ ๆ
4. symbol ที่ส่งออก: เฉพาะ `td_*` (บังคับด้วย linker version script
   `exports.map` ที่สร้างตอน build); symbol อื่นเป็น `local`
5. `-Wl,--no-undefined` บังคับให้ทุก symbol ที่อ้างถูก resolve ตอน link

## เทสต์

- `libtd-core/tests/test-abi.c` — ยืนยันว่า guard ปฏิเสธ magic ผิด, ABI ผิด
  (สูง/ต่ำ), NULL
- แต่ละโมดูลมี smoke test ตรวจ ABI ของตัวเอง + dep
