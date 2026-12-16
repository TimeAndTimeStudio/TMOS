/* test-tmg-commands.c — TME/build/run/TSL command planning. */
#include "test.h"
#include "td-tmg-test-util.h"

int main(void) {
  char out[8192];
  int status = -1;

  char *t0[] = {"td-tmg", "--tme-path", "/home/u/Game", "0", NULL};
  CHECK_EQ_INT(tmg_run(t0, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "path=/home/u/Game/TME/tme/bin/tme\n") != NULL);
  char *t1[] = {"td-tmg", "--tme-path", "/home/u/Game/", "1", NULL};
  CHECK_EQ_INT(tmg_run(t1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "path=/home/u/Game/TME/tme/bin/tme.cmd\n") != NULL);
  char *t2[] = {"td-tmg", "--tme-path", "/home/u/Game", "2", NULL};
  CHECK_EQ_INT(tmg_run(t2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "path=/home/u/Game/tme/bin/tme\n") != NULL);
  char *t3[] = {"td-tmg", "--tme-path", "/home/u/Game", "3", NULL};
  CHECK_EQ_INT(tmg_run(t3, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "path=/home/u/Game/tme/bin/tme.cmd\n") != NULL);
  char *t4[] = {"td-tmg", "--tme-path", "/home/u/Game", "4", NULL};
  CHECK_EQ_INT(tmg_run(t4, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *b0[] = {"td-tmg", "--build-output", "/home/u/Game", "0", NULL};
  CHECK_EQ_INT(tmg_run(b0, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "path=/home/u/Game/build/index.html\n") != NULL);
  char *b1[] = {"td-tmg", "--build-output", "/home/u/Game", "1", NULL};
  CHECK_EQ_INT(tmg_run(b1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "path=/home/u/Game/dist/index.html\n") != NULL);
  char *b2[] = {"td-tmg", "--build-output", "/home/u/Game", "2", NULL};
  CHECK_EQ_INT(tmg_run(b2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "path=/home/u/Game/out/index.html\n") != NULL);
  char *b3[] = {"td-tmg", "--build-output", "/home/u/Game", "3", NULL};
  CHECK_EQ_INT(tmg_run(b3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *ba[] = {"td-tmg", "--build-args", "/home/u/Game/TME/tme/bin/tme",
                NULL};
  CHECK_EQ_INT(tmg_run(ba, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "argv=2\n") != NULL);
  CHECK(strstr(out, "arg0=/home/u/Game/TME/tme/bin/tme\n") != NULL);
  CHECK(strstr(out, "arg1=build\n") != NULL);

  char *ra[] = {"td-tmg", "--run-args", "./TME/tme/bin/tme", NULL};
  CHECK_EQ_INT(tmg_run(ra, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "arg0=./TME/tme/bin/tme\n") != NULL);
  CHECK(strstr(out, "arg1=run\n") != NULL);

  char *s1[] = {"td-tmg", "--tsl-args", "build", "main.tsl", "main.js", NULL};
  CHECK_EQ_INT(tmg_run(s1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "argv=4\n") != NULL);
  CHECK(strstr(out, "arg0=build\n") != NULL);
  CHECK(strstr(out, "arg1=main.tsl\n") != NULL);
  CHECK(strstr(out, "arg2=-o\n") != NULL);
  CHECK(strstr(out, "arg3=main.js\n") != NULL);

  char *s2[] = {"td-tmg", "--tsl-args", "build", "main.tsl", NULL};
  CHECK_EQ_INT(tmg_run(s2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "argv=2\n") != NULL);

  char *s3[] = {"td-tmg", "--tsl-args", "check", "src/player.TSL", NULL};
  CHECK_EQ_INT(tmg_run(s3, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "argv=2\n") != NULL);
  CHECK(strstr(out, "arg0=check\n") != NULL);
  CHECK(strstr(out, "arg1=src/player.TSL\n") != NULL);

  char *s4[] = {"td-tmg", "--tsl-args", "run", "main.tsl", NULL};
  CHECK_EQ_INT(tmg_run(s4, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "arg0=run\n") != NULL);

  char *s5[] = {"td-tmg", "--tsl-args", "build", "main.js", NULL};
  CHECK_EQ_INT(tmg_run(s5, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *s6[] = {"td-tmg", "--tsl-args", "build", "main", NULL};
  CHECK_EQ_INT(tmg_run(s6, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmg-commands: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmg-commands: ok\n");
  return 0;
}