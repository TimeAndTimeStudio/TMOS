/* test-shell-wm.c — end-to-end: the real td-shell program drives the
 * window-management policy (manage/focus, MRU alt-tab cycle, gap + panel
 * reserves, maximize/snap/restore, minimize, clamped move/resize, tile)
 * (phase M3/M7: window management hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_wm(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--wm", (char *)NULL);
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
    printf("test-shell-wm: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-wm: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_wm(bin, out, sizeof(out));
  printf("--- td-shell --wm ---\n%s"
         "---------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Default work area, no gap; manage is idempotent (count stays 3). */
  CHECK(strstr(out, "wm work-area=0,0,1920,1080 gap=0") != NULL);
  CHECK(strstr(out, "wm manage a=0 b=0 c=0 again=0 count=3") != NULL);

  /* Focus + MRU alt-tab cycle: [c,b,a] -> next = b -> next = a. */
  CHECK(strstr(out, "wm focused-c=1") != NULL);
  CHECK(strstr(out, "wm focus-next1=b 1 stack=3") != NULL);
  CHECK(strstr(out, "wm focus-next2=a 1") != NULL);

  /* Gap + top-panel reserve shrink the inner area. */
  CHECK(strstr(out, "wm gap=10 reserve-top=32") != NULL);

  /* Maximize fills the inner area; snap halves it; restore returns the saved
   * geometry and clears the snap state. */
  CHECK(strstr(out, "wm maximize rc=0 snap=4 is-max=1") != NULL);
  CHECK(strstr(out, "wm max(c) geom=10,42,1900,1028 visible=1") != NULL);
  CHECK(strstr(out, "wm snap-left(c) geom=10,42,950,1028 visible=1") != NULL);
  CHECK(strstr(out, "wm snap-right(c) geom=960,42,950,1028 visible=1") != NULL);
  CHECK(strstr(out, "wm restore(c) geom=200,200,700,500 visible=1") != NULL);
  CHECK(strstr(out, "wm restore snap=0 is-max=0") != NULL);

  /* Minimize hides + drops from the MRU; restore re-shows and re-fronts it. */
  CHECK(strstr(out, "wm minimize rc=0 is-min=1 stack=2") != NULL);
  CHECK(strstr(out, "wm min(b) geom=300,300,600,400 visible=0") != NULL);
  CHECK(strstr(out, "wm unminimize is-min=0 stack=3 focused-b=1") != NULL);

  /* A move/resize clamps to the inner work area. */
  CHECK(strstr(out, "wm move-clamp rc=0") != NULL);
  CHECK(strstr(out, "wm move(a) geom=1110,470,800,600 visible=1") != NULL);
  CHECK(strstr(out, "wm resize-clamp rc=0") != NULL);
  CHECK(strstr(out, "wm resize(a) geom=10,42,1900,1028 visible=1") != NULL);

  /* Unmanage works once; a second try is NOTFOUND. */
  CHECK(strstr(out, "wm unmanage a=0 again=-4 count=2") != NULL);

  /* Tile the two remaining windows into a 2-column grid. */
  CHECK(strstr(out, "wm tile rc=0 placed=2") != NULL);
  CHECK(strstr(out, "wm tile(b) geom=10,42,950,1028 visible=1") != NULL);
  CHECK(strstr(out, "wm tile(c) geom=960,42,950,1028 visible=1") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-wm: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-wm: ok\n");
  return 0;
}
