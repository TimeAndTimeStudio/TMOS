/* test-settings-list.c — end-to-end: the real td-settings program builds the
 * visible Settings panel registry (plan 4.6.6) from config overrides.  Proves
 * the program — not just the library harness — drives the M5 panel path.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

/* Run `<bin> --list --config <path>`, capturing stdout+stderr.  Returns the
 * exit status; writes the combined output into `out`. */
static int run_list(const char *bin, const char *path, char *out, size_t cap) {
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
    execl(bin, "td-settings", "--list", "--config", path, (char *)NULL);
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
    printf("test-settings-list: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-settings", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-settings-list: SKIP (%s not built)\n", bin);
    return 0;
  }

  /* Default registry: only Wi-Fi/Network and Mouse are visible. */
  char path[] = "/tmp/td-settings-XXXXXX";
  int fd = mkstemp(path);
  CHECK(fd >= 0);
  const char *body = "# fixture (empty)\n";
  CHECK(write(fd, body, strlen(body)) == (ssize_t)strlen(body));
  close(fd);

  char out[8192];
  CHECK_EQ_INT(run_list(bin, path, out, sizeof(out)), 0);
  printf("--- td-settings --list (default) ---\n%s"
         "------------------------------------\n",
         out);
  CHECK(strstr(out, "td-settings: panels") != NULL);
  CHECK(strstr(out, "panel = wifi-network") != NULL);
  CHECK(strstr(out, "panel = mouse") != NULL);
  CHECK(strstr(out, "panel = sound") == NULL);
  CHECK(strstr(out, "panel = applications") == NULL);
  unlink(path);

  /* Overrides: show Sound, hide Mouse. */
  char path2[] = "/tmp/td-settings-ovr-XXXXXX";
  int fd2 = mkstemp(path2);
  CHECK(fd2 >= 0);
  const char *ovr = "panel-sound = true\npanel-mouse = false\n";
  CHECK(write(fd2, ovr, strlen(ovr)) == (ssize_t)strlen(ovr));
  close(fd2);
  CHECK_EQ_INT(run_list(bin, path2, out, sizeof(out)), 0);
  CHECK(strstr(out, "panel = wifi-network") != NULL);
  CHECK(strstr(out, "panel = sound") != NULL);
  CHECK(strstr(out, "panel = mouse") == NULL);
  unlink(path2);

  /* A missing config: the built-in defaults. */
  CHECK_EQ_INT(run_list(bin, "/nonexistent/td-settings.conf", out,
                        sizeof(out)),
               0);
  CHECK(strstr(out, "panel = wifi-network") != NULL);
  CHECK(strstr(out, "panel = mouse") != NULL);
  CHECK(strstr(out, "panel = sound") == NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-settings-list: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-settings-list: ok\n");
  return 0;
}
