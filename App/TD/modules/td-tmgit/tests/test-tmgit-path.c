/* test-tmgit-path.c — upload/tracked file path safety. */
#include "test.h"
#include "td-tmgit-test-util.h"

int main(void) {
  char out[4096];
  int status = -1;

  static const char *good[] = {
      "a.txt", "dir/sub/file.png", "a.b/c-d_e", "x y.txt",
      "ภาพ/ไฟล์.txt"};
  for (size_t i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
    char *args[] = {"td-tmgit", "--validate-path", (char *)good[i], NULL};
    CHECK_EQ_INT(tmgit_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "valid=1\n") != NULL);
  }

  static const char *bad[] = {
      "",      "/a",      "a\\b",  "a//b",  "./a",   "a/../b",
      ".git/x", "a/.GIT/b", "C:x",  "a\tb",  "a/./b", "a/"};
  for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
    char *args[] = {"td-tmgit", "--validate-path", (char *)bad[i], NULL};
    CHECK_EQ_INT(tmgit_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "valid=0\n") != NULL);
  }

  char seg255[300];
  for (int i = 0; i < 255; i++) {
    seg255[i] = 'a';
  }
  seg255[255] = '\0';
  char *okseg[] = {"td-tmgit", "--validate-path", seg255, NULL};
  CHECK_EQ_INT(tmgit_run(okseg, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);

  seg255[255] = 'a';
  seg255[256] = '\0';
  char *badseg[] = {"td-tmgit", "--validate-path", seg255, NULL};
  CHECK_EQ_INT(tmgit_run(badseg, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char bigpath[1200];
  for (size_t i = 0; i < 1100; i++) {
    bigpath[i] = (i % 2 == 0) ? 'a' : '/';
  }
  bigpath[1100] = '\0';
  char *toolong[] = {"td-tmgit", "--validate-path", bigpath, NULL};
  CHECK_EQ_INT(tmgit_run(toolong, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmgit-path: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmgit-path: ok\n");
  return 0;
}