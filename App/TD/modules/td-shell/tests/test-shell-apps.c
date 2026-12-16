/* test-shell-apps.c — end-to-end: the real td-shell program registers the seed
 * app list, applies the optional allowlist config + case-insensitive query
 * through td_apps_filter, and prints the matches (phase M4/M7: overview app
 * search model hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_apps(const char *bin, char *const argv[], char *out, size_t cap) {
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

static int write_file(const char *path, const char *body) {
  FILE *f = fopen(path, "wb");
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
    printf("test-shell-apps: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-apps: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];

  /* Case-insensitive substring on id/name: "tm" matches all 8 seed apps. */
  {
    char *argv[] = {(char *)"td-shell", (char *)"--apps-search", (char *)"tm",
                    NULL};
    int st = run_apps(bin, argv, out, sizeof(out));
    printf("--- td-shell --apps-search tm ---\n%s"
           "---------------------------------\n",
           out);
    CHECK_EQ_INT(st, 0);
    CHECK(strstr(out, "query=\"tm\" allow=all count=8") != NULL);
    CHECK(strstr(out, "app 0 id=tmc name=TMC") != NULL);
    CHECK(strstr(out, "app 7 id=tmb name=TMB") != NULL);
  }

  /* Exact id, different case: one match. */
  {
    char *argv[] = {(char *)"td-shell", (char *)"--apps-search", (char *)"TMC",
                    NULL};
    int st = run_apps(bin, argv, out, sizeof(out));
    CHECK_EQ_INT(st, 0);
    CHECK(strstr(out, "count=1") != NULL);
    CHECK(strstr(out, "app 0 id=tmc name=TMC") != NULL);
  }

  /* No match. */
  {
    char *argv[] = {(char *)"td-shell", (char *)"--apps-search", (char *)"zzz",
                    NULL};
    int st = run_apps(bin, argv, out, sizeof(out));
    CHECK_EQ_INT(st, 0);
    CHECK(strstr(out, "query=\"zzz\" allow=all count=0") != NULL);
  }

  /* Allowlist restricts to tmc+tmv; empty query returns both. */
  {
    char path[] = "/tmp/td-shell-allow-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    if (fd >= 0) {
      close(fd);
    }
    CHECK_EQ_INT(write_file(path, "mode = allowlist\nallow = tmc\nallow = tmv\n"),
                 0);

    char *argv[] = {(char *)"td-shell", (char *)"--apps-search", (char *)"",
                    (char *)"--allowlist", path, NULL};
    int st = run_apps(bin, argv, out, sizeof(out));
    printf("--- td-shell --apps-search '' --allowlist ---\n%s"
           "----------------------------------------------\n",
           out);
    CHECK_EQ_INT(st, 0);
    CHECK(strstr(out, "allow=allowlist count=2") != NULL);
    CHECK(strstr(out, "app 0 id=tmc name=TMC") != NULL);
    CHECK(strstr(out, "app 6 id=tmv name=TMV") != NULL);

    /* A bad allowlist is a hard error. */
    CHECK_EQ_INT(write_file(path, "mode = nope\n"), 0);
    char *bad[] = {(char *)"td-shell", (char *)"--apps-search", (char *)"tm",
                   (char *)"--allowlist", path, NULL};
    st = run_apps(bin, bad, out, sizeof(out));
    CHECK(st != 0);
    CHECK(strstr(out, "bad allowlist") != NULL);
    unlink(path);
  }

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-apps: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-apps: ok\n");
  return 0;
}