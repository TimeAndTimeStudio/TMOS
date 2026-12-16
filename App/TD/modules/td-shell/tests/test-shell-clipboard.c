/* test-shell-clipboard.c — end-to-end: the real td-shell program builds the
 * clipboard history panel model from stdin lines (newest first, dedupe) and
 * prints its labels plus the selected paste (phase M7: clipboard has no UI).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

/* Run `<bin> <args...>` feeding `input` on stdin; capture stdout+stderr.
 * Returns the exit status; writes the combined output into `out`. */
static int run_clip(const char *bin, char *const argv[], const char *input,
                    char *out, size_t cap) {
  int in[2];
  int op[2];
  if (pipe(in) != 0 || pipe(op) != 0) {
    return -1;
  }
  pid_t pid = fork();
  if (pid < 0) {
    return -1;
  }
  if (pid == 0) {
    close(in[1]);
    close(op[0]);
    dup2(in[0], STDIN_FILENO);
    dup2(op[1], STDOUT_FILENO);
    dup2(op[1], STDERR_FILENO);
    close(in[0]);
    close(op[1]);
    execv(bin, argv);
    _exit(127);
  }
  close(in[0]);
  close(op[1]);
  if (input != NULL) {
    size_t n = strlen(input);
    if (write(in[1], input, n) != (ssize_t)n) {
      /* ignore: the child may close early */
    }
  }
  close(in[1]);

  size_t used = 0;
  for (;;) {
    if (used >= cap - 1) {
      break;
    }
    ssize_t r = read(op[0], out + used, cap - 1 - used);
    if (r <= 0) {
      break;
    }
    used += (size_t)r;
  }
  out[used] = '\0';
  close(op[0]);
  int status = 0;
  if (waitpid(pid, &status, 0) != pid) {
    return -1;
  }
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-shell-clipboard: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-clipboard: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];

  /* Newest first + dedupe: alpha copied twice, beta once → [alpha, beta]. */
  {
    char *argv[] = {(char *)"td-shell", (char *)"--clipboard-dump", NULL};
    int st = run_clip(bin, argv, "alpha\nbeta\nalpha\n", out, sizeof(out));
    printf("--- td-shell --clipboard-dump (dedupe) ---\n%s"
           "-----------------------------------------\n",
           out);
    CHECK_EQ_INT(st, 0);
    CHECK(strstr(out, "td-shell: clipboard count=2") != NULL);
    CHECK(strstr(out, "td-shell: clip 0 pinned=0 label=alpha") != NULL);
    CHECK(strstr(out, "td-shell: clip 1 pinned=0 label=beta") != NULL);
    CHECK(strstr(out, "td-shell: clip selected=0 paste=alpha") != NULL);
  }

  /* Empty input: no entries, nothing selected. */
  {
    char *argv[] = {(char *)"td-shell", (char *)"--clipboard-dump", NULL};
    int st = run_clip(bin, argv, "", out, sizeof(out));
    printf("--- td-shell --clipboard-dump (empty) ---\n%s"
           "----------------------------------------\n",
           out);
    CHECK_EQ_INT(st, 0);
    CHECK(strstr(out, "td-shell: clipboard count=0") != NULL);
    CHECK(strstr(out, "td-shell: clip selected=-1") != NULL);
  }

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-clipboard: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-clipboard: ok\n");
  return 0;
}