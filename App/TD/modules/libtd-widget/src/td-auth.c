/* td-auth.c — authentication for the lock screen and greeter (M6).
 *
 * Real PAM (pam_unix) is used through dlopen("libpam.so.0"), so the build has no
 * hard libpam dependency and the shell still works in a minimal image.  When
 * PAM cannot be loaded (missing library/service) the caller may allow a
 * built-in fallback password for development/CI; the backend actually used is
 * exposed for logging.  A password failure from PAM is *not* silently retried
 * against the fallback.
 */
#include "td-widget.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-error.h"

/* Minimal PAM ABI (Linux-PAM).  Only what authentication needs. */
struct pam_message {
  int msg_style;
  const char *msg;
};
struct pam_response {
  char *resp;
  int resp_retcode;
};
struct pam_conv {
  int (*conv)(int num_msg, const struct pam_message **msg,
              struct pam_response **resp, void *appdata_ptr);
  void *appdata_ptr;
};

typedef struct pam_handle pam_handle_t;
typedef int (*pam_start_fn)(const char *, const char *, const struct pam_conv *,
                            pam_handle_t **);
typedef int (*pam_auth_fn)(pam_handle_t *, int);
typedef int (*pam_acct_fn)(pam_handle_t *, int);
typedef int (*pam_end_fn)(pam_handle_t *, int);

#define TD_PAM_SUCCESS 0
#define TD_PAM_PERM_DENIED 6
#define TD_PAM_AUTH_ERR 7
#define TD_PAM_AUTHINFO_UNAVAIL 9
#define TD_PAM_USER_UNKNOWN 10
#define TD_PAM_MAXTRIES 11
#define TD_PAM_ACCT_EXPIRED 13
#define TD_PAM_CONV_ERR 19
#define TD_PAM_PROMPT_ECHO_OFF 1
#define TD_PAM_PROMPT_ECHO_ON 2

struct td_auth {
  void *lib;
  pam_start_fn start;
  pam_auth_fn authenticate;
  pam_acct_fn acct_mgmt;
  pam_end_fn end;
  char service[32];
  td_auth_mode mode;
  int pam_ok;
};

/* PAM conversation: hand back the password for every prompt. */
static int auth_conv(int num_msg, const struct pam_message **msg,
                     struct pam_response **resp, void *appdata_ptr) {
  if (num_msg <= 0 || msg == NULL || resp == NULL) {
    return TD_PAM_CONV_ERR;
  }
  const char *password = appdata_ptr != NULL ? appdata_ptr : "";
  struct pam_response *r =
      calloc((size_t)num_msg, sizeof(struct pam_response));
  if (r == NULL) {
    return TD_PAM_CONV_ERR;
  }
  for (int i = 0; i < num_msg; i++) {
    if (msg[i] == NULL) {
      continue;
    }
    if (msg[i]->msg_style == TD_PAM_PROMPT_ECHO_OFF ||
        msg[i]->msg_style == TD_PAM_PROMPT_ECHO_ON) {
      r[i].resp = strdup(password);
      if (r[i].resp == NULL) {
        for (int k = 0; k < i; k++) {
          free(r[k].resp);
        }
        free(r);
        return TD_PAM_CONV_ERR;
      }
    }
  }
  *resp = r;
  return TD_PAM_SUCCESS;
}

td_auth *td_auth_create(const char *service, td_auth_mode mode) {
  td_auth *a = calloc(1, sizeof(*a));
  if (a == NULL) {
    return NULL;
  }
  snprintf(a->service, sizeof(a->service), "%s",
           service != NULL && service[0] != '\0' ? service : "td-login");
  a->mode = mode;
  if (mode == TD_AUTH_FALLBACK) {
    return a;
  }
  const char *path = getenv("TD_AUTH_PAM_LIB");
  a->lib = dlopen(path != NULL && path[0] != '\0' ? path : "libpam.so.0",
                  RTLD_NOW | RTLD_LOCAL);
  if (a->lib != NULL) {
    *(void **)(&a->start) = dlsym(a->lib, "pam_start");
    *(void **)(&a->authenticate) = dlsym(a->lib, "pam_authenticate");
    *(void **)(&a->acct_mgmt) = dlsym(a->lib, "pam_acct_mgmt");
    *(void **)(&a->end) = dlsym(a->lib, "pam_end");
    a->pam_ok = a->start != NULL && a->authenticate != NULL &&
                a->acct_mgmt != NULL && a->end != NULL;
  }
  return a;
}

