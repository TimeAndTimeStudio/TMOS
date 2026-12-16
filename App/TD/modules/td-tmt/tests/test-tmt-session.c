/* test-tmt-session.c — session registry (spawn/read/resize/close) + launch
 * queue (FIFO, expiry, validation, capacity) through the CLI demos. */
#include "test.h"
#include "td-tmt-test-util.h"

int main(void) {
  char out[32768];
  int status = -1;

  char *demo[] = {"td-tmt", "--session-demo", NULL};
  CHECK_EQ_INT(tmt_run(demo, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "id=t1\n") != NULL);
  CHECK(strstr(out, "count=1\n") != NULL);
  CHECK(strstr(out, "out=hello\n") != NULL);
  CHECK(strstr(out, "exit=0\n") != NULL);
  CHECK(strstr(out, "resize=0\n") != NULL);
  CHECK(strstr(out, "cols=100\n") != NULL);
  CHECK(strstr(out, "rows=40\n") != NULL);
  CHECK(strstr(out, "resize-bad=-1\n") != NULL);
  CHECK(strstr(out, "count=2\n") != NULL);
  CHECK(strstr(out, "exit2=7\n") != NULL);
  CHECK(strstr(out, "count-after-close=1\n") != NULL);
  CHECK(strstr(out, "count-final=0\n") != NULL);
  CHECK(strstr(out, "find-missing=-4\n") != NULL);

  char *launch[] = {"td-tmt", "--launch-demo", NULL};
  CHECK_EQ_INT(tmt_run(launch, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "pending-before=1\n") != NULL);
  CHECK(strstr(out, "pending=2\n") != NULL);
  CHECK(strstr(out, "claim=one\n") != NULL);
  CHECK(strstr(out, "cwd=/tmp\n") != NULL);
  CHECK(strstr(out, "claim=two\n") != NULL);
  CHECK(strstr(out, "cwd=\n") != NULL);
  CHECK(strstr(out, "claim-missing=1\n") != NULL);
  CHECK(strstr(out, "expired-pending=0\n") != NULL);
  CHECK(strstr(out, "expired-claim-missing=1\n") != NULL);
  CHECK(strstr(out, "bad-command=-1\n") != NULL);
  CHECK(strstr(out, "bad-cwd=-1\n") != NULL);
  CHECK(strstr(out, "full=-6\n") != NULL);
  CHECK(strstr(out, "filled=50\n") != NULL);
  CHECK(strstr(out, "pending-filled=50\n") != NULL);
  CHECK(strstr(out, "first=f0\n") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmt-session: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmt-session: ok\n");
  return 0;
}
