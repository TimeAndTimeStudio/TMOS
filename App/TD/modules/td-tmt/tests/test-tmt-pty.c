/* test-tmt-pty.c — pty spawn, read, write, cwd and exit status. */
#include <sys/stat.h>

#include "test.h"
#include "td-tmt-test-util.h"

int main(void) {
  char out[16384];
  int status = -1;

  char *echo[] = {"td-tmt", "--pty-run", "3000", "-", "/bin/echo", "hello",
                  NULL};
  CHECK_EQ_INT(tmt_run(echo, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "exit=0\n") != NULL);
  CHECK(strstr(out, "output-begin\n") != NULL);
  CHECK(strstr(out, "hello") != NULL);
  CHECK(strstr(out, "output-end\n") != NULL);

  char *lines[] = {"td-tmt", "--pty-run", "3000", "-", "/bin/sh", "-c",
                   "printf 'a\\nb'", NULL};
  CHECK_EQ_INT(tmt_run(lines, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "a") != NULL);
  CHECK(strstr(out, "b") != NULL);

  char *code[] = {"td-tmt", "--pty-run", "3000", "-", "/bin/sh", "-c",
                  "exit 7", NULL};
  CHECK_EQ_INT(tmt_run(code, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "exit=7\n") != NULL);

  char tmpl[] = "/tmp/td-tmt-pty.XXXXXX";
  char *dir = mkdtemp(tmpl);
  CHECK(dir != NULL);
  if (dir != NULL) {
    char *pwd[] = {"td-tmt", "--pty-run", "3000", dir, "/bin/pwd", NULL};
    CHECK_EQ_INT(tmt_run(pwd, out, sizeof(out), &status), 0);
    CHECK(strstr(out, dir) != NULL);
    rmdir(dir);
  }

  char *send[] = {"td-tmt", "--pty-send", "3000", "-", "hi\n", "/bin/sh",
                  "-c", "read line; echo got:$line", NULL};
  CHECK_EQ_INT(tmt_run(send, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "got:hi") != NULL);
  CHECK(strstr(out, "exit=0\n") != NULL);

  char *missing[] = {"td-tmt", "--pty-run", "3000", "-", "/no/such/binary",
                     NULL};
  CHECK_EQ_INT(tmt_run(missing, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "exit=127\n") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmt-pty: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmt-pty: ok\n");
  return 0;
}