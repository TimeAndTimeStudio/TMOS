/* test-tmgit-name.c — repository name/path validation (SPEC §9.1). */
#include "test.h"
#include "td-tmgit-test-util.h"

int main(void) {
  char out[4096];
  int status = -1;

  char *version[] = {"td-tmgit", "--version", NULL};
  CHECK_EQ_INT(tmgit_run(version, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "td-tmgit 0.1.0") != NULL);

  char *ok1[] = {"td-tmgit", "--validate-name", "repo", NULL};
  CHECK_EQ_INT(tmgit_run(ok1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "ok=1\n") != NULL);
  CHECK(strstr(out, "name=repo\n") != NULL);

  char *trim[] = {"td-tmgit", "--validate-name", "  A.b_c-1  ", NULL};
  CHECK_EQ_INT(tmgit_run(trim, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "name=A.b_c-1\n") != NULL);

  char long_name[80];
  for (int i = 0; i < 64; i++) {
    long_name[i] = (char)('a' + (i % 26));
  }
  long_name[64] = '\0';
  char *ok64[] = {"td-tmgit", "--validate-name", long_name, NULL};
  CHECK_EQ_INT(tmgit_run(ok64, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "ok=1\n") != NULL);

  static const char *bad[] = {
      "",      "-x",     ".x",    "a/",    "a b",   "a.git", "a.",
      "CON",   "con",    "LPT1",  "ดี",    "a\nb", "a@b",   "a:b"};
  for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
    char *args[] = {"td-tmgit", "--validate-name", (char *)bad[i], NULL};
    CHECK_EQ_INT(tmgit_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }
  long_name[64] = 'a';
  long_name[65] = '\0';
  char *too_long[] = {"td-tmgit", "--validate-name", long_name, NULL};
  CHECK_EQ_INT(tmgit_run(too_long, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *resolve[] = {"td-tmgit", "--resolve-repo", "/srv/tmgit/data/repos/",
                     "repo", NULL};
  CHECK_EQ_INT(tmgit_run(resolve, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "path=/srv/tmgit/data/repos/repo\n") != NULL);

  char *resolve_bad[] = {"td-tmgit", "--resolve-repo", "/srv/repos", "../x",
                         NULL};
  CHECK_EQ_INT(tmgit_run(resolve_bad, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmgit-name: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmgit-name: ok\n");
  return 0;
}