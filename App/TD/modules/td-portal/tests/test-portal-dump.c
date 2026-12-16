/* test-portal-dump.c — end-to-end: the real td-portal program round-trips the
 * portal codec (OpenURI request -> response u, FileChooser response) (phase M7). */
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
    printf("test-portal-dump: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-portal", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-portal-dump: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];

  char *args1[] = {(char *)"td-portal", (char *)"--dump", NULL};
  CHECK_EQ_INT(run(bin, args1, out, sizeof(out)), 0);
  printf("--- td-portal --dump ---\n%s------------------------\n", out);
  CHECK(strstr(out, "td-portal: openuri parent=wayland:1 "
                    "uri=https://example.test/ opts=2") != NULL);
  CHECK(strstr(out, "td-portal: response-u success") != NULL);
  CHECK(strstr(out, "td-portal: filechooser urls=2 code=success") != NULL);
  CHECK(strstr(out, "td-portal: uri[0] /home/u/a.txt") != NULL);
  CHECK(strstr(out, "td-portal: uri[1] /home/u/b.txt") != NULL);
  CHECK(strstr(out, "td-portal: settings ns=org.freedesktop.appearance "
                    "count=2") != NULL);
  CHECK(strstr(out, "td-portal: setting color-scheme=prefer-dark") != NULL);
  CHECK(strstr(out, "td-portal: setting accent-color=#ff7900") != NULL);
  CHECK(strstr(out, "td-portal: settings-read color-scheme=prefer-dark") !=
        NULL);
  CHECK(strstr(out, "td-portal: screenshot parent=wayland:9 opts=1 "
                    "uri=file:///tmp/td-shot.png") != NULL);

  /* --version. */
  char *args2[] = {(char *)"td-portal", (char *)"--version", NULL};
  CHECK_EQ_INT(run(bin, args2, out, sizeof(out)), 0);
  CHECK(strstr(out, "td-portal") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-portal-dump: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-portal-dump: ok\n");
  return 0;
}
