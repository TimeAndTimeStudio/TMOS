/* test-shell-tray.c — end-to-end: the real td-shell program drives the
 * StatusNotifier tray model (register/replace, status updates + counts,
 * per-item menu with toggle ids, context menu + "Close app", activate,
 * remove + errors) (phase M7: tray model hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_tray(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--tray", (char *)NULL);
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
    printf("test-shell-tray: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-tray: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_tray(bin, out, sizeof(out));
  printf("--- td-shell --tray ---\n%s"
         "-----------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Register three items (active/passive/needs-attention); index + counts. */
  CHECK(strstr(out, "tray count=3") != NULL);
  CHECK(strstr(out, "tray item0 id=app1 icon=app1-icon title=App One "
                    "status=active") != NULL);
  CHECK(strstr(out, "tray item1 id=app2 icon=app2-icon title=App Two "
                    "status=passive") != NULL);
  CHECK(strstr(out, "tray item2 id=app3 icon=chat title=Chat "
                    "status=needs-attention") != NULL);
  CHECK(strstr(out, "tray index app1=0 app2=1 app3=2 missing=-1") != NULL);
  CHECK(strstr(out, "tray counts active=1 passive=1 needs=1") != NULL);

  /* Re-register replaces in place (same slot, same count) and keeps the menu. */
  CHECK(strstr(out, "tray dup rc=0 count=3") != NULL);
  CHECK(strstr(out, "tray item0 id=app1 icon=app1-icon title=App One v2 "
                    "status=active") != NULL);
  CHECK(strstr(out, "tray menu-app1 count=3") != NULL);
  CHECK(strstr(out, "tray menu-app1 [0] label=Open id=-1 toggle=0/-1") != NULL);
  CHECK(strstr(out, "tray menu-app1 [1] label=Mute id=42 toggle=1/0") != NULL);
  CHECK(strstr(out, "tray menu-app1 [2] separator") != NULL);

  /* Context menu = own entries + the TMOS "Close app" entry. */
  CHECK(strstr(out, "tray context rc=0") != NULL);
  CHECK(strstr(out, "tray context-app1 count=4") != NULL);
  CHECK(strstr(out, "tray context-app1 [3] label=Close app id=-1 "
                    "toggle=0/-1") != NULL);

  /* Status updates move an item between buckets; bad/missing are errors. */
  CHECK(strstr(out, "tray set-status app2=0 missing=-4 bad=-1") != NULL);
  CHECK(strstr(out, "tray counts2 active=1 passive=0 needs=2") != NULL);

  /* Left-click activates (returns the id); an out-of-range index is NULL. */
  CHECK(strstr(out, "tray activate0=app1 oob-null=1") != NULL);

  /* Remove works once; a second try is NOTFOUND; a removed item has no menu. */
  CHECK(strstr(out, "tray remove app2=0 again=-4 count=2") != NULL);
  CHECK(strstr(out, "tray item-menu-removed-null=1 add-missing=-4 "
                    "context-oob=-4") != NULL);

  /* Status names + case-insensitive parse. */
  CHECK(strstr(out, "tray status-name active=active needs=needs-attention "
                    "name-bad-null=1 parse-needs=0/2 parse-bad=-1") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-tray: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-tray: ok\n");
  return 0;
}
