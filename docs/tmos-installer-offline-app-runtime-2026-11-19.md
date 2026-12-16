# tt-installer: offline GNOME failure และ runtime ของแอป

วันที่: 2026-11-19
สถานะ: **แก้โค้ดแล้ว — ยังไม่ build image**

## 1) อาการที่รายงาน

ติดตั้ง GNOME แบบไม่ต่อเน็ตแล้วล้มที่ขั้น `Installing the GNOME profile`:

```text
Failed to download metadata (metalink):
Curl error (6): Could not resolve hostname for
https://mirrors.fedoraproject.org/metalink?repo=updates-released-f45&arch=x86_64
```

ทั้งที่แพ็กเกจ GNOME ถูกดาวน์โหลดล่วงหน้าไว้ใน offline snapshot แล้ว

## 2) สาเหตุ

`fedora-repos` ใน Fedora 45 วาง repo ดีฟอลต์ไว้ที่
`/usr/share/dnf5/repos.d/` (ไม่ใช่แค่ `/etc/yum.repos.d/`)
และ dnf5 อ่านทั้งสองที่

`tt-install-target` ล้างเฉพาะ `/etc/yum.repos.d/*.repo` แล้วใส่
`tmos-local.repo` แต่ `/usr/share/dnf5/repos.d/fedora-updates.repo`
ยังเปิดอยู่ dnf ใน chroot จึงพยายาม refresh metalink
`updates-released-f45` ก่อนติดตั้งแพ็กเกจจากไฟล์ local

## 3) ที่แก้

ใน `runtime/config/initrd-overlay/usr/libexec/tt-install-target`
ตอนสร้าง `/etc/dnf/dnf.conf` ของ target เพิ่ม:

```ini
reposdir=/etc/yum.repos.d
```

ผลคือทุก transaction ใน chroot ใช้เฉพาะ `/etc/yum.repos.d`
ซึ่งมี `tmos-local.repo` (`file:///run/install/media/...`) ระหว่างติดตั้ง
และถูกแทนที่ด้วย `fedora-direct.repo` ตอนขั้น boot target สำหรับอัปเดตออนไลน์
หลังติดตั้ง

ไม่ต้องลบ `/usr/share/dnf5/repos.d` และไม่กระทบการอัปเดตหลังบูต

## 4) แพ็กเกจ runtime ที่เพิ่ม

### GNOME (`config/packages/gnome-profile.txt` + `runtime/config/install/gnome.sh`)

| แพ็กเกจ | ใช้โดย |
|---|---|
| `nss` | ไบนารีของทุก shell (TMB/TMC/TMF/TMG/TML/TMS/TMT/TMSSH/TMV) มี `DT_NEEDED` ตรงไปที่ `libnss3.so`/`libnssutil3.so`/`libnspr4.so` จึงเปิดแอปไม่ขึ้นถ้าไม่มี `nss`; GNOME ที่ไม่มี browser ไม่ดึงมาให้ |
| `parted` | TMF สร้าง/ลบพาร์ทิชัน |
| `e2fsprogs` | TMF `mkfs.ext4`, `e2label` |
| `dosfstools` | TMF `mkfs.vfat`, `fatlabel` |
| `exfatprogs` | TMF `exfatlabel` |
| `xdg-utils` | TML เปิดโฟลเดอร์ด้วย `xdg-open` |

หมายเหตุ: `alsa-lib`, `libxkbcommon`, `mesa-libgbm`, `libdrm` ถูกดึงมาอยู่แล้ว
ผ่าน `pipewire-libs`/`mutter` ของ GNOME จึงไม่ต้องเพิ่มซ้ำ

### Server

`config/packages/server-profile.txt` มีครบอยู่แล้ว:

```text
openssh-server
nodejs
tmux
git
```

`tt-install-target` ติดตั้ง `openssh-server nodejs tmux` ให้ทุก server
และเพิ่ม `git` เฉพาะเมื่อเลือก TMGit (`--tmgit=on`)
TMSystem เรียก `tmux` + `/bin/bash`; TMGit เรียก `git` ผ่าน CLI
จึงไม่มีแพ็กเกจ server ตัวใหม่ที่ต้องเพิ่ม

## 5) ไฟล์ที่แก้

- `runtime/config/initrd-overlay/usr/libexec/tt-install-target`
- `runtime/config/install/gnome.sh`
- `config/packages/gnome-profile.txt`

## 6) การตรวจสอบ

- `bash -n` ผ่านทั้งสองสคริปต์
- `node --test tests/test-installer-options.cjs tests/test-mesa-scripts.cjs ...` ผ่าน
- `bash build/preflight-tests.sh` ผ่านทั้งหมด
- ยังไม่ build image; ต้อง build ใหม่ก่อนทดสอบ offline install จริง
