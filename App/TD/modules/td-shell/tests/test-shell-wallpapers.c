/* test-shell-wallpapers.c — end-to-end: the real td-shell program builds the
 * wallpaper registry from an embedded JSON config, prints entries, picks and
 * assigns per monitor, and enforces the animated decode limit (phase
 * M4/M7: wallpaper model hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_wall(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--wallpapers", (char *)NULL);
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
    printf("test-shell-wallpapers: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-wallpapers: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_wall(bin, out, sizeof(out));
  printf("--- td-shell --wallpapers ---\n%s"
         "-----------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Parsed registry: three entries with the right mode/scheme/kind/size. */
  CHECK(strstr(out, "wp count=3") != NULL);
  CHECK(strstr(out, "wp 0 name=stills path=/w/stills.png mode=desktop "
                    "scheme=dark kind=still 1920x1080") != NULL);
  CHECK(strstr(out, "wp 1 name=lock-anim path=/w/lock.webm mode=lock "
                    "scheme=dark kind=animated 1280x720") != NULL);
  CHECK(strstr(out, "wp 2 name=desk-light path=/w/dark.png mode=desktop "
                    "scheme=light kind=still 2560x1440") != NULL);

  /* Pick by (mode, scheme) and per-monitor override. */
  CHECK(strstr(out, "wp pick desktop/dark -> 0") != NULL);
  CHECK(strstr(out, "wp assign monitor 0 -> index 2 rc=0") != NULL);
  CHECK(strstr(out, "wp for-monitor 0 desktop/dark -> 2") != NULL);
  CHECK(strstr(out, "wp for-monitor 1 desktop/dark -> 0") != NULL);

  /* Animated decode limit: 1280x720 ok, 1920x1080 rejected, 1280x721 too tall;
   * stills unrestricted. */
  CHECK(strstr(out, "wp add animated 1920x1080 rc=-1") != NULL);
  CHECK(strstr(out, "wp limit animated 1280x720 -> 1") != NULL);
  CHECK(strstr(out, "wp limit animated 1280x721 -> 0") != NULL);
  CHECK(strstr(out, "wp limit still 3840x2160 -> 1") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-wallpapers: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-wallpapers: ok\n");
  return 0;
}