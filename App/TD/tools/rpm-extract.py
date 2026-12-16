#!/usr/bin/env python3
# Owner: Time And Time Studio
# rpm-extract.py — unpack a cpio(newc) stream (rpm2cpio output) into a root
# directory as an unprivileged user.
#
# cpio(1) preserves the RPM modes, which include 0555 package directories such
# as /usr/lib64.  A non-root process then cannot create the package's own
# children ("Cannot mkdir: Permission denied").  This extractor honours the
# executable bit but always keeps directories writable by their owner and files
# writable by their owner, so a normal account can layer 150+ RPMs.
#
# Usage: rpm2cpio foo.rpm | rpm-extract.py <dest-dir>
import os
import stat
import sys


def field(buf, off):
    return int(buf[off:off + 8], 16), off + 8


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: rpm2cpio PKG.rpm | rpm-extract.py DEST")
    dest = os.path.abspath(sys.argv[1])
    data = sys.stdin.buffer.read()
    off = 0
    links = {}
    while off + 110 <= len(data):
        if data[off:off + 6] != b"070701":
            # Skip padding between entries.
            off += 1
            continue
        o = off + 6
        fields = []
        for _ in range(13):
            v, o = field(data, o)
            fields.append(v)
        mode, uid, gid, nlink, mtime, filesize = fields[1:7]
        devmajor, devminor, rdevmajor, rdevminor, namesize, check = fields[7:13]
        name_start = o
        name = data[name_start:name_start + namesize - 1].decode(
            "utf-8", "surrogateescape")
        data_start = name_start + namesize
        data_start += (-data_start) % 4
        payload = data[data_start:data_start + filesize]
        off = data_start + filesize
        off += (-off) % 4
        name = name.lstrip("/")
        if name in ("", ".", "..") or name.startswith("../"):
            continue
        path = os.path.join(dest, name)
        parent = os.path.dirname(path)
        os.makedirs(parent, exist_ok=True)
        try:
            os.chmod(parent, os.stat(parent).st_mode | 0o700)
        except OSError:
            pass
        kind = mode & stat.S_IFMT(mode)
        perms = (mode & 0o777) | 0o600
        if kind == stat.S_IFDIR:
            os.makedirs(path, exist_ok=True)
            os.chmod(path, (mode & 0o777) | 0o700)
            continue
        if kind == stat.S_IFLNK:
            target = payload.decode("utf-8", "surrogateescape")
            try:
                os.unlink(path)
            except FileNotFoundError:
                pass
            os.symlink(target, path)
            continue
        if kind not in (stat.S_IFREG, 0):
            # Device nodes/fifos cannot be created unprivileged; devtmpfs and
            # systemd provide them at boot instead.
            continue
        # Hard link to an earlier member of the same package.
        if nlink > 1 and filesize == 0:
            # newc order: ino mode uid gid nlink mtime filesize devmajor
            # devminor rdevmajor rdevminor namesize check.
            key = (devmajor, devminor, fields[0])
            if key in links:
                try:
                    os.unlink(path)
                except FileNotFoundError:
                    pass
                os.link(links[key], path)
                continue
        if os.path.lexists(path) and not os.path.isdir(path):
            try:
                os.unlink(path)
            except PermissionError:
                os.chmod(path, 0o600)
                os.unlink(path)
        with open(path, "wb") as fh:
            fh.write(payload)
        os.chmod(path, perms)
        try:
            os.utime(path, (mtime, mtime))
        except OSError:
            pass
        if nlink > 1:
            links[(devmajor, devminor, fields[0])] = path


if __name__ == "__main__":
    main()