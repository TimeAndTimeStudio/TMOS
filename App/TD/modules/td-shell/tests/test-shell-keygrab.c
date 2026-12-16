/* test-shell-keygrab.c — end-to-end: the real td-shell program drives the
 * keyboard-grab model (begin with a serial, route keys to the grab owner vs the
 * focused window, reject a stale-serial end, end + error paths)
 * (phase M3/M7: keygrab hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_keygrab(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--keygrab", (char *)NULL);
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
    printf("test-shell-keygrab: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-keygrab: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_keygrab(bin, out, sizeof(out));
  printf("--- td-shell --keygrab ---\n%s"
         "--------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* No grab yet: inactive, no owner, routing falls through to focus. */
  CHECK(strstr(out, "keygrab begin active=0 owner-null=1 serial=0") != NULL);
  CHECK(strstr(out, "keygrab route-before-focused=1") != NULL);

  /* Begin a grab owned by the menu (serial 5); routing goes to the owner. */
  CHECK(strstr(out, "keygrab begin rc=0 active=1 serial=5 owner-is-menu=1") !=
        NULL);
  CHECK(strstr(out, "keygrab route-during-owner=1") != NULL);

  /* A stale end (serial 4) is rejected and leaves the grab active. */
  CHECK(strstr(out, "keygrab end-stale rc=-1 active=1") != NULL);

  /* The matching end clears it; a second end is NOTFOUND. */
  CHECK(strstr(out, "keygrab end rc=0 active=0 owner-null=1") != NULL);
  CHECK(strstr(out, "keygrab end-again rc=-4") != NULL);

  /* Routing falls back to the focused window again. */
  CHECK(strstr(out, "keygrab route-after-focused=1") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-keygrab: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-keygrab: ok\n");
  return 0;
}
