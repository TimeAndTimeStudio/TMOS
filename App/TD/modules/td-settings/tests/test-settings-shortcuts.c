/* test-settings-shortcuts.c — end-to-end: the real td-settings program applies
 * `shortcut-<action>` config overrides and drives the libtd-widget keymap.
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
    printf("test-settings-shortcuts: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-settings", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-settings-shortcuts: SKIP (%s not built)\n", bin);
    return 0;
  }

  char path[] = "/tmp/td-settings-keys-XXXXXX";
  int fd = mkstemp(path);
  CHECK(fd >= 0);
  close(fd);

  char out[8192];
  char *args[] = {bin, "--shortcuts", "--config", path, NULL};

  /* Defaults: all six built-in chords, and the text builds a 6-entry keymap. */
  CHECK_EQ_INT(write_file(path, "# empty\n"), 0);
  CHECK_EQ_INT(run(bin, args, out, sizeof(out)), 0);
  printf("--- td-settings --shortcuts (default) ---\n%s"
         "----------------------------------------\n",
         out);
  CHECK(strstr(out, "td-settings: shortcuts") != NULL);
  CHECK(strstr(out, "shortcut-control-center = Super+A") != NULL);
  CHECK(strstr(out, "shortcut-launch-tmc = Super+C") != NULL);
  CHECK(strstr(out, "shortcut-lock = Super+L") != NULL);
  CHECK(strstr(out, "shortcut-screenshot = Print") != NULL);
  CHECK(strstr(out, "shortcut-workspace-prev = Super+PgUp") != NULL);
  CHECK(strstr(out, "shortcut-workspace-next = Super+PgDn") != NULL);
  CHECK(strstr(out, "keymap-valid = true") != NULL);
  CHECK(strstr(out, "keymap-count = 6") != NULL);

  /* An override, and a remap to a different valid key. */
  CHECK_EQ_INT(write_file(path, "shortcut-lock = Super+Q\n"
                                "shortcut-screenshot = Super+S\n"),
               0);
  CHECK_EQ_INT(run(bin, args, out, sizeof(out)), 0);
  CHECK(strstr(out, "shortcut-lock = Super+Q") != NULL);
  CHECK(strstr(out, "shortcut-screenshot = Super+S") != NULL);
  CHECK(strstr(out, "shortcut-control-center = Super+A") != NULL);
  CHECK(strstr(out, "keymap-valid = true") != NULL);

  /* An unparsable chord makes the keymap parse fail (non-zero exit). */
  CHECK_EQ_INT(write_file(path, "shortcut-lock = Foo+Bar\n"), 0);
  CHECK(run(bin, args, out, sizeof(out)) != 0);
  CHECK(strstr(out, "keymap-valid = false") != NULL);

  unlink(path);

  if (g_failures != 0) {
    fprintf(stderr, "test-settings-shortcuts: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-settings-shortcuts: ok\n");
  return 0;
}
