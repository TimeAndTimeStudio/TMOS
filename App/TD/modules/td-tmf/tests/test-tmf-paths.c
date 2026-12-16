/* test-tmf-paths.c — containment, absolute paths, copy-name planning. */
#include "test.h"
#include "td-tmf-test-util.h"

int main(void) {
  char out[4096];
  int status = -1;

  char *version[] = {"td-tmf", "--version", NULL};
  CHECK_EQ_INT(tmf_run(version, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "td-tmf 0.1.0") != NULL);

  char *r1[] = {"td-tmf", "--resolve-within", "/srv/files", "a/b", NULL};
  CHECK_EQ_INT(tmf_run(r1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "path=/srv/files/a/b\n") != NULL);

  char *r2[] = {"td-tmf", "--resolve-within", "/srv/files", "a/../b", NULL};
  CHECK_EQ_INT(tmf_run(r2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "path=/srv/files/b\n") != NULL);

  char *r3[] = {"td-tmf", "--resolve-within", "/srv/files", "", NULL};
  CHECK_EQ_INT(tmf_run(r3, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "path=/srv/files\n") != NULL);

  char *r4[] = {"td-tmf", "--resolve-within", "/", "etc", NULL};
  CHECK_EQ_INT(tmf_run(r4, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "path=/etc\n") != NULL);

  static const char *escapes[][2] = {
      {"/srv/files", "../x"},
      {"/srv/files", "/etc/passwd"},
      {"/srv/files", "/srv/files/../x"},
      {"/srv/files/sub", "../../x"},
  };
  for (size_t i = 0; i < sizeof(escapes) / sizeof(escapes[0]); i++) {
    char *args[] = {"td-tmf", "--resolve-within", (char *)escapes[i][0],
                    (char *)escapes[i][1], NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }

  char *a1[] = {"td-tmf", "--abs-path", "/home/u", "  a/b  ", NULL};
  CHECK_EQ_INT(tmf_run(a1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "path=/home/u/a/b\n") != NULL);

  char *a2[] = {"td-tmf", "--abs-path", "/x", "/y/../z", NULL};
  CHECK_EQ_INT(tmf_run(a2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "path=/z\n") != NULL);

  char *a3[] = {"td-tmf", "--abs-path", "/x", "   ", NULL};
  CHECK_EQ_INT(tmf_run(a3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  struct {
    const char *name;
    const char *n;
    const char *want;
  } copies[] = {
      {"note.txt", "1", "name=note (copy).txt\n"},
      {"note.txt", "3", "name=note (copy 3).txt\n"},
      {"noext", "2", "name=noext (copy 2)\n"},
      {".bashrc", "1", "name=.bashrc (copy)\n"},
      {"a.tar.gz", "2", "name=a.tar (copy 2).gz\n"},
  };
  for (size_t i = 0; i < sizeof(copies) / sizeof(copies[0]); i++) {
    char *args[] = {"td-tmf", "--copy-name", (char *)copies[i].name,
                    (char *)copies[i].n, NULL};
    CHECK_EQ_INT(tmf_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, copies[i].want) != NULL);
  }

  if (g_failures != 0) {
    fprintf(stderr, "test-tmf-paths: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmf-paths: ok\n");
  return 0;
}