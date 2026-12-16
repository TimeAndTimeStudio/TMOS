/* test-web-view.c — the viewer binary answers --version and rejects a missing
 * page without touching Wayland. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run(char *const argv[], char *out, size_t cap) {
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
    execv(argv[0], argv);
    _exit(127);
  }
  close(fds[1]);
  ssize_t n = read(fds[0], out, cap - 1);
  close(fds[0]);
  out[n > 0 ? (size_t)n : 0] = '\0';
  int status = 0;
  waitpid(pid, &status, 0);
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

int main(void) {
  const char *dir = getenv("TD_TEST_MODULE_DIR");
  CHECK(dir != NULL);
  if (dir == NULL) {
    return 1;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-web-view", dir);
  char out[4096];

  char *version[] = {bin, "--version", NULL};
  CHECK_EQ_INT(run(version, out, sizeof(out)), 0);
  CHECK(strstr(out, "td-web-view") != NULL);

  char *missing[] = {bin, "/nonexistent/page.html", NULL};
  CHECK(run(missing, out, sizeof(out)) != 0);
  CHECK(strstr(out, "cannot") != NULL || strstr(out, "td-web-view:") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-web-view: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-web-view: ok\n");
  return 0;
}
