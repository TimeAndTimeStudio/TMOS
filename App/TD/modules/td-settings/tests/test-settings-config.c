/* test-settings-config.c — end-to-end: the real td-settings program reads and
 * writes the config store (`--get`/`--set`).  Proves the Settings backend
 * persists values through the program, not just the library harness.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

/* Run `<bin>` with a NULL-terminated argv tail, capturing stdout+stderr.
 * Returns the exit status; writes the combined output into `out`. */
static int run(const char *bin, char *const *args, char *out, size_t cap) {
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
    execv(bin, args);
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
    printf("test-settings-config: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-settings", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-settings-config: SKIP (%s not built)\n", bin);
    return 0;
  }

  char path[] = "/tmp/td-settings-cfg-XXXXXX";
  int fd = mkstemp(path);
  CHECK(fd >= 0);
  close(fd);

  char out[4096];

  /* A key that is not set -> non-zero exit. */
  char *get_missing[] = {bin, "--get", "theme", "--config", path, NULL};
  CHECK(run(bin, get_missing, out, sizeof(out)) != 0);
  CHECK(strstr(out, "no value for theme") != NULL);

  /* set then get round-trips through the file. */
  char *set_theme[] = {bin, "--set", "theme", "apps", "--config", path, NULL};
  CHECK_EQ_INT(run(bin, set_theme, out, sizeof(out)), 0);
  CHECK(strstr(out, "theme = apps") != NULL);

  char *get_theme[] = {bin, "--get", "theme", "--config", path, NULL};
  CHECK_EQ_INT(run(bin, get_theme, out, sizeof(out)), 0);
  CHECK(strstr(out, "theme = apps") != NULL);

  /* Overwrite an existing key. */
  char *set_theme2[] = {bin, "--set", "theme", "classic", "--config", path,
                        NULL};
  CHECK_EQ_INT(run(bin, set_theme2, out, sizeof(out)), 0);
  CHECK_EQ_INT(run(bin, get_theme, out, sizeof(out)), 0);
  CHECK(strstr(out, "theme = classic") != NULL);

  /* A second key is preserved alongside the first. */
  char *set_dark[] = {bin, "--set", "animations", "false", "--config", path,
                      NULL};
  CHECK_EQ_INT(run(bin, set_dark, out, sizeof(out)), 0);

  /* The file really contains the serialized keys. */
  FILE *f = fopen(path, "r");
  CHECK(f != NULL);
  if (f != NULL) {
    char body[2048];
    size_t n = fread(body, 1, sizeof(body) - 1, f);
    body[n] = '\0';
    fclose(f);
    CHECK(strstr(body, "theme = classic") != NULL);
    CHECK(strstr(body, "animations = false") != NULL);
  }

  /* --set without --config is an error. */
  char *set_nopath[] = {bin, "--set", "theme", "apps", NULL};
  CHECK(run(bin, set_nopath, out, sizeof(out)) != 0);
  CHECK(strstr(out, "--set needs --config") != NULL);

  unlink(path);

  if (g_failures != 0) {
    fprintf(stderr, "test-settings-config: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-settings-config: ok\n");
  return 0;
}
