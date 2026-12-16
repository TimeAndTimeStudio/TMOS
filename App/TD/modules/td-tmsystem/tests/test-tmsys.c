/* test-tmsys.c — firewall ports, startup entries, tmux argv. */
#include "test.h"
#include "td-tmsystem-test-util.h"

#include <sys/stat.h>

static int write_fixture(const char *path, const char *text) {
  FILE *f = fopen(path, "wb");
  if (f == NULL) {
    return -1;
  }
  size_t n = strlen(text);
  int ok = fwrite(text, 1, n, f) == n;
  fclose(f);
  return ok ? 0 : -1;
}

static int write_tool(const char *path, const char *log, const char *name) {
  char body[1024];
  int n = snprintf(body, sizeof(body),
                   "#!/bin/sh\necho \"%s $*\" >> '%s'\nexit 0\n", name, log);
  if (n < 0 || (size_t)n >= sizeof(body)) {
    return -1;
  }
  if (write_fixture(path, body) != 0) {
    return -1;
  }
  return chmod(path, 0755);
}

static int read_text(const char *path, char *out, size_t cap) {
  FILE *f = fopen(path, "rb");
  if (f == NULL) {
    return -1;
  }
  size_t n = fread(out, 1, cap - 1, f);
  int err = ferror(f);
  fclose(f);
  out[n] = '\0';
  return err ? -1 : 0;
}

static const char *const lsblk_fixture =
    "NAME=\"nvme0n1\" PATH=\"/dev/nvme0n1\" TYPE=\"disk\" SIZE=\"512110190592\" "
    "FSTYPE=\"\" MOUNTPOINTS=\"\" PKNAME=\"\" MODEL=\"Samsung SSD\" "
    "TRAN=\"nvme\" RM=\"0\"\n"
    "NAME=\"nvme0n1p1\" PATH=\"/dev/nvme0n1p1\" TYPE=\"part\" "
    "SIZE=\"536870912\" FSTYPE=\"vfat\" MOUNTPOINTS=\"/boot/efi\" "
    "PKNAME=\"nvme0n1\" UUID=\"F0CE-1111\" TRAN=\"nvme\" RM=\"0\"\n"
    "NAME=\"nvme0n1p2\" PATH=\"/dev/nvme0n1p2\" TYPE=\"part\" "
    "SIZE=\"511573299200\" FSTYPE=\"ext4\" MOUNTPOINTS=\"/\" "
    "PKNAME=\"nvme0n1\" UUID=\"aaaa-bbbb\" TRAN=\"nvme\" RM=\"0\"\n"
    "NAME=\"sda\" PATH=\"/dev/sda\" TYPE=\"disk\" SIZE=\"1000204886016\" "
    "FSTYPE=\"\" MOUNTPOINTS=\"\" PKNAME=\"\" MODEL=\"USB 3.0 Disk\" "
    "TRAN=\"usb\" RM=\"1\"\n"
    "NAME=\"sda1\" PATH=\"/dev/sda1\" TYPE=\"part\" SIZE=\"500000000000\" "
    "FSTYPE=\"exfat\" MOUNTPOINTS=\"/run/media/u/USB Disk\" "
    "PKNAME=\"sda\" UUID=\"ABCD-1234\" TRAN=\"usb\" RM=\"1\"\n"
    "NAME=\"sda2\" PATH=\"/dev/sda2\" TYPE=\"part\" SIZE=\"500000000000\" "
    "FSTYPE=\"ext4\" "
    "MOUNTPOINTS=\"/var/lib/tmos/tmsystem/mounts/data\" PKNAME=\"sda\" "
    "UUID=\"1111-2222\" TRAN=\"usb\" RM=\"1\"\n"
    "NAME=\"sdb\" PATH=\"/dev/sdb\" TYPE=\"disk\" SIZE=\"4000787030016\" "
    "FSTYPE=\"\" MOUNTPOINTS=\"\" PKNAME=\"\" MODEL=\"Backup HDD\" "
    "TRAN=\"sata\" RM=\"0\"\n"
    "NAME=\"sdc\" PATH=\"/dev/sdc\" TYPE=\"disk\" SIZE=\"800000000000\" "
    "FSTYPE=\"\" MOUNTPOINTS=\"\" PKNAME=\"\" MODEL=\"Data\" "
    "TRAN=\"sata\" RM=\"1\"\n"
    "NAME=\"sdc1\" PATH=\"/dev/sdc1\" TYPE=\"part\" SIZE=\"800000000000\" "
    "FSTYPE=\"ext4\" MOUNTPOINTS=\"/var\" PKNAME=\"sdc\" UUID=\"cccc\" "
    "TRAN=\"sata\" RM=\"1\"\n"
    "NAME=\"loop0\" PATH=\"/dev/loop0\" TYPE=\"loop\" SIZE=\"1000\" "
    "FSTYPE=\"squashfs\" MOUNTPOINTS=\"/snap/foo\" PKNAME=\"\"\n";

