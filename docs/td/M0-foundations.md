# TD Phase M0 — Foundations

สถานะ: **เสร็จแล้ว (2026-12-10)** — `make verify` ผ่านครบ
อ้างอิง: แผนหลักข้อ 4.5, 4.6 · [README เฟส](README.md)

## เป้าหมาย (Goal)

วางรากฐานให้ทุกโมดูลของ TD แยกกัน build/ทดสอบ/ติดตั้งได้ และล็อกสัญญาระหว่างโมดูลให้ชัดก่อนเขียนโค้ดจริง

## ขอบเขต (In scope)

- โครง `App/TD/modules/<module>/` ครบทั้ง 18 โมดูล (เป็น stub ที่ build ผ่าน)
- `App/TD/versions.json` (pinned module versions)
- รูปแบบ `module.conf` (deps / provides / services / degrade-note)
- scheme ของ **library ABI** (soname + `td_module_version` guard)
- scheme ของ **D-Bus interface** ของเราเอง (`th.tmos.TD.*`) + เอกสาร interface
- รูปแบบ **config file** ต่อโมดูล
- build system ด้วย `make` (ไม่ใช้ build system ที่เขียนด้วยภาษาอื่น)
- coding style C17 `-Wall -Wextra -Werror`
- `libtd-core` และ `libtd-config` เวอร์ชันแรกที่ใช้งานได้ + unit test
- เทมเพลต `build.sh` / `pack.sh` / `update.sh` / `tests/`

## ไม่รวม (Out of scope)

- วาดจอ / input / Wayland / UI จริง (เริ่ม M1)
- การถอด GNOME (M8)

## สิ่งที่ต้องมีก่อน (Prerequisites)

- ยืนยันการตัดสินใจในแผนหลักครบ (ทำแล้ว)
- เลือกเวอร์ชัน C compiler/toolchain และวิธีรันเทสต์แบบ headless

## งาน (Tasks)

- [x] สร้าง `App/TD/modules/` + stub ทั้ง 18 โมดูล
- [x] นิยาม `module.conf` + ตัวตรวจ (validate) ตอน build
- [x] นิยาม ABI guard: soname, `td_module_version`, การปฏิเสธเมื่อ ABI ไม่ตรง
- [x] นิยาม D-Bus interface naming + ไฟล์ schema/เอกสาร
- [x] `libtd-core`: event loop (epoll/timerfd/signalfd/eventfd), log, error, util + unit test
- [x] `libtd-config`: parse/serialize config, get/set, notify + unit test
- [x] `versions.json` + สคริปต์ compose
- [x] เทมเพลตโมดูล + ตัวอย่างครบวง (build→test→pack→update)
- [x] `docs/td/` อัปเดตสถานะ

## ผลส่งมอบ (Deliverables)

- โครง repo `App/TD/` ที่ `make` + `make test` ผ่านทั้งหมด
- เอกสาร contract: ABI, D-Bus interface, config schema
- `libtd-core` .so + `libtd-config` .so พร้อม header + เทสต์

## เกณฑ์ผ่าน (Definition of Done)

- [x] `make` สร้างได้ทุกโมดูล (stub ไม่ล้ม)
- [x] `make test` ผ่าน 100% (18 โมดูล)
- [x] ตัวตรวจ `module.conf` ปฏิเสธ module ที่ขาด dep/มี dep วน
- [x] ABI guard ทดสอบได้ว่าปฏิเสธเวอร์ชันไม่ตรง
- [x] ไม่มี dependency นอก ABI ที่อนุญาต (ข้อ 4.3) — ตรวจด้วย `ldd`/สคริปต์

## การทดสอบ/หลักฐาน (Tests & evidence)

- unit test ของ `libtd-core` (timer/event loop), `libtd-config` (round-trip)
- สคริปต์ตรวจ dependency + ตรวจว่าไม่ link lib ต้องห้าม

## ความเสี่ยง (Risks)

| ความเสี่ยง | บรรเทา |
|---|---|
| ออกแบบ contract เร็วเกินไปจนต้องรื้อ | วางเฉพาะ interface ที่นิ่ง, เว้นช่อง ABI version |
| เลือก build system ขัดกับ D2 | ใช้ `make` ล้วน |
