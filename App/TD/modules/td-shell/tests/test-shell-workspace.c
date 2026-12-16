/* test-shell-workspace.c — end-to-end: the real td-shell program drives the
 * workspace-set model over a scene (assign nodes, switch active workspace,
 * observe node visibility + per-workspace counts, re-assign, unassign + error
 * paths) (phase M3/M7: workspace set hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_workspace(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--workspace", (char *)NULL);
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
    printf("test-shell-workspace: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-workspace: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_workspace(bin, out, sizeof(out));
  printf("--- td-shell --workspace ---\n%s"
         "----------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Two-workspace set, first active. */
  CHECK(strstr(out, "workspace count=2 active=0") != NULL);

  /* Nodes assigned: a,b in workspace 0 (active → visible), c in workspace 1
   * (inactive → hidden). */
  CHECK(strstr(out, "workspace ws0=2 ws1=1") != NULL);
  CHECK(strstr(out, "workspace of a=0 b=0 c=1") != NULL);
  CHECK(strstr(out, "workspace a(before) visible=1") != NULL);
  CHECK(strstr(out, "workspace c(before) visible=0") != NULL);

  /* Switching to workspace 1 flips visibility. */
  CHECK(strstr(out, "workspace switch1 active=1") != NULL);
  CHECK(strstr(out, "workspace a(after) visible=0") != NULL);
  CHECK(strstr(out, "workspace c(after) visible=1") != NULL);

  /* Re-assigning a moves it to workspace 1. */
  CHECK(strstr(out, "workspace ws0=1 ws1=2") != NULL);
  CHECK(strstr(out, "workspace of a=1") != NULL);

  /* Unassign works once; a second try is NOTFOUND. */
  CHECK(strstr(out, "workspace unassign a=0") != NULL);
  CHECK(strstr(out, "workspace unassign a-again=-4") != NULL);

  /* Switching to the active workspace is a no-op; a bad index is invalid. */
  CHECK(strstr(out, "workspace switch1-again=0") != NULL);
  CHECK(strstr(out, "workspace switch9=-1") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-workspace: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-workspace: ok\n");
  return 0;
}
