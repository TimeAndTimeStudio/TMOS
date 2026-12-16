/* fake-pam.c — a tiny libpam.so.0 stand-in for fixtures (M6 td-auth).
 *
 * The library is dlopen()ed through TD_AUTH_PAM_LIB.  It runs the caller's
 * conversation callback to obtain the password and maps test passwords to PAM
 * statuses:
 *   "good"     -> success
 *   "bad"      -> PAM_AUTH_ERR
 *   "locked"   -> authenticate OK, pam_acct_mgmt -> PAM_ACCT_EXPIRED
 *   "maxtries" -> PAM_MAXTRIES
 *   "unavail"  -> PAM_AUTHINFO_UNAVAIL
 */
#include <stdlib.h>
#include <string.h>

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

typedef struct pam_handle {
  struct pam_conv conv;
  int locked;
} pam_handle_t;

int pam_start(const char *service, const char *user, const struct pam_conv *conv,
              pam_handle_t **pamh) {
  if (service == NULL || user == NULL || conv == NULL || pamh == NULL) {
    return 4; /* PAM_SYSTEM_ERR */
  }
  pam_handle_t *h = calloc(1, sizeof(*h));
  if (h == NULL) {
    return 5; /* PAM_BUF_ERR */
  }
  h->conv = *conv;
  *pamh = h;
  return 0;
}

int pam_authenticate(pam_handle_t *pamh, int flags) {
  (void)flags;
  if (pamh == NULL) {
    return 4;
  }
  struct pam_message m;
  memset(&m, 0, sizeof(m));
  m.msg_style = 1; /* PAM_PROMPT_ECHO_OFF */
  m.msg = "Password: ";
  const struct pam_message *mp = &m;
  struct pam_response *resp = NULL;
  if (pamh->conv.conv == NULL) {
    return 19; /* PAM_CONV_ERR */
  }
  if (pamh->conv.conv(1, &mp, &resp, pamh->conv.appdata_ptr) != 0) {
    return 19;
  }
  const char *pw = (resp != NULL && resp[0].resp != NULL) ? resp[0].resp : "";
  int rc;
  if (strcmp(pw, "good") == 0) {
    rc = 0;
  } else if (strcmp(pw, "locked") == 0) {
    pamh->locked = 1;
    rc = 0;
  } else if (strcmp(pw, "maxtries") == 0) {
    rc = 11;
  } else if (strcmp(pw, "unavail") == 0) {
    rc = 9;
  } else {
    rc = 7;
  }
  if (resp != NULL) {
    free(resp[0].resp);
    free(resp);
  }
  return rc;
}

int pam_acct_mgmt(pam_handle_t *pamh, int flags) {
  (void)flags;
  if (pamh == NULL) {
    return 4;
  }
  return pamh->locked ? 13 /* PAM_ACCT_EXPIRED */ : 0;
}

int pam_end(pam_handle_t *pamh, int status) {
  (void)status;
  free(pamh);
  return 0;
}