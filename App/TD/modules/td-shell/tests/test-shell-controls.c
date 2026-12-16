/* test-shell-controls.c — end-to-end: the real td-shell program drives the
 * button/toggle/slider/list widget models (hover/press/release/disable, click,
 * value clamp + value_at, list rows + clipped row rects) (phase M4/M7: control
 * widgets hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_controls(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--controls", (char *)NULL);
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
    printf("test-shell-controls: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-controls: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_controls(bin, out, sizeof(out));
  printf("--- td-shell --controls ---\n%s"
         "---------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Button: normal(0) → hover(1) → press(2) → release activates → disabled(3). */
  CHECK(strstr(out, "controls button normal state=0 enabled=1") != NULL);
  CHECK(strstr(out, "controls button hover state=1") != NULL);
  CHECK(strstr(out, "controls button press state=2") != NULL);
  CHECK(strstr(out, "controls button release inside activated=1 state=1") !=
        NULL);
  CHECK(strstr(out, "controls button release outside activated=0 state=0") !=
        NULL);
  CHECK(strstr(out, "controls button disabled state=3 enabled=0") != NULL);

  /* Toggle: half-open hit-testing, click flips, click outside is a no-op. */
  CHECK(strstr(out, "controls toggle on=0 hit-inside=1 hit-edge=0") != NULL);
  CHECK(strstr(out, "controls toggle click1 on=1") != NULL);
  CHECK(strstr(out, "controls toggle click2 on=0") != NULL);
  CHECK(strstr(out, "controls toggle click-outside on=0") != NULL);

  /* Slider: clamp, value_at mapping, x→value, thumb travel. */
  CHECK(strstr(out, "controls slider clamp200 -> 100") != NULL);
  CHECK(strstr(out, "controls slider value=40") != NULL);
  CHECK(strstr(out, "controls slider value_at 0/100/200 -> 0/50/100") != NULL);
  CHECK(strstr(out, "controls slider set_from_x 150 -> 75") != NULL);
  CHECK(strstr(out, "controls slider thumb x=141 w=12") != NULL);
  CHECK(strstr(out, "controls slider hit 10,10 -> 1") != NULL);

  /* List: visible rows and clipped row rects. */
  CHECK(strstr(out, "controls list rows=10 row_h=30 visible=3") != NULL);
  CHECK(strstr(out, "controls list row0 x=0 y=0 w=300 h=30") != NULL);
  CHECK(strstr(out, "controls list row3 x=0 y=90 w=300 h=10") != NULL);
  CHECK(strstr(out, "controls list row4 -> -4") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-controls: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-controls: ok\n");
  return 0;
}
