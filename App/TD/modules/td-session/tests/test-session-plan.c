/* test-session-plan.c — end-to-end: the real td-session program builds the
 * session plan + environment and walks the lifecycle FSM (phase M6). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

/* Run `<bin> --dump`, capturing stdout+stderr.  Returns the exit status and
 * writes the combined output into `out`. */
static int run_dump(const char *bin, char *out, size_t cap) {
  int fds[2];
  if (pipe(fds) != 0) {
    return -1;
  }
  pid_t pid = fork();
  if (pid < 0) {
    close(fds[0]);
    close(fds[1]);
    return -1;
  }
  if (pid == 0) {
    close(fds[0]);
    dup2(fds[1], STDOUT_FILENO);
    dup2(fds[1], STDERR_FILENO);
    close(fds[1]);
    execl(bin, "td-session", "--dump", (char *)NULL);
    _exit(127);
  }
  close(fds[1]);
  size_t used = 0;
  for (;;) {
    if (used >= cap - 1) {
      break;
    }
    ssize_t r = read(fds[0], out + used, cap - 1 - used);
    if (r <= 0) {
      break;
    }
    used += (size_t)r;
  }
  out[used] = '\0';
  close(fds[0]);
  int status = 0;
  if (waitpid(pid, &status, 0) != pid) {
    return -1;
  }
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-session-plan: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-session", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-session-plan: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  CHECK_EQ_INT(run_dump(bin, out, sizeof(out)), 0);
  printf("--- td-session --dump ---\n%s-------------------------\n", out);

  /* The default plan, in start order. */
  CHECK(strstr(out, "start[0] compositor = td-compositor") != NULL);
  CHECK(strstr(out, "start[1] shell = td-shell") != NULL);
  CHECK(strstr(out, "start[2] settingsd = td-settingsd") != NULL);
  CHECK(strstr(out, "start[3] tray = td-trayd") != NULL);
  CHECK(strstr(out, "start[4] portal = td-portal") != NULL);
  CHECK(strstr(out, "required=true") != NULL);

  /* Teardown is the reverse. */
  CHECK(strstr(out, "stop[0] portal") != NULL);
  CHECK(strstr(out, "stop[4] compositor") != NULL);

  /* Environment. */
  CHECK(strstr(out, "env XDG_CURRENT_DESKTOP = TD") != NULL);
  CHECK(strstr(out, "env XDG_SESSION_TYPE = wayland") != NULL);

  /* Lifecycle FSM runs to completion. */
  CHECK(strstr(out, "state = inactive") != NULL);
  CHECK(strstr(out, "state = starting") != NULL);
  CHECK(strstr(out, "state = running") != NULL);
  CHECK(strstr(out, "state = stopping") != NULL);
  CHECK(strstr(out, "state = stopped") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-session-plan: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-session-plan: ok\n");
  return 0;
}
