/* td-msg.h — minimal D-Bus wire marshaller (no libdbus).
 *
 * This is the foundation for the logind seat/session transport.  It implements
 * the D-Bus message envelope (fixed header + header-field array) and the basic
 * value types needed to build a method call and to read a method return/error:
 * byte, bool, uint16/32/64, string, object path and signature.
 *
 * Only little-endian ('l') messages are produced and accepted (the native
 * target).  Arrays/variants beyond the header are added in a later slice.
 */
#ifndef TD_MSG_H
#define TD_MSG_H

#include <stddef.h>
#include <stdint.h>

/* D-Bus message types (org.freedesktop.DBus spec). */
enum {
  TD_DBUS_METHOD_CALL = 1,
  TD_DBUS_METHOD_RETURN = 2,
  TD_DBUS_ERROR = 3,
  TD_DBUS_SIGNAL = 4,
};

/* Header field codes. */
enum {
  TD_DBUS_FIELD_PATH = 1,
  TD_DBUS_FIELD_INTERFACE = 2,
  TD_DBUS_FIELD_MEMBER = 3,
  TD_DBUS_FIELD_ERROR_NAME = 4,
  TD_DBUS_FIELD_REPLY_SERIAL = 5,
  TD_DBUS_FIELD_DESTINATION = 6,
  TD_DBUS_FIELD_SENDER = 7,
  TD_DBUS_FIELD_SIGNATURE = 8,
  TD_DBUS_FIELD_UNIX_FDS = 9,
};

/* --- writer --------------------------------------------------------------- */

typedef struct {
  unsigned char *buf;
  size_t cap;
  size_t len;
  int failed;
} td_dbus_writer;

void td_dbus_writer_init(td_dbus_writer *w, void *buf, size_t cap);

int td_dbus_w_align(td_dbus_writer *w, size_t align);
int td_dbus_w_byte(td_dbus_writer *w, uint8_t v);
int td_dbus_w_bool(td_dbus_writer *w, int v);
int td_dbus_w_u16(td_dbus_writer *w, uint16_t v);
int td_dbus_w_u32(td_dbus_writer *w, uint32_t v);
int td_dbus_w_u64(td_dbus_writer *w, uint64_t v);
/* IEEE-754 binary64 (D-Bus 'd'), 8-byte aligned. */
int td_dbus_w_double(td_dbus_writer *w, double v);
/* String and object path share the wire layout: u32 byte length, bytes, NUL. */
int td_dbus_w_string(td_dbus_writer *w, const char *s);
/* Signature: single-byte length, bytes, NUL (alignment 1). */
int td_dbus_w_signature(td_dbus_writer *w, const char *sig);

/* Container helpers.  Structs and dict entries are always 8-byte aligned. */
int td_dbus_w_struct_begin(td_dbus_writer *w);
int td_dbus_w_dict_entry_begin(td_dbus_writer *w);
/* Writes the SIGNATURE of a variant; the caller then marshals the value. */
int td_dbus_w_variant_header(td_dbus_writer *w, const char *sig);

typedef struct {
  size_t len_off;  /* where the UINT32 array length lives */
  size_t data_off; /* where the first element starts */
} td_dbus_array_mark;

/* Open/close an array of `elem_type` (e.g. 's', 'u', '(').  The length field
 * is patched on close. */
int td_dbus_w_array_open(td_dbus_writer *w, char elem_type,
                         td_dbus_array_mark *mark);
int td_dbus_w_array_close(td_dbus_writer *w, td_dbus_array_mark *mark);

/* --- reader --------------------------------------------------------------- */

typedef struct {
  const unsigned char *buf;
  size_t len;
  size_t pos;
  int failed;
} td_dbus_reader;

void td_dbus_reader_init(td_dbus_reader *r, const void *buf, size_t len);

int td_dbus_r_align(td_dbus_reader *r, size_t align);
int td_dbus_r_byte(td_dbus_reader *r, uint8_t *out);
int td_dbus_r_bool(td_dbus_reader *r, int *out);
int td_dbus_r_u16(td_dbus_reader *r, uint16_t *out);
int td_dbus_r_u32(td_dbus_reader *r, uint32_t *out);
int td_dbus_r_u64(td_dbus_reader *r, uint64_t *out);
/* IEEE-754 binary64 (D-Bus 'd'), 8-byte aligned. */
int td_dbus_r_double(td_dbus_reader *r, double *out);
/* Copies up to cap-1 bytes and NUL-terminates.  Returns TD_ERR_IO (and still
 * advances) when the value does not fit in `cap`. */
int td_dbus_r_string(td_dbus_reader *r, char *out, size_t cap);
int td_dbus_r_signature(td_dbus_reader *r, char *out, size_t cap);

/* Container readers.  `td_dbus_r_array_open` reads the UINT32 length, aligns to
 * the element type and reports where the array data ends. */
int td_dbus_r_struct_begin(td_dbus_reader *r);
int td_dbus_r_dict_entry_begin(td_dbus_reader *r);
int td_dbus_r_variant_header(td_dbus_reader *r, char *sig, size_t cap);
int td_dbus_r_array_open(td_dbus_reader *r, char elem_type, size_t *data_end);

/* Natural alignment (in bytes) of a D-Bus type code, or 0 if unknown. */
size_t td_dbus_type_alignment(char type);

/* --- message envelope ----------------------------------------------------- */

#define TD_DBUS_NAME_MAX 256

typedef struct {
  uint8_t type;
  uint8_t flags;
  uint8_t version;
  uint32_t serial;
  uint32_t body_len;

  char path[TD_DBUS_NAME_MAX];
  char interface[TD_DBUS_NAME_MAX];
  char member[TD_DBUS_NAME_MAX];
  char error_name[TD_DBUS_NAME_MAX];
  char destination[TD_DBUS_NAME_MAX];
  char sender[TD_DBUS_NAME_MAX];
  char signature[TD_DBUS_NAME_MAX];
  int has_reply_serial;
  uint32_t reply_serial;
  uint32_t unix_fds;

  size_t body_offset; /* absolute offset of the body in the message */
} td_dbus_message;

/* Build a complete little-endian message.  Header fields are emitted in a
 * canonical order for those that are non-NULL; `signature`/`body` describe the
 * body (pass NULL/0 for an empty body).  On success writes *out_len bytes to
 * `out` (aligned to 8). */
int td_dbus_build_message(uint8_t type, uint8_t flags, uint32_t serial,
                          const char *path, const char *interface,
                          const char *member, const char *destination,
                          const char *signature, const void *body,
                          size_t body_len, void *out, size_t cap,
                          size_t *out_len);

/* Like td_dbus_build_message, but also sets the SENDER header field.  On a real
 * bus the daemon fills SENDER when forwarding a call; tests standing in for the
 * bus use this to produce the same envelope. */
int td_dbus_build_message_from(uint8_t type, uint8_t flags, uint32_t serial,
                               const char *sender, const char *path,
                               const char *interface, const char *member,
                               const char *destination, const char *signature,
                               const void *body, size_t body_len, void *out,
                               size_t cap, size_t *out_len);

/* Parse the header envelope and locate the body.  Returns TD_OK or negative. */
int td_dbus_parse_message(const void *buf, size_t len, td_dbus_message *out);

/* Build a METHOD_RETURN/ERROR envelope carrying REPLY_SERIAL. */
int td_dbus_build_reply(uint8_t type, uint8_t flags, uint32_t serial,
                        uint32_t reply_serial, const char *destination,
                        const char *error_name, const char *signature,
                        const void *body, size_t body_len, void *out,
                        size_t cap, size_t *out_len);

#endif /* TD_MSG_H */