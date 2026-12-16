/* test-lock-dump.c — end-to-end: the real td-lock program builds the lock/login
 * layout and walks the lock state (phase M6). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

/* Run `<bin> <args...>`, capturing stdout+stderr.  Returns the exit status and
 * writes the combined output into `out`. */
static int run(const char *bin, char *const argv[], char *out, size_t cap) {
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
    execv(bin, argv);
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
    printf("test-lock-dump: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-lock", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-lock-dump: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];

  /* Default 1920x1080. */
  char *args1[] = {(char *)"td-lock", (char *)"--dump", NULL};
  CHECK_EQ_INT(run(bin, args1, out, sizeof(out)), 0);
  printf("--- td-lock --dump ---\n%s----------------------\n", out);
  CHECK(strstr(out, "td-lock: layout 1920x1080") != NULL);
  CHECK(strstr(out, "entry 740,524 440x82") != NULL);
  CHECK(strstr(out, "button 740,618 440x50") != NULL);
  CHECK(strstr(out, "user-row 740,412 440x100") != NULL);
  CHECK(strstr(out, "chip 740,412 110x100") != NULL);
  CHECK(strstr(out, "glyph-advance 50") != NULL);
  CHECK(strstr(out, "state locked") != NULL);
  CHECK(strstr(out, "entered 3") != NULL);
  CHECK(strstr(out, "auth wrong=fail attempts=1") != NULL);
  CHECK(strstr(out, "auth right=ok attempts=0") != NULL);
  CHECK(strstr(out, "state unlocked") != NULL);

  /* A custom size: 800x600 re-centres. */
  char *args2[] = {(char *)"td-lock",     (char *)"--dump", (char *)"--width",
                   (char *)"800",         (char *)"--height", (char *)"600",
                   NULL};
  CHECK_EQ_INT(run(bin, args2, out, sizeof(out)), 0);
  CHECK(strstr(out, "td-lock: layout 800x600") != NULL);
  CHECK(strstr(out, "entry 180,284 440x82") != NULL);
  CHECK(strstr(out, "button 180,378 440x50") != NULL);
  CHECK(strstr(out, "user-row 180,172 440x100") != NULL);

  /* A zero size is rejected (non-zero exit). */
  char *args3[] = {(char *)"td-lock", (char *)"--dump", (char *)"--width",
                   (char *)"0", NULL};
  CHECK(run(bin, args3, out, sizeof(out)) != 0);

  /* --version. */
  char *args4[] = {(char *)"td-lock", (char *)"--version", NULL};
  CHECK_EQ_INT(run(bin, args4, out, sizeof(out)), 0);
  CHECK(strstr(out, "td-lock") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-lock-dump: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-lock-dump: ok\n");
  return 0;
}
