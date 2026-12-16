/* td-polkit.c — org.freedesktop.PolicyKit1 authentication-agent codec. */
#include "td-polkit.h"

#include <stdio.h>
#include <string.h>

#include "td-error.h"
#include "td-msg.h"

int td_polkit_parse_begin(const void *body, size_t body_len,
                          td_polkit_auth_request *out) {
  if (body == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  memset(out, 0, sizeof(*out));

  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);

  if (td_dbus_r_string(&r, out->action_id, sizeof(out->action_id)) != TD_OK ||
      td_dbus_r_string(&r, out->message, sizeof(out->message)) != TD_OK ||
      td_dbus_r_string(&r, out->icon_name, sizeof(out->icon_name)) != TD_OK) {
    return TD_ERR_IO;
  }

  size_t data_end = 0;
  if (td_dbus_r_array_open(&r, '{', &data_end) != TD_OK) {
    return TD_ERR_IO;
  }
  while (r.pos < data_end) {
    if (td_dbus_r_dict_entry_begin(&r) != TD_OK) {
      return TD_ERR_IO;
    }
    char key[128];
    char value[256];
    if (td_dbus_r_string(&r, key, sizeof(key)) != TD_OK ||
        td_dbus_r_string(&r, value, sizeof(value)) != TD_OK) {
      return TD_ERR_IO;
    }
    if (out->details_count < TD_POLKIT_MAX_DETAILS) {
      td_polkit_detail *d = &out->details[out->details_count];
      memcpy(d->key, key, sizeof(d->key));
      memcpy(d->value, value, sizeof(d->value));
      out->details_count++;
    }
  }
  if (r.pos != data_end) {
    return TD_ERR_IO;
  }

  if (td_dbus_r_string(&r, out->cookie, sizeof(out->cookie)) != TD_OK) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

int td_polkit_parse_cancel(const void *body, size_t body_len, char *out,
                           size_t cap) {
  if (body == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);
  if (td_dbus_r_string(&r, out, cap) != TD_OK) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

int td_polkit_build_register(const char *session_id, const char *locale,
                             const char *object_path, void *out, size_t cap,
                             size_t *out_len) {
  if (session_id == NULL || locale == NULL || object_path == NULL ||
      out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);

  td_dbus_array_mark mark;
  int rc = td_dbus_w_struct_begin(&w);
  if (rc != TD_OK) {
    return rc;
  }
  rc = td_dbus_w_string(&w, "unix-session");
  if (rc != TD_OK) {
    return rc;
  }
  rc = td_dbus_w_array_open(&w, '{', &mark);
  if (rc != TD_OK) {
    return rc;
  }
  rc = td_dbus_w_dict_entry_begin(&w);
  if (rc != TD_OK) {
    return rc;
  }
  rc = td_dbus_w_string(&w, "session-id");
  if (rc != TD_OK) {
    return rc;
  }
  rc = td_dbus_w_variant_header(&w, "s");
  if (rc != TD_OK) {
    return rc;
  }
  rc = td_dbus_w_string(&w, session_id);
  if (rc != TD_OK) {
    return rc;
  }
  rc = td_dbus_w_array_close(&w, &mark);
  if (rc != TD_OK) {
    return rc;
  }
  rc = td_dbus_w_string(&w, locale);
  if (rc != TD_OK) {
    return rc;
  }
  rc = td_dbus_w_string(&w, object_path);
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_polkit_parse_register(const void *body, size_t body_len, char *kind,
                             size_t kind_cap, char *session_id,
                             size_t session_cap, char *locale, size_t locale_cap,
                             char *object_path, size_t object_cap) {
  if (body == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);

  char kind_buf[TD_DBUS_NAME_MAX];
  char locale_buf[TD_DBUS_NAME_MAX];
  char path_buf[TD_DBUS_NAME_MAX];
  char sid_buf[TD_DBUS_NAME_MAX];
  sid_buf[0] = '\0';

  if (td_dbus_r_struct_begin(&r) != TD_OK ||
      td_dbus_r_string(&r, kind_buf, sizeof(kind_buf)) != TD_OK) {
    return TD_ERR_IO;
  }

  size_t data_end = 0;
  if (td_dbus_r_array_open(&r, '{', &data_end) != TD_OK) {
    return TD_ERR_IO;
  }
  while (r.pos < data_end) {
    if (td_dbus_r_dict_entry_begin(&r) != TD_OK) {
      return TD_ERR_IO;
    }
    char key[128];
    if (td_dbus_r_string(&r, key, sizeof(key)) != TD_OK) {
      return TD_ERR_IO;
    }
    char vsig[8];
    if (td_dbus_r_variant_header(&r, vsig, sizeof(vsig)) != TD_OK) {
      return TD_ERR_IO;
    }
    if (vsig[0] != 's') {
      return TD_ERR_IO; /* only string subject details are supported */
    }
    char value[TD_DBUS_NAME_MAX];
    if (td_dbus_r_string(&r, value, sizeof(value)) != TD_OK) {
      return TD_ERR_IO;
    }
    if (strcmp(key, "session-id") == 0) {
      memcpy(sid_buf, value, sizeof(sid_buf));
    }
  }
  if (r.pos != data_end) {
    return TD_ERR_IO;
  }
  if (td_dbus_r_string(&r, locale_buf, sizeof(locale_buf)) != TD_OK ||
      td_dbus_r_string(&r, path_buf, sizeof(path_buf)) != TD_OK) {
    return TD_ERR_IO;
  }

  if (kind != NULL) {
    snprintf(kind, kind_cap, "%s", kind_buf);
  }
  if (session_id != NULL) {
    snprintf(session_id, session_cap, "%s", sid_buf);
  }
  if (locale != NULL) {
    snprintf(locale, locale_cap, "%s", locale_buf);
  }
  if (object_path != NULL) {
    snprintf(object_path, object_cap, "%s", path_buf);
  }
  return TD_OK;
}

/* --- Authority check path --- */

int td_polkit_build_check_authorization(const char *session_id,
                                        const char *action_id,
                                        const td_polkit_detail *details,
                                        size_t details_count, uint32_t flags,
                                        const char *cancellation_id, void *out,
                                        size_t cap, size_t *out_len) {
  if (session_id == NULL || action_id == NULL || cancellation_id == NULL ||
      out == NULL || out_len == NULL ||
      (details_count > 0 && details == NULL)) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);

  td_dbus_array_mark subject_mark;
  td_dbus_array_mark detail_mark;
  int rc = td_dbus_w_struct_begin(&w);
  if (rc == TD_OK) {
    rc = td_dbus_w_string(&w, "unix-session");
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_array_open(&w, '{', &subject_mark);
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_dict_entry_begin(&w);
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_string(&w, "session-id");
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_variant_header(&w, "s");
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_string(&w, session_id);
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_array_close(&w, &subject_mark);
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_string(&w, action_id);
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_array_open(&w, '{', &detail_mark);
  }
  for (size_t i = 0; rc == TD_OK && i < details_count; i++) {
    rc = td_dbus_w_dict_entry_begin(&w);
    if (rc == TD_OK) {
      rc = td_dbus_w_string(&w, details[i].key);
    }
    if (rc == TD_OK) {
      rc = td_dbus_w_string(&w, details[i].value);
    }
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_array_close(&w, &detail_mark);
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_u32(&w, flags);
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_string(&w, cancellation_id);
  }
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_polkit_parse_check_authorization_response(
    const void *body, size_t body_len, int *is_authorized, int *is_challenge,
    td_polkit_detail *details, size_t detail_cap, size_t *detail_count) {
  if (body == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);

  int authorized = 0;
  int challenge = 0;
  if (td_dbus_r_struct_begin(&r) != TD_OK ||
      td_dbus_r_bool(&r, &authorized) != TD_OK ||
      td_dbus_r_bool(&r, &challenge) != TD_OK) {
    return TD_ERR_IO;
  }

  size_t data_end = 0;
  if (td_dbus_r_array_open(&r, '{', &data_end) != TD_OK) {
    return TD_ERR_IO;
  }
  size_t stored = 0;
  while (r.pos < data_end) {
    if (td_dbus_r_dict_entry_begin(&r) != TD_OK) {
      return TD_ERR_IO;
    }
    char key[128];
    char value[256];
    if (td_dbus_r_string(&r, key, sizeof(key)) != TD_OK ||
        td_dbus_r_string(&r, value, sizeof(value)) != TD_OK) {
      return TD_ERR_IO;
    }
    if (details != NULL && stored < detail_cap) {
      snprintf(details[stored].key, sizeof(details[stored].key), "%s", key);
      snprintf(details[stored].value, sizeof(details[stored].value), "%s",
               value);
      stored++;
    }
  }
  if (r.pos != data_end) {
    return TD_ERR_IO;
  }

  if (is_authorized != NULL) {
    *is_authorized = authorized;
  }
  if (is_challenge != NULL) {
    *is_challenge = challenge;
  }
  if (detail_count != NULL) {
    *detail_count = stored;
  }
  return TD_OK;
}

int td_polkit_build_cancel_check(const char *cancellation_id, void *out,
                                 size_t cap, size_t *out_len) {
  if (cancellation_id == NULL || out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  int rc = td_dbus_w_string(&w, cancellation_id);
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_polkit_build_agent_response(uint32_t uid, const char *cookie, void *out,
                                   size_t cap, size_t *out_len) {
  if (cookie == NULL || out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  td_dbus_array_mark mark;
  int rc = td_dbus_w_u32(&w, uid);
  if (rc == TD_OK) {
    rc = td_dbus_w_array_open(&w, '{', &mark);
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_array_close(&w, &mark);
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_string(&w, cookie);
  }
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_polkit_parse_agent_response(const void *body, size_t body_len,
                                   uint32_t *uid, char *cookie, size_t cap) {
  if (body == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);

  uint32_t got_uid = 0;
  if (td_dbus_r_u32(&r, &got_uid) != TD_OK) {
    return TD_ERR_IO;
  }
  size_t data_end = 0;
  if (td_dbus_r_array_open(&r, '{', &data_end) != TD_OK) {
    return TD_ERR_IO;
  }
  while (r.pos < data_end) {
    if (td_dbus_r_dict_entry_begin(&r) != TD_OK) {
      return TD_ERR_IO;
    }
    char key[128];
    char sig[8];
    if (td_dbus_r_string(&r, key, sizeof(key)) != TD_OK ||
        td_dbus_r_variant_header(&r, sig, sizeof(sig)) != TD_OK) {
      return TD_ERR_IO;
    }
    if (sig[0] == 's') {
      char scratch[TD_DBUS_NAME_MAX];
      if (td_dbus_r_string(&r, scratch, sizeof(scratch)) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (sig[0] == 'b') {
      int scratch = 0;
      if (td_dbus_r_bool(&r, &scratch) != TD_OK) {
        return TD_ERR_IO;
      }
    } else {
      return TD_ERR_IO; /* only string/bool agent details are supported */
    }
  }
  if (r.pos != data_end) {
    return TD_ERR_IO;
  }
  char got_cookie[TD_DBUS_NAME_MAX];
  if (td_dbus_r_string(&r, got_cookie, sizeof(got_cookie)) != TD_OK) {
    return TD_ERR_IO;
  }

  if (uid != NULL) {
    *uid = got_uid;
  }
  if (cookie != NULL && cap > 0) {
    snprintf(cookie, cap, "%s", got_cookie);
  }
  return TD_OK;
}