int main(void) {
  char out[16384];
  int status = -1;

  char *version[] = {"td-tmsystem", "--version", NULL};
  CHECK_EQ_INT(tmsys_run(version, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "td-tmsystem 0.1.0") != NULL);

  struct {
    const char *port;
    const char *proto;
    const char *want;
  } specs[] = {
      {"8000", NULL, "spec=8000/tcp\n"},
      {"8000", "udp", "spec=8000/udp\n"},
      {"8000-8010", "TCP", "spec=8000-8010/tcp\n"},
      {" 22 ", NULL, "spec=22/tcp\n"},
      {"1", "udp", "spec=1/udp\n"},
      {"65535", NULL, "spec=65535/tcp\n"},
  };
  for (size_t i = 0; i < sizeof(specs) / sizeof(specs[0]); i++) {
    char *args[] = {"td-tmsystem", "--port-spec", (char *)specs[i].port,
                    (char *)specs[i].proto, NULL};
    if (specs[i].proto == NULL) {
      args[3] = NULL;
    }
    CHECK_EQ_INT(tmsys_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, specs[i].want) != NULL);
  }

  static const char *bad_specs[][2] = {
      {"0", NULL}, {"65536", NULL}, {"10-9", NULL}, {"abc", NULL},
      {"8000", "sctp"}, {"8000-", NULL}, {"-10", NULL}};
  for (size_t i = 0; i < sizeof(bad_specs) / sizeof(bad_specs[0]); i++) {
    char *args[] = {"td-tmsystem", "--port-spec", (char *)bad_specs[i][0],
                    (char *)bad_specs[i][1], NULL};
    if (bad_specs[i][1] == NULL) {
      args[3] = NULL;
    }
    CHECK_EQ_INT(tmsys_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }

  char *pv_ok[] = {"td-tmsystem", "--port-value", "8000-8010/udp", NULL};
  CHECK_EQ_INT(tmsys_run(pv_ok, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  static const char *bad_values[] = {"22", "22/tcp ", "22/TCP", "0/tcp",
                                     "10-9/tcp", "22/sctp"};
  for (size_t i = 0; i < sizeof(bad_values) / sizeof(bad_values[0]); i++) {
    char *args[] = {"td-tmsystem", "--port-value", (char *)bad_values[i], NULL};
    CHECK_EQ_INT(tmsys_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }

  char *svc[] = {"td-tmsystem", "--service-port", "ssh", NULL};
  CHECK_EQ_INT(tmsys_run(svc, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "ports=22/tcp\n") != NULL);
  char *dns[] = {"td-tmsystem", "--service-port", "dns", NULL};
  CHECK_EQ_INT(tmsys_run(dns, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "ports=53/tcp+udp\n") != NULL);
  char *unknown[] = {"td-tmsystem", "--service-port", "nope", NULL};
  CHECK_EQ_INT(tmsys_run(unknown, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "ports=\n") != NULL);

  char *entry[] = {"td-tmsystem", "--entry", "Server", "java -jar server.jar",
                   NULL};
  CHECK_EQ_INT(tmsys_run(entry, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "ok=1\n") != NULL);

  char *bad_entry[] = {"td-tmsystem", "--entry", "Server", "echo a\nb", NULL};
  CHECK_EQ_INT(tmsys_run(bad_entry, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char longname[64];
  memset(longname, 'a', 41);
  longname[41] = '\0';
  char *bad_name[] = {"td-tmsystem", "--entry", longname, "cmd", NULL};
  CHECK_EQ_INT(tmsys_run(bad_name, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *session[] = {"td-tmsystem", "--session", "tm-st-1", NULL};
  CHECK_EQ_INT(tmsys_run(session, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *bad_session[] = {"td-tmsystem", "--session", "bad name", NULL};
  CHECK_EQ_INT(tmsys_run(bad_session, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *attach[] = {"td-tmsystem", "--tmux", "attach", "tm-st-1", NULL};
  CHECK_EQ_INT(tmsys_run(attach, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "argv=5\n") != NULL);
  CHECK(strstr(out, "arg0=-L\n") != NULL);
  CHECK(strstr(out, "arg1=tmsystem\n") != NULL);
  CHECK(strstr(out, "arg2=attach\n") != NULL);
  CHECK(strstr(out, "arg4=tm-st-1\n") != NULL);

  char *kill[] = {"td-tmsystem", "--tmux", "kill", "tm-st-2", NULL};
  CHECK_EQ_INT(tmsys_run(kill, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "arg2=kill-session\n") != NULL);

  char *newses[] = {"td-tmsystem", "--tmux", "new", "tm-st-3", "/srv/app",
                    "java -jar server.jar", NULL};
  CHECK_EQ_INT(tmsys_run(newses, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "arg2=-f\n") != NULL);
  CHECK(strstr(out, "arg3=/run/user/tmsystem/tmux.conf\n") != NULL);
  CHECK(strstr(out, "arg4=new-session\n") != NULL);
  CHECK(strstr(out, "arg6=-s\n") != NULL);
  CHECK(strstr(out, "arg7=tm-st-3\n") != NULL);
  CHECK(strstr(out, "arg13=/srv/app\n") != NULL);
  CHECK(strstr(out, "arg14=java -jar server.jar\n") != NULL);

  char *bad_tmux[] = {"td-tmsystem", "--tmux", "attach", "bad name", NULL};
  CHECK_EQ_INT(tmsys_run(bad_tmux, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char dir[256];
  snprintf(dir, sizeof(dir), "/tmp/td-tmsys-test-%ld", (long)getpid());
  (void)mkdir(dir, 0700);
  char lsblk_path[512];
  char fstab_path[512];
  char bad_path[512];
  snprintf(lsblk_path, sizeof(lsblk_path), "%s/lsblk.txt", dir);
  snprintf(fstab_path, sizeof(fstab_path), "%s/fstab", dir);
  snprintf(bad_path, sizeof(bad_path), "%s/bad.txt", dir);
  CHECK_EQ_INT(write_fixture(lsblk_path, lsblk_fixture), 0);
  CHECK_EQ_INT(write_fixture(fstab_path,
                             "# /etc/fstab\n"
                             "UUID=1111-2222 /data ext4 defaults 0 2 "
                             "# TMSYSTEM-AUTOMOUNT=1111-2222\n"),
               0);
  CHECK_EQ_INT(write_fixture(bad_path, "not a block device\n"), 0);

  char *disks[] = {"td-tmsystem", "--disks", lsblk_path, fstab_path, NULL};
  CHECK_EQ_INT(tmsys_run(disks, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "disks=2\n") != NULL);
  CHECK(strstr(out, "hidden=2\n") != NULL);
  CHECK(strstr(out, "disk0.name=sda\n") != NULL);
  CHECK(strstr(out, "disk0.size=1000204886016\n") != NULL);
  CHECK(strstr(out, "disk0.transport=usb\n") != NULL);
  CHECK(strstr(out, "disk0.removable=1\n") != NULL);
  CHECK(strstr(out, "disk0.partitions=2\n") != NULL);
  CHECK(strstr(out, "part0.0.name=sda1\n") != NULL);
  CHECK(strstr(out, "part0.0.fstype=exfat\n") != NULL);
  CHECK(strstr(out, "part0.0.mount=/run/media/u/USB Disk\n") != NULL);
  CHECK(strstr(out, "part0.0.automount=0\n") != NULL);
  CHECK(strstr(out, "part0.1.name=sda2\n") != NULL);
  CHECK(strstr(out, "part0.1.automount=1\n") != NULL);
  CHECK(strstr(out, "disk1.name=sdb\n") != NULL);
  CHECK(strstr(out, "disk1.transport=sata\n") != NULL);
  CHECK(strstr(out, "disk1.partitions=0\n") != NULL);
  CHECK(strstr(out, "nvme") == NULL);
  CHECK(strstr(out, "sdc") == NULL);
  CHECK(strstr(out, "loop") == NULL);

  static const char *const actions[] = {
      "mount",   "unmount", "auto-mount-partition", "format",
      "rename",  "create-partition", "delete-partition", "reset-disk"};
  for (size_t i = 0; i < sizeof(actions) / sizeof(actions[0]); i++) {
    char *args[] = {"td-tmsystem", "--disk-action", (char *)actions[i], NULL};
    CHECK_EQ_INT(tmsys_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "valid=1\n") != NULL);
  }
  char *bad_action[] = {"td-tmsystem", "--disk-action", "wipe", NULL};
  CHECK_EQ_INT(tmsys_run(bad_action, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *allowed[] = {"td-tmsystem", "--disk-allowed", lsblk_path, "/dev/sda1",
                     NULL};
  CHECK_EQ_INT(tmsys_run(allowed, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "allowed=1\n") != NULL);
  char *allowed_disk[] = {"td-tmsystem", "--disk-allowed", lsblk_path,
                          "/dev/sdb", NULL};
  CHECK_EQ_INT(tmsys_run(allowed_disk, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "allowed=1\n") != NULL);
  static const char *const refused[] = {
      "/dev/nvme0n1p2", "/dev/sdc1", "/dev/loop0", "/dev/sda1/../../etc",
      "/dev/sda1;id", "/dev/"};
  for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
    char *args[] = {"td-tmsystem", "--disk-allowed", lsblk_path,
                    (char *)refused[i], NULL};
    CHECK_EQ_INT(tmsys_run(args, out, sizeof(out), &status), 0);
    CHECK(strstr(out, "allowed=0\n") != NULL);
  }

  char *mount_exfat[] = {"td-tmsystem", "--disk-plan", "mount", "/dev/sda1",
                         "fs=exfat", "target=/run/media/u/USB", "uid=1000",
                         "gid=1000", NULL};
  CHECK_EQ_INT(tmsys_run(mount_exfat, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "cmds=1\n") != NULL);
  CHECK(strstr(out, "cmd0.arg0=/usr/bin/mount\n") != NULL);
  CHECK(strstr(out, "cmd0.arg2=uid=1000,gid=1000,umask=0022\n") != NULL);
  CHECK(strstr(out, "cmd0.arg4=/run/media/u/USB\n") != NULL);

  char *mount_ext4[] = {"td-tmsystem", "--disk-plan", "mount", "/dev/sdb1",
                        "fs=ext4", "target=/mnt/data", NULL};
  CHECK_EQ_INT(tmsys_run(mount_ext4, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "cmd0.argc=3\n") != NULL);
  CHECK(strstr(out, "cmd0.arg1=/dev/sdb1\n") != NULL);

  char *unmount[] = {"td-tmsystem", "--disk-plan", "unmount", "/dev/sda1",
                     "target=/run/media/u/USB", NULL};
  CHECK_EQ_INT(tmsys_run(unmount, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "cmd0.arg0=/usr/bin/umount\n") != NULL);
  CHECK(strstr(out, "cmd0.arg1=/run/media/u/USB\n") != NULL);

  char *format_ext4[] = {"td-tmsystem", "--disk-plan", "format", "/dev/sda2",
                         "fs=ext4", "label=My Disk!", NULL};
  CHECK_EQ_INT(tmsys_run(format_ext4, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "cmds=2\n") != NULL);
  CHECK(strstr(out, "cmd0.arg0=/usr/sbin/mkfs.ext4\n") != NULL);
  CHECK(strstr(out, "cmd0.arg2=-L\n") != NULL);
  CHECK(strstr(out, "cmd0.arg3=My Disk\n") != NULL);
  CHECK(strstr(out, "cmd1.arg0=/usr/bin/udevadm\n") != NULL);
  CHECK(strstr(out, "cmd1.arg2=--timeout=10\n") != NULL);

  char *format_fat[] = {"td-tmsystem", "--disk-plan", "format", "/dev/sda1",
                        "fs=fat32", "label=ABCDEFGHIJKLMNOP", NULL};
  CHECK_EQ_INT(tmsys_run(format_fat, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "cmd0.arg0=/usr/sbin/mkfs.vfat\n") != NULL);
  CHECK(strstr(out, "cmd0.arg1=-F\n") != NULL);
  CHECK(strstr(out, "cmd0.arg2=32\n") != NULL);
  CHECK(strstr(out, "cmd0.arg4=ABCDEFGHIJK\n") != NULL);

  char *rename_exfat[] = {"td-tmsystem", "--disk-plan", "rename", "/dev/sda2",
                          "fs=exfat", "label=Backup", NULL};
  CHECK_EQ_INT(tmsys_run(rename_exfat, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "cmd0.arg0=/usr/sbin/exfatlabel\n") != NULL);
  CHECK(strstr(out, "cmd0.arg2=Backup\n") != NULL);

  char *delete_part[] = {"td-tmsystem", "--disk-plan", "delete-partition",
                         "/dev/sda2", "root=/dev/sda", "part=2", NULL};
  CHECK_EQ_INT(tmsys_run(delete_part, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "cmd0.arg2=/dev/sda\n") != NULL);
  CHECK(strstr(out, "cmd0.arg3=rm\n") != NULL);
  CHECK(strstr(out, "cmd0.arg4=2\n") != NULL);

  char *reset[] = {"td-tmsystem", "--disk-plan", "reset-disk", "/dev/sdb",
                   NULL};
  CHECK_EQ_INT(tmsys_run(reset, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "cmds=3\n") != NULL);
  CHECK(strstr(out, "cmd0.arg0=/usr/sbin/wipefs\n") != NULL);
  CHECK(strstr(out, "cmd1.arg3=mklabel\n") != NULL);
  CHECK(strstr(out, "cmd1.arg4=gpt\n") != NULL);

  char *create[] = {"td-tmsystem", "--disk-plan", "create-partition",
                    "/dev/sdb", "fs=ext4", "label=Data", "new=/dev/sdb1",
                    NULL};
  CHECK_EQ_INT(tmsys_run(create, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "cmds=4\n") != NULL);
  CHECK(strstr(out, "cmd0.arg5=mkpart\n") != NULL);
  CHECK(strstr(out, "cmd0.arg7=ext4\n") != NULL);
  CHECK(strstr(out, "cmd2.arg4=/dev/sdb1\n") != NULL);

  char *automount[] = {"td-tmsystem", "--disk-plan",
                       "auto-mount-partition", "/dev/sda1", "enabled=1",
                       NULL};
  CHECK_EQ_INT(tmsys_run(automount, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "cmd0.arg0=/usr/bin/systemctl\n") != NULL);
  CHECK(strstr(out, "cmd0.arg1=daemon-reload\n") != NULL);

  static const char *const bad_plans[][4] = {
      {"mount", "/dev/sda1", "fs=ext4", NULL},
      {"mount", "/dev/sda1", "fs=exfat", "target=relative"},
      {"format", "/dev/sda1", "fs=ntfs", NULL},
      {"rename", "/dev/sda1", "fs=ntfs", "label=x"},
      {"delete-partition", "/dev/sda2", "root=/dev/sda", "part=0"},
      {"reset-disk", "/dev/../etc/passwd", NULL, NULL},
      {"create-partition", "/dev/sdb", "fs=ntfs", NULL},
      {"wipe", "/dev/sda", NULL, NULL}};
  for (size_t i = 0; i < sizeof(bad_plans) / sizeof(bad_plans[0]); i++) {
    char *args[] = {"td-tmsystem", "--disk-plan", (char *)bad_plans[i][0],
                    (char *)bad_plans[i][1], (char *)bad_plans[i][2],
                    (char *)bad_plans[i][3], NULL};
    CHECK_EQ_INT(tmsys_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }

  /* --- disk execution with recording fake tools -------------------- */
  char sb[320];
  char bin[384];
  char badbin[384];
  char data[384];
  char usb[448];
  char etc[384];
  char fstab[448];
  char fstab2[448];
  char logp[448];
  char tool[448];
  snprintf(sb, sizeof(sb), "%s/sb", dir);
  snprintf(bin, sizeof(bin), "%s/bin", sb);
  snprintf(badbin, sizeof(badbin), "%s/badbin", sb);
  snprintf(data, sizeof(data), "%s/data", sb);
  snprintf(usb, sizeof(usb), "%s/USB Disk", data);
  snprintf(etc, sizeof(etc), "%s/etc", sb);
  snprintf(fstab, sizeof(fstab), "%s/fstab", etc);
  snprintf(fstab2, sizeof(fstab2), "%s/fstab2", etc);
  snprintf(logp, sizeof(logp), "%s/tools.log", sb);
  (void)mkdir(sb, 0700);
  (void)mkdir(bin, 0700);
  (void)mkdir(badbin, 0700);
  (void)mkdir(data, 0700);
  (void)mkdir(usb, 0700);
  (void)mkdir(etc, 0700);
  static const char *const tools[] = {
      "mount",  "umount",   "mkfs.ext4", "mkfs.vfat", "mkfs.exfat",
      "udevadm", "parted",  "wipefs",    "systemctl", "e2label",
      "fatlabel", "exfatlabel"};
  for (size_t i = 0; i < sizeof(tools) / sizeof(tools[0]); i++) {
    snprintf(tool, sizeof(tool), "%s/%s", bin, tools[i]);
    CHECK_EQ_INT(write_tool(tool, logp, tools[i]), 0);
  }
  snprintf(tool, sizeof(tool), "%s/mount", badbin);
  CHECK_EQ_INT(write_fixture(tool, "#!/bin/sh\nexit 7\n"), 0);
  CHECK_EQ_INT(chmod(tool, 0755), 0);
  (void)unlink(logp);
  CHECK_EQ_INT(write_fixture(fstab,
                             "# /etc/fstab\n"
                             "UUID=root / ext4 defaults 0 1\n"),
               0);
  CHECK_EQ_INT(write_fixture(fstab2,
                             "UUID=ABCD-1234 /x exfat defaults 0 0\n"),
               0);

  char *mount_exec[] = {"td-tmsystem", "--disk-exec", "mount", "/dev/sda1",
                        "fs=ext4", NULL, NULL, NULL};
  char target_opt[512];
  snprintf(target_opt, sizeof(target_opt), "target=%s", usb);
  char toolroot_opt[512];
  snprintf(toolroot_opt, sizeof(toolroot_opt), "tool_root=%s", bin);
  mount_exec[5] = target_opt;
  mount_exec[6] = toolroot_opt;
  CHECK_EQ_INT(tmsys_run(mount_exec, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "exec=ok\n") != NULL);
  char logbuf[16384];
  CHECK_EQ_INT(read_text(logp, logbuf, sizeof(logbuf)), 0);
  CHECK(strstr(logbuf, "mount /dev/sda1 ") != NULL);
  CHECK(strstr(logbuf, usb) != NULL);

  (void)unlink(logp);
  char *format_exec[] = {"td-tmsystem", "--disk-exec", "format", "/dev/sda1",
                         "fs=ext4", "label=Data", NULL, NULL};
  format_exec[6] = toolroot_opt;
  CHECK_EQ_INT(tmsys_run(format_exec, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "exec=ok\n") != NULL);
  CHECK_EQ_INT(read_text(logp, logbuf, sizeof(logbuf)), 0);
  CHECK(strstr(logbuf, "mkfs.ext4 -F -L Data /dev/sda1\n") != NULL);
  CHECK(strstr(logbuf, "udevadm settle --timeout=10\n") != NULL);

  (void)unlink(logp);
  char *reset_exec[] = {"td-tmsystem", "--disk-exec", "reset-disk", "/dev/sdb",
                        NULL, NULL};
  reset_exec[4] = toolroot_opt;
  CHECK_EQ_INT(tmsys_run(reset_exec, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK_EQ_INT(read_text(logp, logbuf, sizeof(logbuf)), 0);
  CHECK(strstr(logbuf, "wipefs -a /dev/sdb\n") != NULL);
  CHECK(strstr(logbuf, "parted -s /dev/sdb mklabel gpt\n") != NULL);
  CHECK(strstr(logbuf, "udevadm settle --timeout=10\n") != NULL);

  char *fail_exec[] = {"td-tmsystem", "--disk-exec", "mount", "/dev/sda1",
                       "fs=ext4", NULL, NULL, NULL};
  char badroot_opt[512];
  snprintf(badroot_opt, sizeof(badroot_opt), "tool_root=%s", badbin);
  fail_exec[5] = target_opt;
  fail_exec[6] = badroot_opt;
  CHECK_EQ_INT(tmsys_run(fail_exec, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  CHECK_EQ_INT(write_fixture(fstab,
                             "# /etc/fstab\n"
                             "UUID=root / ext4 defaults 0 1\n"),
               0);
  char fstab_opt[512];
  char data_opt[512];
  snprintf(fstab_opt, sizeof(fstab_opt), "fstab=%s", fstab);
  snprintf(data_opt, sizeof(data_opt), "data_dir=%s", data);
  char *automount_exec[] = {"td-tmsystem", "--disk-exec",
                            "auto-mount-partition", "/dev/sda1", "fs=exfat",
                            "uuid=ABCD-1234", "enabled=1", NULL, NULL, NULL,
                            NULL, NULL};
  automount_exec[7] = target_opt;
  automount_exec[8] = fstab_opt;
  automount_exec[9] = data_opt;
  automount_exec[10] = toolroot_opt;
  CHECK_EQ_INT(tmsys_run(automount_exec, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "fstab=enabled\n") != NULL);
  CHECK(strstr(out, "exec=ok\n") != NULL);
  CHECK_EQ_INT(read_text(fstab, logbuf, sizeof(logbuf)), 0);
  CHECK(strstr(logbuf, "UUID=root / ext4 defaults 0 1\n") != NULL);
  CHECK(strstr(logbuf, "# TMSYSTEM-AUTOMOUNT=ABCD-1234") != NULL);
  CHECK(strstr(logbuf, "defaults,nofail,x-systemd.device-timeout=10s,"
                       "uid=1000,gid=1000,umask=0022") != NULL);
  CHECK(strstr(logbuf, "\\040") != NULL);
  CHECK_EQ_INT(read_text(logp, logbuf, sizeof(logbuf)), 0);
  CHECK(strstr(logbuf, "systemctl daemon-reload\n") != NULL);

  char *disable_exec[] = {"td-tmsystem", "--disk-exec",
                          "auto-mount-partition", "/dev/sda1", "fs=exfat",
                          "uuid=ABCD-1234", "enabled=0", NULL, NULL, NULL,
                          NULL, NULL};
  disable_exec[7] = fstab_opt;
  disable_exec[8] = toolroot_opt;
  CHECK_EQ_INT(tmsys_run(disable_exec, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "fstab=disabled\n") != NULL);
  CHECK_EQ_INT(read_text(fstab, logbuf, sizeof(logbuf)), 0);
  CHECK(strstr(logbuf, "TMSYSTEM-AUTOMOUNT") == NULL);
  CHECK(strstr(logbuf, "UUID=root / ext4 defaults 0 1\n") != NULL);

  char *dup_exec[] = {"td-tmsystem", "--disk-exec", "auto-mount-partition",
                      "/dev/sda1", "fs=exfat", "uuid=ABCD-1234",
                      "enabled=1", NULL, NULL, NULL, NULL, NULL};
  dup_exec[7] = target_opt;
  dup_exec[8] = fstab_opt;
  dup_exec[9] = data_opt;
  dup_exec[10] = toolroot_opt;
  (void)unlink(fstab);
  CHECK_EQ_INT(write_fixture(fstab,
                             "UUID=ABCD-1234 /x exfat defaults 0 0\n"),
               0);
  CHECK_EQ_INT(tmsys_run(dup_exec, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char fstab_link[448];
  snprintf(fstab_link, sizeof(fstab_link), "%s/fstab.link", etc);
  (void)unlink(fstab_link);
  CHECK_EQ_INT(symlink(fstab, fstab_link), 0);
  char *link_exec[] = {"td-tmsystem", "--disk-exec", "auto-mount-partition",
                       "/dev/sda1", "fs=exfat", "uuid=ABCD-1234",
                       "enabled=0", NULL, NULL, NULL};
  char link_opt[512];
  snprintf(link_opt, sizeof(link_opt), "fstab=%s", fstab_link);
  link_exec[7] = link_opt;
  link_exec[8] = toolroot_opt;
  CHECK_EQ_INT(tmsys_run(link_exec, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char outside[384];
  snprintf(outside, sizeof(outside), "%s/outside", sb);
  (void)mkdir(outside, 0700);
  char outside_opt[512];
  snprintf(outside_opt, sizeof(outside_opt), "target=%s", outside);
  char *outside_exec[] = {"td-tmsystem", "--disk-exec", "auto-mount-partition",
                          "/dev/sda1", "fs=exfat", "uuid=ABCD-1234",
                          "enabled=1", NULL, NULL, NULL, NULL, NULL};
  outside_exec[7] = outside_opt;
  outside_exec[8] = fstab_opt;
  outside_exec[9] = data_opt;
  outside_exec[10] = toolroot_opt;
  CHECK_EQ_INT(tmsys_run(outside_exec, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  /* --- privileged helper entry point (self-test fake tools) --------- */
  char lsblk_file[448];
  snprintf(lsblk_file, sizeof(lsblk_file), "%s/lsblk.txt", sb);
  CHECK_EQ_INT(write_fixture(
                   lsblk_file,
                   "NAME=\"sda\" PATH=\"/dev/sda\" TYPE=\"disk\" "
                   "SIZE=\"1000\" RM=\"1\" MODEL=\"USB\" TRAN=\"usb\" "
                   "FSTYPE=\"\" UUID=\"\" MOUNTPOINTS=\"\" PKNAME=\"\"\n"
                   "NAME=\"sda1\" PATH=\"/dev/sda1\" TYPE=\"part\" "
                   "SIZE=\"999\" RM=\"1\" MODEL=\"\" TRAN=\"usb\" "
                   "FSTYPE=\"exfat\" UUID=\"ABCD-1234\" MOUNTPOINTS=\"\" "
                   "PKNAME=\"sda\"\n"
                   "NAME=\"nvme0n1\" PATH=\"/dev/nvme0n1\" TYPE=\"disk\" "
                   "SIZE=\"2000\" RM=\"0\" MODEL=\"SSD\" TRAN=\"nvme\" "
                   "FSTYPE=\"\" UUID=\"\" MOUNTPOINTS=\"\" PKNAME=\"\"\n"
                   "NAME=\"nvme0n1p2\" PATH=\"/dev/nvme0n1p2\" "
                   "TYPE=\"part\" SIZE=\"2000\" RM=\"0\" MODEL=\"\" "
                   "TRAN=\"nvme\" FSTYPE=\"ext4\" UUID=\"root\" "
                   "MOUNTPOINTS=\"/\" PKNAME=\"nvme0n1\"\n"),
               0);
  snprintf(tool, sizeof(tool), "%s/lsblk", bin);
  char lsblk_body[1024];
  snprintf(lsblk_body, sizeof(lsblk_body), "#!/bin/sh\nexec cat '%s'\n",
           lsblk_file);
  CHECK_EQ_INT(write_fixture(tool, lsblk_body), 0);
  CHECK_EQ_INT(chmod(tool, 0755), 0);

  char *helper[] = {"td-tmsystem", "--helper", NULL};
  char req[2048];
  char helper_out[8192];

  (void)unlink(logp);
  snprintf(req, sizeof(req),
           "action=mount\ndevice=/dev/sda1\nfs=ext4\ntarget=%s\n"
           "uid=1000\ngid=1000\ntool_root=%s\n",
           usb, bin);
  CHECK_EQ_INT(tmsys_run_input(helper, req, helper_out, sizeof(helper_out),
                               &status),
               0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(helper_out, "ok=1\n") != NULL);
  CHECK(strstr(helper_out, "exec=ok\n") != NULL);
  CHECK_EQ_INT(read_text(logp, logbuf, sizeof(logbuf)), 0);
  CHECK(strstr(logbuf, "mount /dev/sda1 ") != NULL);

  (void)unlink(logp);
  snprintf(req, sizeof(req),
           "action=reset-disk\ndevice=/dev/nvme0n1\ntool_root=%s\n", bin);
  CHECK_EQ_INT(tmsys_run_input(helper, req, helper_out, sizeof(helper_out),
                               &status),
               0);
  CHECK_EQ_INT(status, 3);
  CHECK(strstr(helper_out, "ok=1") == NULL);
  CHECK(access(logp, F_OK) != 0);

  snprintf(req, sizeof(req),
           "action=reset-disk\ndevice=/dev/sdz\ntool_root=%s\n", bin);
  CHECK_EQ_INT(tmsys_run_input(helper, req, helper_out, sizeof(helper_out),
                               &status),
               0);
  CHECK_EQ_INT(status, 3);

  snprintf(req, sizeof(req),
           "action=create-partition\ndevice=/dev/sda\nfs=ext4\n"
           "new=/dev/sr0\ntool_root=%s\n",
           bin);
  CHECK_EQ_INT(tmsys_run_input(helper, req, helper_out, sizeof(helper_out),
                               &status),
               0);
  CHECK_EQ_INT(status, 3);

  snprintf(req, sizeof(req),
           "action=reset-disk\ndevice=/dev/sda\nhack=1\ntool_root=%s\n", bin);
  CHECK_EQ_INT(tmsys_run_input(helper, req, helper_out, sizeof(helper_out),
                               &status),
               0);
  CHECK_EQ_INT(status, 3);

  snprintf(req, sizeof(req),
           "action=reset-disk\ndevice=/dev/sda\ndevice=/dev/sdb\n"
           "tool_root=%s\n",
           bin);
  CHECK_EQ_INT(tmsys_run_input(helper, req, helper_out, sizeof(helper_out),
                               &status),
               0);
  CHECK_EQ_INT(status, 3);

  snprintf(req, sizeof(req), "action=reset-disk\ndevice=/dev/sda\n");
  CHECK_EQ_INT(tmsys_run_input(helper, req, helper_out, sizeof(helper_out),
                               &status),
               0);
  CHECK_EQ_INT(status, 3);

  CHECK_EQ_INT(write_fixture(fstab,
                             "# /etc/fstab\n"
                             "UUID=root / ext4 defaults 0 1\n"),
               0);
  (void)unlink(logp);
  snprintf(req, sizeof(req),
           "action=auto-mount-partition\ndevice=/dev/sda1\nfs=exfat\n"
           "uuid=ABCD-1234\ntarget=%s\nuid=1000\ngid=1000\nenabled=1\n"
           "tool_root=%s\nfstab=%s\ndata_dir=%s\n",
           usb, bin, fstab, data);
  CHECK_EQ_INT(tmsys_run_input(helper, req, helper_out, sizeof(helper_out),
                               &status),
               0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(helper_out, "fstab=enabled\n") != NULL);
  CHECK_EQ_INT(read_text(fstab, logbuf, sizeof(logbuf)), 0);
  CHECK(strstr(logbuf, "# TMSYSTEM-AUTOMOUNT=ABCD-1234") != NULL);
  CHECK_EQ_INT(read_text(logp, logbuf, sizeof(logbuf)), 0);
  CHECK(strstr(logbuf, "systemctl daemon-reload\n") != NULL);

  snprintf(req, sizeof(req),
           "action=auto-mount-partition\ndevice=/dev/sda1\nfs=exfat\n"
           "uuid=ABCD-1234\nenabled=0\ntool_root=%s\nfstab=%s\n"
           "data_dir=%s\n",
           bin, fstab, data);
  CHECK_EQ_INT(tmsys_run_input(helper, req, helper_out, sizeof(helper_out),
                               &status),
               0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(helper_out, "fstab=disabled\n") != NULL);
  CHECK_EQ_INT(read_text(fstab, logbuf, sizeof(logbuf)), 0);
  CHECK(strstr(logbuf, "TMSYSTEM-AUTOMOUNT") == NULL);

  /* Helper gate policy: privileged callers may not inject tool roots. */
  char *gate_ok[] = {"td-tmsystem", "--helper-gate", "1000", "1000", "0",
                     bin, NULL};
  CHECK_EQ_INT(tmsys_run(gate_ok, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "allowed=1\n") != NULL);
  char *gate_unpriv_no_root[] = {"td-tmsystem", "--helper-gate", "1000",
                                 "1000", "0", "", NULL};
  CHECK_EQ_INT(tmsys_run(gate_unpriv_no_root, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *gate_sudo_root[] = {"td-tmsystem", "--helper-gate", "1000", "0", "1",
                            bin, NULL};
  CHECK_EQ_INT(tmsys_run(gate_sudo_root, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *gate_sudo[] = {"td-tmsystem", "--helper-gate", "1000", "0", "1", "",
                       NULL};
  CHECK_EQ_INT(tmsys_run(gate_sudo, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "allowed=1\n") != NULL);
  char *gate_root[] = {"td-tmsystem", "--helper-gate", "0", "0", "0", "", NULL};
  CHECK_EQ_INT(tmsys_run(gate_root, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  char *gate_setuid[] = {"td-tmsystem", "--helper-gate", "1000", "0", "0", "",
                         NULL};
  CHECK_EQ_INT(tmsys_run(gate_setuid, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  (void)unlink(fstab);
  (void)unlink(fstab2);
  (void)unlink(fstab_link);
  (void)unlink(logp);
  for (size_t i = 0; i < sizeof(tools) / sizeof(tools[0]); i++) {
    snprintf(tool, sizeof(tool), "%s/%s", bin, tools[i]);
    (void)unlink(tool);
  }
  snprintf(tool, sizeof(tool), "%s/mount", badbin);
  (void)unlink(tool);
  (void)unlink(lsblk_file);
  (void)rmdir(badbin);
  (void)rmdir(bin);
  (void)rmdir(usb);
  (void)rmdir(outside);
  (void)rmdir(data);
  (void)rmdir(etc);
  (void)rmdir(sb);

  char *bad_disks[] = {"td-tmsystem", "--disks", bad_path, NULL};
  CHECK_EQ_INT(tmsys_run(bad_disks, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  (void)unlink(lsblk_path);
  (void)unlink(fstab_path);
  (void)unlink(bad_path);
  (void)rmdir(dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmsys: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmsys: ok\n");
  return 0;
}