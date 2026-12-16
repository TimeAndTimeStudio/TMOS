/* test-tml-instance.c — instance ids/names, memory, metadata, extra args. */
#include "test.h"
#include "td-tml-test-util.h"

int main(void) {
  char out[4096];
  int status = -1;

  char *version[] = {"td-tml", "--version", NULL};
  CHECK_EQ_INT(tml_run(version, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "td-tml 0.1.0") != NULL);

  static const char *good_ids[] = {"a", "abc", "a1_-", "my-world_2"};
  for (size_t i = 0; i < sizeof(good_ids) / sizeof(good_ids[0]); i++) {
    char *args[] = {"td-tml", "--instance-id", (char *)good_ids[i], NULL};
    CHECK_EQ_INT(tml_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
  }
  static const char *bad_ids[] = {"", "Abc", "-abc", "a b", "a/b"};
  for (size_t i = 0; i < sizeof(bad_ids) / sizeof(bad_ids[0]); i++) {
    char *args[] = {"td-tml", "--instance-id", (char *)bad_ids[i], NULL};
    CHECK_EQ_INT(tml_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }
  char long_id[80];
  memset(long_id, 'a', 65);
  long_id[65] = '\0';
  char *lid[] = {"td-tml", "--instance-id", long_id, NULL};
  CHECK_EQ_INT(tml_run(lid, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *n1[] = {"td-tml", "--instance-name", "  My World  ", NULL};
  CHECK_EQ_INT(tml_run(n1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "name=My World\n") != NULL);
  char *n2[] = {"td-tml", "--instance-name", "a\tb", NULL};
  CHECK_EQ_INT(tml_run(n2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *n3[] = {"td-tml", "--instance-name", "", NULL};
  CHECK_EQ_INT(tml_run(n3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char long_name[96];
  memset(long_name, 'a', 81);
  long_name[81] = '\0';
  char *n4[] = {"td-tml", "--instance-name", long_name, NULL};
  CHECK_EQ_INT(tml_run(n4, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *m1[] = {"td-tml", "--memory", "512M", NULL};
  CHECK_EQ_INT(tml_run(m1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "bytes=536870912\n") != NULL);
  CHECK(strstr(out, "upper=512M\n") != NULL);
  char *m2[] = {"td-tml", "--memory", "4g", NULL};
  CHECK_EQ_INT(tml_run(m2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "bytes=4294967296\n") != NULL);
  CHECK(strstr(out, "upper=4G\n") != NULL);
  char *m3[] = {"td-tml", "--memory", "1T", NULL};
  CHECK_EQ_INT(tml_run(m3, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "bytes=1099511627776\n") != NULL);
  static const char *bad_mem[] = {"0M", "512", "M", "512MB", "0512M"};
  for (size_t i = 0; i < sizeof(bad_mem) / sizeof(bad_mem[0]); i++) {
    char *args[] = {"td-tml", "--memory", (char *)bad_mem[i], NULL};
    CHECK_EQ_INT(tml_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }

  char *p1[] = {"td-tml", "--memory-pair", "512M", "4096M", NULL};
  CHECK_EQ_INT(tml_run(p1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *p2[] = {"td-tml", "--memory-pair", "8G", "4G", NULL};
  CHECK_EQ_INT(tml_run(p2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *p3[] = {"td-tml", "--memory-pair", "x", "4G", NULL};
  CHECK_EQ_INT(tml_run(p3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *meta1[] = {"td-tml", "--instance-meta", "client", "fabric",
                   "minecraft-bundled", "25565", "1", NULL};
  CHECK_EQ_INT(tml_run(meta1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *meta2[] = {"td-tml", "--instance-meta", "server", "fabric",
                   "minecraft-bundled", "25565", "1", NULL};
  CHECK_EQ_INT(tml_run(meta2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  static const char *bad_meta[][5] = {
      {"other", "fabric", "minecraft-bundled", "25565", "1"},
      {"client", "forge", "minecraft-bundled", "25565", "1"},
      {"client", "fabric", "system", "25565", "1"},
      {"client", "fabric", "minecraft-bundled", "0", "1"},
      {"client", "fabric", "minecraft-bundled", "65536", "1"},
      {"client", "fabric", "minecraft-bundled", "25565", "2"},
  };
  for (size_t i = 0; i < sizeof(bad_meta) / sizeof(bad_meta[0]); i++) {
    char *args[] = {"td-tml", "--instance-meta", (char *)bad_meta[i][0],
                    (char *)bad_meta[i][1], (char *)bad_meta[i][2],
                    (char *)bad_meta[i][3], (char *)bad_meta[i][4], NULL};
    CHECK_EQ_INT(tml_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }

  char *x1[] = {"td-tml", "--extra-args", "2", "a", "-x", NULL};
  CHECK_EQ_INT(tml_run(x1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *x2[] = {"td-tml", "--extra-args", "0", NULL};
  CHECK_EQ_INT(tml_run(x2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *x3[] = {"td-tml", "--extra-args", "1", "   ", NULL};
  CHECK_EQ_INT(tml_run(x3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *x4[] = {"td-tml", "--extra-args", "1", "a\tb", NULL};
  CHECK_EQ_INT(tml_run(x4, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char arg513[520];
  memset(arg513, 'a', 513);
  arg513[513] = '\0';
  char *x5[] = {"td-tml", "--extra-args", "1", arg513, NULL};
  CHECK_EQ_INT(tml_run(x5, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  if (g_failures != 0) {
    fprintf(stderr, "test-tml-instance: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tml-instance: ok\n");
  return 0;
}