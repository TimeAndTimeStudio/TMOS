/* test-td-login.c — argument handling smoke test (no PAM needed). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-td-login: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-login", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-td-login: SKIP (not built)\n");
    return 0;
  }
  char cmd[4096 + 16];
  snprintf(cmd, sizeof(cmd), "%s --version", bin);
  FILE *p = popen(cmd, "r");
  CHECK(p != NULL);
  char out[128] = "";
  if (p != NULL) {
    CHECK(fgets(out, sizeof(out), p) != NULL);
    pclose(p);
  }
  CHECK(strstr(out, "td-login 0.1.0") != NULL);
  if (g_failures != 0) {
    fprintf(stderr, "test-td-login: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-td-login: ok\n");
  return 0;
}