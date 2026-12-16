/* test-shell-transition.c — end-to-end: the real td-shell program runs the
 * workspace-switch animation clock (slide-left + fade) and samples progress,
 * slide offsets and fade alphas at fixed times (phase M3/M7: transition model
 * hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_trans(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--transition", (char *)NULL);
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
    printf("test-shell-transition: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-transition: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_trans(bin, out, sizeof(out));
  printf("--- td-shell --transition ---\n%s"
         "-----------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Slide-left (kind 2) runs on a 200 ms clock. */
  CHECK(strstr(out, "transition start kind=2 dur=200000000 active=1") != NULL);
  CHECK(strstr(out, "t=0 kind=2 anim=1 permille=0 x_out=0 x_in=1920 "
                    "a_out=255 a_in=0") != NULL);
  CHECK(strstr(out, "t=50000000 kind=2 anim=1 permille=250 x_out=-480 "
                    "x_in=1440 a_out=191 a_in=63") != NULL);
  CHECK(strstr(out, "t=100000000 kind=2 anim=1 permille=500 x_out=-960 "
                    "x_in=960 a_out=127 a_in=127") != NULL);
  CHECK(strstr(out, "t=200000000 kind=2 anim=0 permille=1000 x_out=-1920 "
                    "x_in=0 a_out=0 a_in=255") != NULL);
  CHECK(strstr(out, "transition after-finish kind=0 active=0") != NULL);

  /* Fade (kind 1): the alphas cross over, no slide. */
  CHECK(strstr(out, "t=1100000000 kind=1 anim=1 permille=500 x_out=0 x_in=0 "
                    "a_out=127 a_in=127") != NULL);
  CHECK(strstr(out, "t=1200000000 kind=1 anim=0 permille=1000 x_out=0 x_in=0 "
                    "a_out=0 a_in=255") != NULL);

  /* Stop clears the animation. */
  CHECK(strstr(out, "transition before-stop kind=3 active=1") != NULL);
  CHECK(strstr(out, "transition after-stop kind=0 active=0") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-transition: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-transition: ok\n");
  return 0;
}