/* test-shell-layout.c — end-to-end: the real td-shell program drives the
 * screen-anchored overlay geometry (top-right popup, bottom-centre OSD,
 * centred power modal, clamp + invalid cases)
 * (phase M4/M7: overlay layout hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_layout(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--layout", (char *)NULL);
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
    printf("test-shell-layout: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-layout: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_layout(bin, out, sizeof(out));
  printf("--- td-shell --layout ---\n%s"
         "-------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Control Center hangs from the top-right, below the panel (32) + margin (8);
   * an over-wide box clamps x to 0; bad width/screen are INVALID. */
  CHECK(strstr(out, "layout top-right rc=0 rect=1552,40,360,480") != NULL);
  CHECK(strstr(out, "layout top-right-clamp rc=0 rect=0,40,2000,480") != NULL);
  CHECK(strstr(out, "layout top-right-bad-w rc=-1") != NULL);
  CHECK(strstr(out, "layout top-right-bad-screen rc=-1") != NULL);

  /* OSD sits bottom-centre; an over-tall box clamps y to 0; negative margin is
   * INVALID. */
  CHECK(strstr(out, "layout bottom-center rc=0 rect=800,936,320,96") != NULL);
  CHECK(strstr(out, "layout bottom-center-clamp rc=0 rect=800,0,320,2000") !=
        NULL);
  CHECK(strstr(out, "layout bottom-center-bad-margin rc=-1") != NULL);

  /* Power modal is 380 wide, centred; height = rows*56 + 2*12. */
  CHECK(strstr(out, "layout power-modal-3 rc=0 rect=770,444,380,192") != NULL);
  CHECK(strstr(out, "layout power-modal-0 rc=0 rect=770,528,380,24") != NULL);
  CHECK(strstr(out, "layout power-modal-bad-rows rc=-1") != NULL);
  CHECK(strstr(out, "layout power-modal-bad-screen rc=-1") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-layout: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-layout: ok\n");
  return 0;
}
