/* test-greeter-dump.c — end-to-end: the real td-greeter program builds the
 * login user list and prints the rows + selection (phase M6). */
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
    printf("test-greeter-dump: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-greeter", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-greeter-dump: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];

  /* Empty list. */
  char *args1[] = {(char *)"td-greeter", (char *)"--dump", NULL};
  CHECK_EQ_INT(run(bin, args1, out, sizeof(out)), 0);
  CHECK(strstr(out, "td-greeter: users 0") != NULL);
  CHECK(strstr(out, "selected -1") != NULL);

  /* Two users, the second with an explicit display name. */
  char *args2[] = {(char *)"td-greeter", (char *)"--dump",
                   (char *)"--user",     (char *)"alice",
                   (char *)"--user",     (char *)"bob:Bob B.",
                   NULL};
  CHECK_EQ_INT(run(bin, args2, out, sizeof(out)), 0);
  printf("--- td-greeter --dump ---\n%s-------------------------\n", out);
  CHECK(strstr(out, "td-greeter: users 2") != NULL);
  CHECK(strstr(out, "row[0] alice label=alice") != NULL);
  CHECK(strstr(out, "row[1] bob label=Bob B.") != NULL);
  /* The first row is selected on dump. */
  CHECK(strstr(out, "selected 0") != NULL);

  /* --version. */
  char *args3[] = {(char *)"td-greeter", (char *)"--version", NULL};
  CHECK_EQ_INT(run(bin, args3, out, sizeof(out)), 0);
  CHECK(strstr(out, "td-greeter") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-greeter-dump: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-greeter-dump: ok\n");
  return 0;
}
