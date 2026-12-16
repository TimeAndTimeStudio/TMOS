/* test-shell-switcher.c — end-to-end: the real td-shell program drives the
 * alt-tab switcher over the WM (snapshot the MRU stack, step/wrap the
 * selection, at/selected, commit -> focus, cancel, empty-WM NOTFOUND)
 * (phase M3/M7: alt-tab switcher hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_switcher(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--switcher", (char *)NULL);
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
    printf("test-shell-switcher: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-switcher: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_switcher(bin, out, sizeof(out));
  printf("--- td-shell --switcher ---\n%s"
         "---------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Before a session: inactive, no entries, no selection. */
  CHECK(strstr(out, "switcher before active=0 count=0 selection=-1 "
                    "selected-null=1") != NULL);

  /* Begin snapshots the MRU stack [c,b,a] and starts on the previously-focused
   * window (b, index 1). */
  CHECK(strstr(out, "switcher begin rc=0 active=1 count=3 selection=1 "
                    "selected-b=1") != NULL);

  /* next steps forward, wraps at the end; prev steps back. */
  CHECK(strstr(out, "switcher next selection=2") != NULL);
  CHECK(strstr(out, "switcher next-wrap selection=0") != NULL);
  CHECK(strstr(out, "switcher prev selection=2") != NULL);

  /* Snapshot entries are in MRU order. */
  CHECK(strstr(out, "switcher at0=c 1 at1=b 1 at2=a 1") != NULL);

  /* Commit focuses the selected window (a) and ends the session. */
  CHECK(strstr(out, "switcher commit returns-a 1 active=0 count=0 "
                    "wm-focused-a=1") != NULL);

  /* A new session starts on the previously-focused window; cancel leaves focus
   * unchanged. */
  CHECK(strstr(out, "switcher begin2 active=1 selection=1") != NULL);
  CHECK(strstr(out, "switcher prev2 selection=0") != NULL);
  CHECK(strstr(out, "switcher cancel active=0 wm-focused-a=1") != NULL);

  /* An empty WM cannot begin a session. */
  CHECK(strstr(out, "switcher empty-begin rc=-4 active=0") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-switcher: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-switcher: ok\n");
  return 0;
}