/* td-polkit.h — minimal org.freedesktop.PolicyKit1 authentication-agent codec
 * (no libdbus, no libpolkit).
 *
 * This decodes the two method calls polkit makes on a registered agent
 * (BeginAuthentication/CancelAuthentication) and encodes the
 * RegisterAuthenticationAgent body for a unix-session subject.  The wire codec
 * is pure (no I/O) so it can be fixture-tested directly.
 */
#ifndef TD_POLKIT_H
#define TD_POLKIT_H

#include <stddef.h>
#include <stdint.h>

#include "td-msg.h"

#define TD_POLKIT_SERVICE "org.freedesktop.PolicyKit1"
#define TD_POLKIT_PATH "/org/freedesktop/PolicyKit1/Authority"
#define TD_POLKIT_AUTHORITY "org.freedesktop.PolicyKit1.Authority"
#define TD_POLKIT_AGENT_IFACE "org.freedesktop.PolicyKit1.AuthenticationAgent"
#define TD_POLKIT_AGENT_PATH "/org/tmos/PolicyKit1/AuthenticationAgent"

#define TD_POLKIT_MAX_DETAILS 8

typedef struct {
  char key[128];
  char value[256];
} td_polkit_detail;

typedef struct {
  char action_id[TD_DBUS_NAME_MAX];
  char message[512];
  char icon_name[TD_DBUS_NAME_MAX];
  char cookie[TD_DBUS_NAME_MAX];
  size_t details_count;
  td_polkit_detail details[TD_POLKIT_MAX_DETAILS];
} td_polkit_auth_request;

/* Parse a BeginAuthentication(ssa{ss}s) body into *out.  TD_OK / TD_ERR_INVALID
 * (NULL args) / TD_ERR_IO (malformed body). */
int td_polkit_parse_begin(const void *body, size_t body_len,
                          td_polkit_auth_request *out);

/* Parse a CancelAuthentication(s) body; copies the cookie into `out`
 * (NUL-terminated, cap bytes).  TD_OK / TD_ERR_INVALID / TD_ERR_IO. */
int td_polkit_parse_cancel(const void *body, size_t body_len, char *out,
                           size_t cap);

/* Build the RegisterAuthenticationAgent((sa{sv})ss) body for a unix-session
 * subject.  `session_id`, `locale` and `object_path` are required.  On success
 * writes *out_len bytes.  TD_OK / TD_ERR_INVALID / TD_ERR_IO. */
int td_polkit_build_register(const char *session_id, const char *locale,
                             const char *object_path, void *out, size_t cap,
                             size_t *out_len);

/* Parse a RegisterAuthenticationAgent((sa{sv})ss) body: writes the subject kind
 * ("unix-session"), the "session-id" detail value, the locale and the object
 * path.  Any of the outputs may be NULL.  TD_OK / TD_ERR_INVALID / TD_ERR_IO. */
int td_polkit_parse_register(const void *body, size_t body_len, char *kind,
                             size_t kind_cap, char *session_id,
                             size_t session_cap, char *locale, size_t locale_cap,
                             char *object_path, size_t object_cap);

/* --- Authority check path (used by td-polkit before/after a prompt) --- */

/* Build CheckAuthorization((sa{sv})sa{ss}us) for a unix-session subject.
 * `action_id` and `cancellation_id` are required; `details` may be NULL when
 * `details_count` is 0.  TD_OK / TD_ERR_INVALID / TD_ERR_IO. */
int td_polkit_build_check_authorization(const char *session_id,
                                        const char *action_id,
                                        const td_polkit_detail *details,
                                        size_t details_count, uint32_t flags,
                                        const char *cancellation_id, void *out,
                                        size_t cap, size_t *out_len);

/* Parse a CheckAuthorization response ((bba{ss}) = is_authorized,
 * is_challenge, details).  Any output may be NULL; details beyond `detail_cap`
 * are dropped but still decoded.  TD_OK / TD_ERR_INVALID / TD_ERR_IO. */
int td_polkit_parse_check_authorization_response(
    const void *body, size_t body_len, int *is_authorized, int *is_challenge,
    td_polkit_detail *details, size_t detail_cap, size_t *detail_count);

/* Build CancelCheckAuthorization(s).  TD_OK / TD_ERR_INVALID / TD_ERR_IO. */
int td_polkit_build_cancel_check(const char *cancellation_id, void *out,
                                 size_t cap, size_t *out_len);

/* Build AuthenticationAgentResponse2(ua{sv}s) with an empty details dictionary.
 * This is the agent's answer to BeginAuthentication.  TD_OK / TD_ERR_INVALID /
 * TD_ERR_IO. */
int td_polkit_build_agent_response(uint32_t uid, const char *cookie, void *out,
                                   size_t cap, size_t *out_len);

/* Parse AuthenticationAgentResponse2(ua{sv}s); the details dictionary is
 * decoded and discarded.  `uid`/`cookie` may be NULL.
 * TD_OK / TD_ERR_INVALID / TD_ERR_IO. */
int td_polkit_parse_agent_response(const void *body, size_t body_len,
                                   uint32_t *uid, char *cookie, size_t cap);

#endif /* TD_POLKIT_H */