void td_auth_destroy(td_auth *a) {
  if (a == NULL) {
    return;
  }
  if (a->lib != NULL) {
    dlclose(a->lib);
  }
  free(a);
}

const char *td_auth_backend(const td_auth *a) {
  if (a == NULL) {
    return "unavailable";
  }
  if (a->mode == TD_AUTH_FALLBACK) {
    return "fallback";
  }
  if (a->pam_ok) {
    return "pam";
  }
  return a->mode == TD_AUTH_AUTO ? "fallback" : "unavailable";
}

/* Run one PAM authentication attempt.  Returns a td_auth_result and, through
 * *pam_status_out, the raw PAM status for logging. */
static td_auth_result pam_check(td_auth *a, const char *user,
                                const char *password) {
  struct pam_conv conv;
  conv.conv = auth_conv;
  conv.appdata_ptr = (void *)password;
  pam_handle_t *h = NULL;
  int rc = a->start(a->service, user, &conv, &h);
  if (rc != TD_PAM_SUCCESS || h == NULL) {
    return TD_AUTH_UNAVAILABLE;
  }
  rc = a->authenticate(h, 0);
  td_auth_result res;
  if (rc == TD_PAM_SUCCESS) {
    rc = a->acct_mgmt(h, 0);
    if (rc == TD_PAM_SUCCESS) {
      res = TD_AUTH_OK;
    } else if (rc == TD_PAM_ACCT_EXPIRED || rc == TD_PAM_PERM_DENIED ||
               rc == TD_PAM_MAXTRIES) {
      res = TD_AUTH_LOCKED;
    } else if (rc == TD_PAM_AUTHINFO_UNAVAIL) {
      res = TD_AUTH_UNAVAILABLE;
    } else {
      res = TD_AUTH_FAIL;
    }
  } else if (rc == TD_PAM_MAXTRIES) {
    res = TD_AUTH_LOCKED;
  } else if (rc == TD_PAM_AUTHINFO_UNAVAIL) {
    res = TD_AUTH_UNAVAILABLE;
  } else if (rc == TD_PAM_AUTH_ERR || rc == TD_PAM_USER_UNKNOWN ||
             rc == TD_PAM_CONV_ERR || rc == TD_PAM_PERM_DENIED) {
    res = TD_AUTH_FAIL;
  } else {
    res = TD_AUTH_ERROR;
  }
  (void)a->end(h, rc);
  return res;
}

td_auth_result td_auth_check(td_auth *a, const char *user, const char *password,
                             const char *fallback_password) {
  if (a == NULL || user == NULL || user[0] == '\0' || password == NULL) {
    return TD_AUTH_ERROR;
  }
  int have_fallback = fallback_password != NULL && fallback_password[0] != '\0';
  if (a->mode == TD_AUTH_FALLBACK) {
    if (!have_fallback) {
      return TD_AUTH_UNAVAILABLE;
    }
    return strcmp(password, fallback_password) == 0 ? TD_AUTH_OK : TD_AUTH_FAIL;
  }
  if (a->pam_ok) {
    td_auth_result r = pam_check(a, user, password);
    if (r == TD_AUTH_UNAVAILABLE && a->mode == TD_AUTH_AUTO && have_fallback) {
      return strcmp(password, fallback_password) == 0 ? TD_AUTH_OK
                                                      : TD_AUTH_FAIL;
    }
    return r;
  }
  /* PAM could not be loaded at all. */
  if (a->mode == TD_AUTH_AUTO && have_fallback) {
    return strcmp(password, fallback_password) == 0 ? TD_AUTH_OK : TD_AUTH_FAIL;
  }
  return TD_AUTH_UNAVAILABLE;
}

const char *td_auth_result_name(td_auth_result r) {
  switch (r) {
    case TD_AUTH_OK:
      return "ok";
    case TD_AUTH_FAIL:
      return "fail";
    case TD_AUTH_LOCKED:
      return "locked";
    case TD_AUTH_UNAVAILABLE:
      return "unavailable";
    case TD_AUTH_ERROR:
      return "error";
  }
  return "error";
}