/* test-shell-state.c — end-to-end: the real td-shell program drives the shell
 * chrome/Overview model (Super toggle, top-bar visibility, backdrop blur) and
 * prints the state after each step (phase M4/M7: shell chrome model hosted in a
 * program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_state(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--shell-state", (char *)NULL);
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
    printf("test-shell-state: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-state: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[4096];
  int st = run_state(bin, out, sizeof(out));
  printf("--- td-shell --shell-state ---\n%s"
         "------------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Closed: no top bar, no blur, no thumbnails. */
  CHECK(strstr(out, "shell initial overview=0 topbar=0 blur=0 thumbs=0") != NULL);
  /* Super opened Overview: top bar + 60px blur. */
  CHECK(strstr(out, "shell open    overview=1 topbar=1 blur=60 thumbs=0") != NULL);
  /* Super again closed it. */
  CHECK(strstr(out, "shell closed  overview=0 topbar=0 blur=0 thumbs=0") != NULL);
  /* Explicit set(1) reopens. */
  CHECK(strstr(out, "shell set     overview=1 topbar=1 blur=60 thumbs=0") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-state: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-state: ok\n");
  return 0;
}