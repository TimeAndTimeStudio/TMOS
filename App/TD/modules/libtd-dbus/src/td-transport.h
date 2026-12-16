/* td-transport.h — live D-Bus Unix-socket transport (no libdbus).
 *
 * Covers the connection layer needed for the logind seat/session transport:
 * address parsing, AF_UNIX connect, the EXTERNAL authentication handshake
 * (leading NUL + AUTH EXTERNAL + OK + BEGIN per the D-Bus spec), and framing
 * of whole messages on the byte stream.
 *
 * Only the "unix:path=..." and "unix:abstract=..." connectable address forms
 * are supported; percent-escapes in the address value are decoded.
 */
#ifndef TD_TRANSPORT_H
#define TD_TRANSPORT_H

#include <stddef.h>
#include <stdint.h>

#include "td-msg.h"

#define TD_DBUS_ADDR_MAX 256
#define TD_DBUS_GUID_MAX 64
#define TD_DBUS_AUTH_TIMEOUT_MS 5000

typedef struct {
  int fd; /* owned stream socket, or -1 when disconnected */
  char address[TD_DBUS_ADDR_MAX];
  char guid[TD_DBUS_GUID_MAX];
  uint32_t next_serial; /* next serial to hand out (never 0) */
  int authenticated;
} td_dbus_conn;

/* Pure: parse a unix connect address.  `abstract_socket` is set to 1 for an
 * abstract-namespace socket, 0 for a filesystem path.  Returns TD_OK, or
 * TD_ERR_NOTFOUND when the address is not a supported unix address. */
int td_dbus_parse_address(const char *address, int *abstract_socket, char *out,
                          size_t cap);

/* Take ownership of an already-connected stream fd and make it non-blocking. */
void td_dbus_conn_init(td_dbus_conn *conn, int fd);

/* Run the client side of the EXTERNAL authentication handshake. */
int td_dbus_authenticate(td_dbus_conn *conn);

/* Connect to `address` (e.g. "unix:path=/run/dbus/system_bus_socket") and
 * authenticate.  On success the caller owns `conn`. */
int td_dbus_connect(const char *address, td_dbus_conn *conn);

void td_dbus_disconnect(td_dbus_conn *conn);

/* Allocate the next non-zero message serial. */
uint32_t td_dbus_next_serial(td_dbus_conn *conn);

/* Write a whole marshalled message to the stream. */
int td_dbus_send(td_dbus_conn *conn, const void *buf, size_t len);

/* Read exactly one whole message.  Reads the fixed header first to learn the
 * total length, then the remainder.  Returns TD_OK and sets *out_len, or a
 * negative TD error (TD_ERR_IO on short stream/bad framing, TD_ERR_INVALID
 * when `cap` cannot hold the message).  timeout_ms < 0 blocks indefinitely. */
int td_dbus_recv(td_dbus_conn *conn, void *buf, size_t cap, size_t *out_len,
                 int timeout_ms);

/* Like td_dbus_recv, but also collects up to `max_fds` file descriptors sent
 * with the message via SCM_RIGHTS (used by logind TakeControl/Inhibit, whose
 * reply is type 'h').  The caller owns any returned fds. */
int td_dbus_recv_fds(td_dbus_conn *conn, void *buf, size_t cap, size_t *out_len,
                     int *fds, size_t max_fds, size_t *out_nfds,
                     int timeout_ms);

/* Convenience: default addresses from the environment, else conventional
 * paths.  Return a static/thread-local string (never NULL). */
const char *td_dbus_default_system_address(void);
const char *td_dbus_default_session_address(void);

/* Send org.freedesktop.DBus.Hello and copy the assigned unique name (e.g.
 * ":1.42") into `out`.  A bus connection must do this once before any other
 * call.  Returns TD_OK, or a negative TD error. */
int td_dbus_hello(td_dbus_conn *conn, char *out, size_t cap);

/* Send a METHOD_CALL and wait for the reply whose REPLY_SERIAL matches.  The
 * whole reply message (METHOD_RETURN or ERROR) is copied to `reply_buf` and
 * *reply_len is set.  Interleaved signals/other replies are skipped.  Returns
 * TD_OK on a reply (even an ERROR message: inspect it with
 * td_dbus_parse_message), or a negative TD error on transport failure. */
int td_dbus_call(td_dbus_conn *conn, const char *destination, const char *path,
                 const char *interface, const char *member,
                 const char *signature, const void *body, size_t body_len,
                 void *reply_buf, size_t reply_cap, size_t *reply_len,
                 int timeout_ms);

/* Like td_dbus_call, but collects SCM_RIGHTS fds from the matching reply. */
int td_dbus_call_fds(td_dbus_conn *conn, const char *destination,
                     const char *path, const char *interface,
                     const char *member, const char *signature,
                     const void *body, size_t body_len, void *reply_buf,
                     size_t reply_cap, size_t *reply_len, int *fds,
                     size_t max_fds, size_t *out_nfds, int timeout_ms);

/* Send org.freedesktop.DBus.AddMatch with a signal match rule. */
int td_dbus_add_match(td_dbus_conn *conn, const char *rule, int timeout_ms);

/* Read until a SIGNAL message arrives (skipping stray method returns/errors),
 * copy it to `buf`, fill `out` and set *out_len.  Returns TD_OK or a negative
 * TD error (TD_ERR_IO on timeout/stream error). */
int td_dbus_next_signal(td_dbus_conn *conn, void *buf, size_t cap,
                        td_dbus_message *out, size_t *out_len, int timeout_ms);

#endif /* TD_TRANSPORT_H */