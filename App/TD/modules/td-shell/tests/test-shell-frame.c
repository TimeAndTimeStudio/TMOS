/* test-shell-frame.c — end-to-end: the real td-shell program runs the vsync
 * frame-pacing clock — should_draw (too-early wait, due+damage draw, no-damage
 * idle skip) and present (deadline re-based; no catch-up burst after a stall)
 * (phase M3/M7: frame clock hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_frame(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--frame-clock", (char *)NULL);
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
    printf("test-shell-frame: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-frame: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_frame(bin, out, sizeof(out));
  printf("--- td-shell --frame-clock ---\n%s"
         "-----------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* 60 Hz → 16.666666 ms per frame. */
  CHECK(strstr(out, "frame interval hz60=16666666") != NULL);
  CHECK(strstr(out, "frame start deadline=16666666") != NULL);

  /* Too early → wait; due with damage → draw. */
  CHECK(strstr(out, "frame draw t=0 damage=1 -> 0") != NULL);
  CHECK(strstr(out, "frame draw t=16666666 damage=1 -> 1") != NULL);
  CHECK(strstr(out, "frame present t=16666666 deadline=33333332 presented=1") !=
        NULL);

  /* No damage → skip the idle deadline and advance past now. */
  CHECK(strstr(out, "frame draw t=33333332 damage=0 -> 0 skipped=1 "
                    "deadline=49999998") != NULL);

  /* After a long stall, one present re-bases the deadline (no catch-up). */
  CHECK(strstr(out, "frame draw t=133333328 damage=1 -> 1") != NULL);
  CHECK(strstr(out, "frame present t=133333328 deadline=149999994 presented=2") !=
        NULL);

  CHECK(strstr(out, "frame totals presented=2 skipped=1") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-frame: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-frame: ok\n");
  return 0;
}
