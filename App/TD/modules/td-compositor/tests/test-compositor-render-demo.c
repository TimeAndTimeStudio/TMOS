/* test-compositor-render-demo.c — end-to-end: the real td-compositor program
 * composes a desktop frame with the libtd-widget stack.
 *
 * Runs the built `td-compositor --render-demo` binary, which builds a small
 * scene (two decorated windows, a top panel, a cursor, an alt-tab switcher) and
 * composites it on a headless Vulkan device, self-checking a few pixels.  The
 * test asserts the program exits 0 and prints `render-demo: OK`; on a machine
 * with no Vulkan ICD the program prints `skipped` and exits 0, and the test
 * treats that as a skip.  This proves the program — not the library harness —
 * drives the widget renderer end to end.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-compositor-render-demo: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-compositor", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-compositor-render-demo: SKIP (%s not built)\n", bin);
    return 0;
  }

  int fds[2];
  CHECK_EQ_INT(pipe(fds), 0);
  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    close(fds[0]);
    dup2(fds[1], STDOUT_FILENO);
    dup2(fds[1], STDERR_FILENO);
    close(fds[1]);
    execl(bin, "td-compositor", "--render-demo", (char *)NULL);
    _exit(127);
  }
  close(fds[1]);

  char out[8192];
  size_t used = 0;
  for (;;) {
    if (used >= sizeof(out) - 1) {
      break;
    }
    ssize_t r = read(fds[0], out + used, sizeof(out) - 1 - used);
    if (r <= 0) {
      break;
    }
    used += (size_t)r;
  }
  out[used] = '\0';
  close(fds[0]);

  int status = 0;
  CHECK(waitpid(pid, &status, 0) == pid);
  printf("%s", out);

  CHECK(WIFEXITED(status));
  if (strstr(out, "skipped") != NULL) {
    printf("test-compositor-render-demo: skipped (no Vulkan ICD)\n");
    return 0;
  }
  CHECK_EQ_INT(WEXITSTATUS(status), 0);
  CHECK(strstr(out, "render-demo: OK") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-compositor-render-demo: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-compositor-render-demo: ok\n");
  return 0;
}