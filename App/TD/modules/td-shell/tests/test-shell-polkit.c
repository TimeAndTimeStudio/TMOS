/* test-shell-polkit.c — end-to-end: the real td-shell program drives the
 * polkit Authority -> agent -> prompt bridge (BeginAuthentication decode,
 * prompt queue/answer, AuthenticationAgentResponse2 round-trip) (phase M7). */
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
    printf("test-shell-polkit: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-polkit: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  char *argv[] = {(char *)"td-shell", (char *)"--polkit-dump", NULL};
  int rc = run(bin, argv, out, sizeof(out));
  printf("--- td-shell --polkit-dump ---\n%s"
         "-------------------------------\n",
         out);
  CHECK_EQ_INT(rc, 0);
  CHECK(strstr(out, "td-shell: polkit request "
                    "action=org.tmos.settings.modify "
                    "message=Authentication is required to change settings "
                    "cookie=cookie-1 details=1") != NULL);
  CHECK(strstr(out, "td-shell: polkit prompt pending=1 active=1") != NULL);
  CHECK(strstr(out, "td-shell: polkit answer id=1 pending=0") != NULL);
  CHECK(strstr(out, "td-shell: polkit agent response uid=1000 "
                    "cookie=cookie-1") != NULL);
  CHECK(strstr(out, "td-shell: polkit check "
                    "action=org.tmos.settings.modify flags=1 details=1") !=
        NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-polkit: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-polkit: ok\n");
  return 0;
}