/* test-shell-screenshot.c — end-to-end: the real td-shell program drives the
 * screenshot UI state (full vs region, drag normalisation/clamping,
 * empty-confirm rejection, cancel, and the Bangkok default filename)
 * (phase M4/M7: screenshot UI hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_shot(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--screenshot", (char *)NULL);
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
    printf("test-shell-screenshot: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-screenshot: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_shot(bin, out, sizeof(out));
  printf("--- td-shell --screenshot ---\n%s"
         "-----------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Full mode: whole-screen rect; a region-drag is ignored; confirm ends it. */
  CHECK(strstr(out, "screenshot begin full active=1 mode=0 rect=0,0,1920,1080") !=
        NULL);
  CHECK(strstr(out, "screenshot drag-in-full rect=0,0,1920,1080") != NULL);
  CHECK(strstr(out, "screenshot confirm rc=0 active=0") != NULL);

  /* Region mode: drag, reversed drag normalised, out-of-bounds clamps. */
  CHECK(strstr(out,
               "screenshot begin region active=1 mode=1 rect=0,0,1920,1080") !=
        NULL);
  CHECK(strstr(out, "screenshot drag 100,200,500,600 rect=100,200,400,400") !=
        NULL);
  CHECK(strstr(out, "screenshot drag-rev rect=100,200,400,400") != NULL);
  CHECK(strstr(out, "screenshot drag-clamp rect=0,0,1920,1080") != NULL);

  /* Empty selection cannot be confirmed; cancel still works. */
  CHECK(strstr(out, "screenshot empty confirm rc=-1 active=1") != NULL);
  CHECK(strstr(out, "screenshot cancel rc=0 active=0") != NULL);

  /* Default filename in Bangkok time (UTC+7) for the epoch. */
  CHECK(strstr(out, "screenshot name=Screenshot from 1970-01-01 07-00-00.png") !=
        NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-screenshot: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-screenshot: ok\n");
  return 0;
}