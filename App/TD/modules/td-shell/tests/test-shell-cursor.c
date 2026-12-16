/* test-shell-cursor.c — end-to-end: the real td-shell program drives the cursor
 * state + shape->glyph theme (glyph lookup, apply-theme on shape change, rect
 * math) and the hide-on-typing auto-hide (phase M3/M7: cursor hosted in a
 * program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_cursor(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--cursor", (char *)NULL);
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
    printf("test-shell-cursor: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-cursor: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_cursor(bin, out, sizeof(out));
  printf("--- td-shell --cursor ---\n%s"
         "-------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* A fresh cursor is visible, default shape, and has no texture yet. */
  CHECK(strstr(out, "cursor fresh visible=1 shape=default texture-null=1") !=
        NULL);
  CHECK(strstr(out, "cursor rect-no-texture=-4") != NULL);

  /* Two glyphs registered; pointer lookup returns the glyph + hotspot, an
   * unregistered shape is NOTFOUND. */
  CHECK(strstr(out, "cursor theme set-pointer=0 set-text=0 count=2") != NULL);
  CHECK(strstr(out, "cursor lookup pointer rc=0 tex-nonnull=1 hx=1 hy=1") !=
        NULL);
  CHECK(strstr(out, "cursor lookup grab rc=-4") != NULL);

  /* Applying the pointer glyph sets its texture; rect = position - hotspot. */
  CHECK(strstr(out, "cursor apply pointer rc=0 tex-is-pointer=1") != NULL);
  CHECK(strstr(out, "cursor rect rc=0 pos=100,200 rect=99,199,2,2") != NULL);

  /* A shape without a glyph cannot be applied. */
  CHECK(strstr(out, "cursor apply grab rc=-4") != NULL);

  /* Shape names + validity. */
  CHECK(strstr(out, "cursor shape-name pointer=pointer valid(count)=-1") !=
        NULL);

  /* Hide-on-typing: activity shows + arms; hides after the delay; re-shows. */
  CHECK(strstr(out, "cursor hide-delay=1000") != NULL);
  CHECK(strstr(out, "cursor activity visible=1") != NULL);
  CHECK(strstr(out, "cursor tick500 visible=1") != NULL);
  CHECK(strstr(out, "cursor tick1000 hidden=1 visible=0") != NULL);
  CHECK(strstr(out, "cursor activity2 visible=1") != NULL);

  /* Disabling the delay clears any timeout hide. */
  CHECK(strstr(out, "cursor hide-off visible=1 delay=0") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-cursor: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-cursor: ok\n");
  return 0;
}
