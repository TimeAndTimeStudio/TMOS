/* test-shell-config.c — end-to-end: the real td-shell program loads the config
 * store and resolves the feature toggles + shortcut keymap (the last M5 task:
 * "adjust td-shell to read from the config store instead of constants").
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
    execl(bin, "td-shell", "--dump", "--config", path, (char *)NULL);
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

static int write_file(const char *path, const char *body) {
  FILE *f = fopen(path, "w");
  if (f == NULL) {
    return -1;
  }
  size_t n = strlen(body);
  int ok = fwrite(body, 1, n, f) == n;
  fclose(f);
  return ok ? 0 : -1;
}

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-shell-config: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-config: SKIP (%s not built)\n", bin);
    return 0;
  }

  char path[] = "/tmp/td-shell-cfg-XXXXXX";
  int fd = mkstemp(path);
  CHECK(fd >= 0);
  close(fd);

  char out[8192];

  /* Defaults. */
  CHECK_EQ_INT(write_file(path, "# empty\n"), 0);
  CHECK_EQ_INT(run_dump(bin, path, out, sizeof(out)), 0);
  printf("--- td-shell --dump (default) ---\n%s"
         "---------------------------------\n",
         out);
  CHECK(strstr(out, "td-shell: config") != NULL);
  CHECK(strstr(out, "feature animations = false") != NULL);
  CHECK(strstr(out, "feature overview-blur = true") != NULL);
  CHECK(strstr(out, "feature topbar-hidden = true") != NULL);
  CHECK(strstr(out, "feature notifications = false") != NULL);
  CHECK(strstr(out, "shortcut-control-center = Super+A") != NULL);
  CHECK(strstr(out, "shortcut-lock = Super+L") != NULL);
  CHECK(strstr(out, "keymap-valid = true") != NULL);
  CHECK(strstr(out, "keymap-count = 6") != NULL);

  /* Overrides flow through: a feature toggle and a remapped shortcut. */
  CHECK_EQ_INT(write_file(path, "animations = true\n"
                                "notifications = true\n"
                                "shortcut-lock = Super+Q\n"),
               0);
  CHECK_EQ_INT(run_dump(bin, path, out, sizeof(out)), 0);
  CHECK(strstr(out, "feature animations = true") != NULL);
  CHECK(strstr(out, "feature notifications = true") != NULL);
  CHECK(strstr(out, "shortcut-lock = Super+Q") != NULL);
  CHECK(strstr(out, "keymap-valid = true") != NULL);

  /* A missing config: all defaults. */
  CHECK_EQ_INT(run_dump(bin, "/nonexistent/td-shell.conf", out, sizeof(out)),
               0);
  CHECK(strstr(out, "feature animations = false") != NULL);
  CHECK(strstr(out, "shortcut-lock = Super+L") != NULL);

  /* A bad shortcut chord makes the shell keymap invalid (non-zero exit). */
  CHECK_EQ_INT(write_file(path, "shortcut-lock = Foo+Bar\n"), 0);
  CHECK(run_dump(bin, path, out, sizeof(out)) != 0);
  CHECK(strstr(out, "keymap-valid = false") != NULL);

  unlink(path);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-config: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-config: ok\n");
  return 0;
}
