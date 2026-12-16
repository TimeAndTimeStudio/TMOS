/* test-shell-osd.c — end-to-end: the real td-shell program drives the
 * volume/brightness OSD model (defaults, show, step clamping, auto-hide tick,
 * immediate hide, per-kind levels, delay=0, kind names)
 * (phase M4/M7: OSD hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_osd(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--osd", (char *)NULL);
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
    printf("test-shell-osd: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-osd: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_osd(bin, out, sizeof(out));
  printf("--- td-shell --osd ---\n%s"
         "----------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Defaults: hidden, volume 50 / brightness 70, 2s delay. */
  CHECK(strstr(out, "osd before visible=0 kind=volume level=50 vol=50 bright=70 "
                    "delay=2000000000 name-volume=volume") != NULL);

  /* Show brightness at 80. */
  CHECK(strstr(out, "osd show-brightness rc=0 visible=1 kind=brightness "
                    "level=80") != NULL);

  /* Auto-hide fires at the 2s mark (shown at 1000ns): visible just before,
   * hidden at the deadline. */
  CHECK(strstr(out, "osd tick-before visible=1") != NULL);
  CHECK(strstr(out, "osd tick-after visible=0") != NULL);

  /* Steps clamp at 0 and 100 and re-show the OSD. */
  CHECK(strstr(out, "osd step+10 level=60 visible=1") != NULL);
  CHECK(strstr(out, "osd step-clamp-low level=0") != NULL);
  CHECK(strstr(out, "osd step-clamp-high level=100") != NULL);

  /* Hide immediately; per-kind levels survive. */
  CHECK(strstr(out, "osd hide rc=0 visible=0") != NULL);
  CHECK(strstr(out, "osd levels vol=100 bright=80") != NULL);

  /* A zero delay hides on the next tick. */
  CHECK(strstr(out, "osd delay0-tick visible=0") != NULL);

  /* Kind names + invalid-kind level. */
  CHECK(strstr(out, "osd kind-name brightness=brightness bad-null=1") != NULL);
  CHECK(strstr(out, "osd level-of-bad=-1") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-osd: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-osd: ok\n");
  return 0;
}