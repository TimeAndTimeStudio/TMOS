/* test-shell-grab.c — end-to-end: the real td-shell program drives the
 * interactive pointer grab (move vs resize from the press point, clamped through
 * the WM, end, motion-after-end, unmanaged/bad-kind errors)
 * (phase M3/M7: pointer grab hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_grab(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--grab", (char *)NULL);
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
    printf("test-shell-grab: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-grab: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_grab(bin, out, sizeof(out));
  printf("--- td-shell --grab ---\n%s"
         "-----------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* No grab before begin. */
  CHECK(strstr(out, "grab before active=0 kind=0 node-null=1") != NULL);

  /* Move grab: motion is relative to the press point and accumulates from the
   * original geometry (not the last frame). */
  CHECK(strstr(out, "grab begin-move rc=0 active=1 kind=1 node-w=1") != NULL);
  CHECK(strstr(out, "grab motion1 rc=0") != NULL);
  CHECK(strstr(out, "grab motion1 geom=200,150,800,600") != NULL);
  CHECK(strstr(out, "grab motion2 rc=0") != NULL);
  CHECK(strstr(out, "grab motion2 geom=300,250,800,600") != NULL);

  /* End clears the grab; motion afterwards is invalid. */
  CHECK(strstr(out, "grab end rc=0 active=0 node-null=1") != NULL);
  CHECK(strstr(out, "grab motion-after-end rc=-1") != NULL);

  /* Resize grab grows the window, clamped to the work area. */
  CHECK(strstr(out, "grab begin-resize rc=0 active=1 kind=2") != NULL);
  CHECK(strstr(out, "grab resize-motion rc=0") != NULL);
  CHECK(strstr(out, "grab resize geom=300,250,1000,700") != NULL);

  /* Errors: an unmanaged node is NOTFOUND; an invalid kind is INVALID. */
  CHECK(strstr(out, "grab unmanaged-begin rc=-4") != NULL);
  CHECK(strstr(out, "grab bad-kind rc=-1") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-grab: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-grab: ok\n");
  return 0;
}