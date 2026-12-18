/* test-tmc-proc.c — /proc self read, service grouping, stop plan, locks. */
#include <sys/file.h>

#include "test.h"
#include "td-tmc-test-util.h"

int main(void) {
  char out[16384];
  int status = -1;

  char *self[] = {"td-tmc", "--proc-self", NULL};
  CHECK_EQ_INT(tmc_run(self, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "pid=") != NULL);
  CHECK(strstr(out, "uid=") != NULL);
  CHECK(strstr(out, "argc=2\n") != NULL);
  CHECK(strstr(out, "exe=") != NULL);
  CHECK(strstr(out, "td-tmc\n") != NULL);
  char want[64];
  CHECK(snprintf(want, sizeof(want), "uid=%lu\n", (unsigned long)getuid()) > 0);
  CHECK(strstr(out, want) != NULL);

  char *services[] = {"td-tmc", "--services", NULL};
  CHECK_EQ_INT(tmc_run(services, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "services=7\n") != NULL);
  CHECK(strstr(out, "service id=tmc server=") != NULL);
  CHECK(strstr(out, "service id=tmv ") != NULL);
  CHECK(strstr(out, "procs=") != NULL);

  /* stopPids order: launcher, UI, server; duplicate pids collapse. */
  char *plan[] = {"td-tmc", "--stop-plan", "launcher:2", "ui:3", "server:1",
                  "server:1", NULL};
  CHECK_EQ_INT(tmc_run(plan, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "plan=3\n") != NULL);
  CHECK(strstr(out, "entry kind=launcher pid=2\n") != NULL);
  CHECK(strstr(out, "entry kind=ui pid=3\n") != NULL);
  CHECK(strstr(out, "entry kind=server pid=1\n") != NULL);

  /* FLOCK detection through /proc/locks. */
  char tmpl[] = "/tmp/td-tmc-lock.XXXXXX";
  int fd = mkstemp(tmpl);
  CHECK(fd >= 0);
  if (fd >= 0) {
    char *free_args[] = {"td-tmc", "--lock-held", tmpl, NULL};
    CHECK_EQ_INT(tmc_run(free_args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "held=0\n") != NULL);

    CHECK_EQ_INT(flock(fd, LOCK_EX | LOCK_NB), 0);
    char *held_args[] = {"td-tmc", "--lock-held", tmpl, NULL};
    CHECK_EQ_INT(tmc_run(held_args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "held=1\n") != NULL);

    CHECK_EQ_INT(flock(fd, LOCK_UN), 0);
    close(fd);
    remove(tmpl);
  }

  if (g_failures != 0) {
    fprintf(stderr, "test-tmc-proc: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmc-proc: ok\n");
  return 0;
}