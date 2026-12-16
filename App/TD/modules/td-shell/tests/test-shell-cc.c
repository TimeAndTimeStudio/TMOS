/* test-shell-cc.c — end-to-end: the real td-shell program drives the Control
 * Center model (Super+A open/close, quick toggles, sliders, power modal) and
 * prints the state after each step (phase M4/M7: CC model hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_cc(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--control-center", (char *)NULL);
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
    printf("test-shell-cc: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-cc: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_cc(bin, out, sizeof(out));
  printf("--- td-shell --control-center ---\n%s"
         "----------------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Closed with the model defaults. */
  CHECK(strstr(out, "cc initial") != NULL);
  CHECK(strstr(out, "open=0 page=main wifi=0 bluetooth=0 dark-mode=0 "
                    "do-not-disturb=0 airplane=0 volume=50 brightness=70") != NULL);

  /* Super+A opened it. */
  CHECK(strstr(out, "open=1 page=main wifi=0") != NULL);

  /* Toggles + sliders applied. */
  CHECK(strstr(out, "open=1 page=main wifi=1 bluetooth=1 dark-mode=1 "
                    "do-not-disturb=0 airplane=0 volume=80 brightness=40") != NULL);

  /* Power modal page, then back to main and closed. */
  CHECK(strstr(out, "open=1 page=power") != NULL);
  CHECK(strstr(out, "cc closed") != NULL);
  CHECK(strstr(out, "open=0 page=main wifi=1") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-cc: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-cc: ok\n");
  return 0;
}