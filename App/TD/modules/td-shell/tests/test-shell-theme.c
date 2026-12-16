/* test-shell-theme.c — end-to-end: the real td-shell program prints the default
 * "apps" theme (flat, no shadows, animations off) and resolved control colours
 * (phase M4/M7: theme model hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_theme(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--theme", (char *)NULL);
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
    printf("test-shell-theme: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-theme: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_theme(bin, out, sizeof(out));
  printf("--- td-shell --theme ---\n%s"
         "------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Flat "apps" theme: radius 0, 1px border, no shadows, animations off. */
  CHECK(strstr(out, "theme flat=1 radius=0 border=1 shadows=0 animations=0") !=
        NULL);

  /* Canonical token colours (0xRRGGBBAA). */
  CHECK(strstr(out, "theme token panel=101010ff") != NULL);
  CHECK(strstr(out, "theme token menu=171717ff") != NULL);
  CHECK(strstr(out, "theme token accent=ff8a1eff") != NULL);
  CHECK(strstr(out, "theme token text=f1f1f4ff") != NULL);
  CHECK(strstr(out, "theme token muted=9c9ca6ff") != NULL);
  CHECK(strstr(out, "theme token error=ff8b72ff") != NULL);
  CHECK(strstr(out, "theme token on-accent=000000ff") != NULL);

  /* Resolved controls: normal button uses the menu surface + text; the
   * selected/power-row controls use the accent + on-accent. */
  CHECK(strstr(out, "theme control button normal fill=171717ff border=2c2c32ff "
                    "text=f1f1f4ff") != NULL);
  CHECK(strstr(out, "theme control button hover fill=26262cff border=2c2c32ff "
                    "text=f1f1f4ff") != NULL);
  CHECK(strstr(out, "theme control button selected fill=ff8a1eff "
                    "border=ff8a1eff text=000000ff") != NULL);
  CHECK(strstr(out, "theme control toggle selected fill=ff8a1eff") != NULL);
  CHECK(strstr(out, "theme control power-row normal fill=ff8a1eff border=ff8a1eff "
                    "text=000000ff") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-theme: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-theme: ok\n");
  return 0;
}