/* test-tmf-disks.c — filesystem classes, device/uuid/fstype validation. */
#include "test.h"
#include "td-tmf-test-util.h"

int main(void) {
  char out[4096];
  int status = -1;

  struct {
    const char *fs;
    const char *want;
  } classes[] = {
      {"ext4", "auto=1\nuidgid=0\nrootown=1\n"},
      {"vfat", "auto=1\nuidgid=1\nrootown=0\n"},
      {"NTFS3", "auto=1\nuidgid=1\nrootown=0\n"},
      {"btrfs", "auto=1\nuidgid=0\nrootown=1\n"},
      {"iso9660", "auto=0\nuidgid=0\nrootown=0\n"},
  };
  for (size_t i = 0; i < sizeof(classes) / sizeof(classes[0]); i++) {
    char *args[] = {"td-tmf", "--fs", (char *)classes[i].fs, NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, classes[i].want) != NULL);
  }

  static const char *good_devices[] = {
      "/dev/sdb1", "/dev/mapper/vg-lv", "/dev/disk/by-uuid/1234-ABCD"};
  for (size_t i = 0; i < sizeof(good_devices) / sizeof(good_devices[0]); i++) {
    char *args[] = {"td-tmf", "--device-path", (char *)good_devices[i], NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "valid=1\n") != NULL);
  }

  static const char *bad_devices[] = {
      "sdb1", "/dev/", "/dev/sd;rm", "/dev/../etc", "/dev/sd b"};
  for (size_t i = 0; i < sizeof(bad_devices) / sizeof(bad_devices[0]); i++) {
    char *args[] = {"td-tmf", "--device-path", (char *)bad_devices[i], NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "valid=0\n") != NULL);
  }

  char *uuid_ok[] = {"td-tmf", "--uuid", "1234-ABCD", NULL};
  CHECK_EQ_INT(tmf_run(uuid_ok, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);

  static const char *bad_uuids[] = {"1234", "zzzz-zzzz", "1234 ABCD",
                                    "1234-ABCD-EFGH-IJKL-MNOP-QRST-UVWX"};
  for (size_t i = 0; i < sizeof(bad_uuids) / sizeof(bad_uuids[0]); i++) {
    char *args[] = {"td-tmf", "--uuid", (char *)bad_uuids[i], NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }

  static const char *good_fs[] = {"ext4", "ntfs3", "x_y", "f2fs"};
  for (size_t i = 0; i < sizeof(good_fs) / sizeof(good_fs[0]); i++) {
    char *args[] = {"td-tmf", "--fstype", (char *)good_fs[i], NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
  }

  static const char *bad_fs[] = {"", "a b", "ext4/", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"};
  for (size_t i = 0; i < sizeof(bad_fs) / sizeof(bad_fs[0]); i++) {
    char *args[] = {"td-tmf", "--fstype", (char *)bad_fs[i], NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }

  if (g_failures != 0) {
    fprintf(stderr, "test-tmf-disks: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmf-disks: ok\n");
  return 0;
}