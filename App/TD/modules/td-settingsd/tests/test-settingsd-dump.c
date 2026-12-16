/* test-settingsd-dump.c — end-to-end: the real td-settingsd program loads a
 * config file, applies schema defaults, validates, and prints the resolved
 * policy.  Proves the daemon — not just the library harness — drives the M5
 * config path.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

/* Run `<bin> --dump --config <path>`, capturing stdout+stderr.  Returns the exit
 * status; writes the combined output into `out`. */
static int run_dump(const char *bin, const char *path, char *out, size_t cap) {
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
    execl(bin, "td-settingsd", "--dump", "--config", path, (char *)NULL);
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
    printf("test-settingsd-dump: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-settingsd", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-settingsd-dump: SKIP (%s not built)\n", bin);
    return 0;
  }

  /* A config with two overrides; the rest come from the schema defaults. */
  char path[] = "/tmp/td-settingsd-XXXXXX";
  int fd = mkstemp(path);
  CHECK(fd >= 0);
  const char *body = "# fixture\nkeyboard-layout = th\nidle-dim = 60\n";
  CHECK(write(fd, body, strlen(body)) == (ssize_t)strlen(body));
  close(fd);

  char out[8192];
  CHECK_EQ_INT(run_dump(bin, path, out, sizeof(out)), 0);
  printf("--- td-settingsd --dump ---\n%s---------------------------\n", out);
  CHECK(strstr(out, "td-settingsd: dump") != NULL);
  CHECK(strstr(out, "keyboard-layout = th") != NULL);
  CHECK(strstr(out, "idle-dim = 60") != NULL);
  CHECK(strstr(out, "idle-blank = 600") != NULL);   /* default */
  CHECK(strstr(out, "idle-lock = 0") != NULL);      /* default */
  CHECK(strstr(out, "idle-suspend = 0") != NULL);   /* default */
  CHECK(strstr(out, "idle-lock-on-blank = false") != NULL);
  CHECK(strstr(out, "defaults-applied = 4") != NULL); /* 6 fields - 2 set */
  unlink(path);

  /* An empty (missing) config: everything defaults, layout en. */
  CHECK_EQ_INT(run_dump(bin, "/nonexistent/td-settingsd.conf", out,
                        sizeof(out)),
               0);
  CHECK(strstr(out, "keyboard-layout = en") != NULL);
  CHECK(strstr(out, "idle-dim = 300") != NULL);
  CHECK(strstr(out, "idle-blank = 600") != NULL);
  CHECK(strstr(out, "defaults-applied = 6") != NULL);

  /* A wrong-typed value is rejected with a non-zero exit. */
  char path2[] = "/tmp/td-settingsd-bad-XXXXXX";
  int fd2 = mkstemp(path2);
  CHECK(fd2 >= 0);
  const char *bad = "idle-dim = soon\n";
  CHECK(write(fd2, bad, strlen(bad)) == (ssize_t)strlen(bad));
  close(fd2);
  CHECK(run_dump(bin, path2, out, sizeof(out)) != 0);
  CHECK(strstr(out, "invalid value for idle-dim") != NULL);
  unlink(path2);

  if (g_failures != 0) {
    fprintf(stderr, "test-settingsd-dump: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-settingsd-dump: ok\n");
  return 0;
}
