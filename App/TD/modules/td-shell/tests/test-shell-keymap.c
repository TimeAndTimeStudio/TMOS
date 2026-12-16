/* test-shell-keymap.c — end-to-end: the real td-shell program prints the default
 * shell key bindings, shows an unbound chord returns none, parses a custom
 * `chord = action` config, and rejects a malformed line
 * (phase M4/M5/M7: keymap hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_keymap(const char *bin, char *out, size_t cap) {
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
    execl(bin, "td-shell", "--keymap", (char *)NULL);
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
    printf("test-shell-keymap: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-keymap: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_keymap(bin, out, sizeof(out));
  printf("--- td-shell --keymap ---\n%s"
         "-------------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Default map: six bindings, each mapped to its action. */
  CHECK(strstr(out, "keymap default count=6") != NULL);
  CHECK(strstr(out, "keymap default super+a -> control-center") != NULL);
  CHECK(strstr(out, "keymap default super+c -> launch-tmc") != NULL);
  CHECK(strstr(out, "keymap default super+l -> lock") != NULL);
  CHECK(strstr(out, "keymap default print -> screenshot") != NULL);
  CHECK(strstr(out, "keymap default super+pgup -> workspace-prev") != NULL);
  CHECK(strstr(out, "keymap default super+pgdn -> workspace-next") != NULL);

  /* An unbound chord looks up to none. */
  CHECK(strstr(out, "keymap default super+b -> none") != NULL);

  /* Custom config replaces the map: three bindings, Super+C now unbound. */
  CHECK(strstr(out, "keymap custom count=3") != NULL);
  CHECK(strstr(out, "keymap custom super+a -> control-center") != NULL);
  CHECK(strstr(out, "keymap custom ctrl+alt+t -> launch-tmc") != NULL);
  CHECK(strstr(out, "keymap custom print -> screenshot") != NULL);
  CHECK(strstr(out, "keymap custom super+c -> none") != NULL);

  /* A malformed line (no '=') is rejected. */
  CHECK(strstr(out, "keymap bad rc=-1") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-keymap: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-keymap: ok\n");
  return 0;
}