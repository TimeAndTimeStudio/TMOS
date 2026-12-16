/* test-shell-grid.c — end-to-end: the real td-shell program lays out the app
 * grid (area/cell/count → columns/rows/cell rects) and hit-tests cells
 * (phase M4/M7: app-grid layout model hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_grid(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--grid", (char *)NULL);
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
    printf("test-shell-grid: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-grid: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_grid(bin, out, sizeof(out));
  printf("--- td-shell --grid ---\n%s"
         "-----------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* 12 cells of 100x120 with 20px gaps in 1000x700 → 8 columns, 2 rows. */
  CHECK(strstr(out, "grid count=12 columns=8 rows=2") != NULL);

  /* Cell rects (grid centred in the area at origin 30,220). */
  CHECK(strstr(out, "grid cell 0 x=30 y=220 w=100 h=120") != NULL);
  CHECK(strstr(out, "grid cell 1 x=150 y=220 w=100 h=120") != NULL);
  CHECK(strstr(out, "grid cell 5 x=630 y=220 w=100 h=120") != NULL);
  CHECK(strstr(out, "grid cell 8 x=30 y=360 w=100 h=120") != NULL);

  /* Hit-testing: inside cells vs the gap vs outside the area. */
  CHECK(strstr(out, "grid hit 35,225 -> 0") != NULL);
  CHECK(strstr(out, "grid hit 150,220 -> 1") != NULL);
  CHECK(strstr(out, "grid hit 130,260 -> -1") != NULL);
  CHECK(strstr(out, "grid hit 10,10 -> -1") != NULL);

  /* A cell wider than the area still yields one column. */
  CHECK(strstr(out, "grid narrow columns=1") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-grid: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-grid: ok\n");
  return 0;
}
