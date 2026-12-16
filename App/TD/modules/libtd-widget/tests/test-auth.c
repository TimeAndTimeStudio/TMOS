/* test-auth.c — PAM authentication for lock/greeter (M6).
 *
 * The fake libpam (tests/aux) is loaded through TD_AUTH_PAM_LIB, so the real
 * td-auth code path can be exercised without touching system accounts:
 * success, wrong password, locked account (pam_acct_mgmt), max tries,
 * unavailable service, and the documented fallback when PAM cannot load.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "test.h"
#include "td-widget.h"

static const char *pam_lib(void) {
  static char path[1024];
  const char *dir = getenv("TD_TEST_AUX_DIR");
  if (dir == NULL) {
    return NULL;
  }
  snprintf(path, sizeof(path), "%s/fake-pam.so", dir);
  return path;
}

int main(void) {
  const char *lib = pam_lib();
  CHECK(lib != NULL && access(lib, R_OK) == 0);
  if (lib == NULL) {
    printf("test-auth: SKIP (fake PAM not built)\n");
    return 0;
  }
  CHECK_EQ_INT(setenv("TD_AUTH_PAM_LIB", lib, 1), 0);

  /* PAM backend: every status the lock/greeter distinguish. */
  td_auth *pam = td_auth_create("td-lock", TD_AUTH_PAM);
  CHECK(pam != NULL);
  CHECK(strcmp(td_auth_backend(pam), "pam") == 0);
  CHECK_EQ_INT(td_auth_check(pam, "alice", "good", NULL), TD_AUTH_OK);
  CHECK_EQ_INT(td_auth_check(pam, "alice", "bad", NULL), TD_AUTH_FAIL);
  CHECK_EQ_INT(td_auth_check(pam, "alice", "locked", NULL), TD_AUTH_LOCKED);
  CHECK_EQ_INT(td_auth_check(pam, "alice", "maxtries", NULL), TD_AUTH_LOCKED);
  CHECK_EQ_INT(td_auth_check(pam, "alice", "unavail", NULL),
               TD_AUTH_UNAVAILABLE);
  /* A fallback password is ignored in PAM mode. */
  CHECK_EQ_INT(td_auth_check(pam, "alice", "bad", "bad"), TD_AUTH_FAIL);
  /* Bad arguments are rejected, not turned into a login. */
  CHECK_EQ_INT(td_auth_check(pam, "", "good", NULL), TD_AUTH_ERROR);
  CHECK_EQ_INT(td_auth_check(pam, NULL, "good", NULL), TD_AUTH_ERROR);
  CHECK_EQ_INT(td_auth_check(pam, "alice", NULL, NULL), TD_AUTH_ERROR);
  CHECK_EQ_INT(td_auth_check(NULL, "alice", "good", NULL), TD_AUTH_ERROR);
  td_auth_destroy(pam);

  /* AUTO: PAM answers are authoritative; only "unavailable" falls back. */
  td_auth *auto_pam = td_auth_create("td-lock", TD_AUTH_AUTO);
  CHECK(auto_pam != NULL);
  CHECK(strcmp(td_auth_backend(auto_pam), "pam") == 0);
  CHECK_EQ_INT(td_auth_check(auto_pam, "alice", "good", "td"), TD_AUTH_OK);
  CHECK_EQ_INT(td_auth_check(auto_pam, "alice", "bad", "td"), TD_AUTH_FAIL);
  CHECK_EQ_INT(td_auth_check(auto_pam, "alice", "td", "td"),
               TD_AUTH_FAIL); /* PAM says bad: no fallback retry */
  /* PAM *unavailable* (service down) is the only case that falls back. */
  CHECK_EQ_INT(td_auth_check(auto_pam, "alice", "unavail", "unavail"),
               TD_AUTH_OK);
  CHECK_EQ_INT(td_auth_check(auto_pam, "alice", "unavail", "other"),
               TD_AUTH_FAIL);
  td_auth_destroy(auto_pam);

  /* PAM cannot load: AUTO uses the configured password, PAM never does. */
  CHECK_EQ_INT(setenv("TD_AUTH_PAM_LIB", "/nonexistent/libpam.so.0", 1), 0);
  td_auth *fb = td_auth_create("td-lock", TD_AUTH_AUTO);
  CHECK(fb != NULL);
  CHECK(strcmp(td_auth_backend(fb), "fallback") == 0);
  CHECK_EQ_INT(td_auth_check(fb, "alice", "td", "td"), TD_AUTH_OK);
  CHECK_EQ_INT(td_auth_check(fb, "alice", "nope", "td"), TD_AUTH_FAIL);
  CHECK_EQ_INT(td_auth_check(fb, "alice", "td", NULL), TD_AUTH_UNAVAILABLE);
  td_auth_destroy(fb);

  td_auth *pam_only = td_auth_create("td-lock", TD_AUTH_PAM);
  CHECK(pam_only != NULL);
  CHECK(strcmp(td_auth_backend(pam_only), "unavailable") == 0);
  CHECK_EQ_INT(td_auth_check(pam_only, "alice", "td", "td"),
               TD_AUTH_UNAVAILABLE);
  td_auth_destroy(pam_only);

  /* Explicit fallback mode never touches PAM (tests/CI/bring-up). */
  td_auth *fbm = td_auth_create(NULL, TD_AUTH_FALLBACK);
  CHECK(fbm != NULL);
  CHECK(strcmp(td_auth_backend(fbm), "fallback") == 0);
  CHECK_EQ_INT(td_auth_check(fbm, "TIME", "td", "td"), TD_AUTH_OK);
  CHECK_EQ_INT(td_auth_check(fbm, "TIME", "x", "td"), TD_AUTH_FAIL);
  CHECK_EQ_INT(td_auth_check(fbm, "TIME", "td", ""), TD_AUTH_UNAVAILABLE);
  td_auth_destroy(fbm);

  /* Result names are stable for logs. */
  CHECK(strcmp(td_auth_result_name(TD_AUTH_OK), "ok") == 0);
  CHECK(strcmp(td_auth_result_name(TD_AUTH_FAIL), "fail") == 0);
  CHECK(strcmp(td_auth_result_name(TD_AUTH_LOCKED), "locked") == 0);
  CHECK(strcmp(td_auth_result_name(TD_AUTH_UNAVAILABLE), "unavailable") == 0);
  CHECK(strcmp(td_auth_result_name((td_auth_result)99), "error") == 0);

  (void)unsetenv("TD_AUTH_PAM_LIB");

  if (g_failures != 0) {
    fprintf(stderr, "test-auth: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-auth: ok\n");
  return 0;
}