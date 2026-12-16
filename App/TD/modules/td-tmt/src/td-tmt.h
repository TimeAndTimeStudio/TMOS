/* td-tmt.h — TMT (Time Mini Terminal) native VT core.
 *
 * A headless screen model: a cols×rows cell grid plus a byte-stream parser for
 * C0 controls, ESC sequences, CSI (cursor/erase/SGR/DEC modes) and OSC (title,
 * hyperlinks).  The widget/PTY layers build on this; no I/O happens here.
 */
#ifndef TD_TMT_H
#define TD_TMT_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include "td-error.h"

#define TD_TMT_FG_DEFAULT 256
#define TD_TMT_BG_DEFAULT 257
#define TD_TMT_TITLE_MAX 128
#define TD_TMT_LINK_MAX 256
#define TD_TMT_HISTORY_MAX 2000

typedef struct {
  uint32_t codepoint;
  uint8_t width; /* 1 narrow, 2 wide (first cell), 0 wide continuation */
  uint16_t fg;
  uint16_t bg;
  uint8_t bold;
  uint8_t underline;
  uint8_t inverse;
} td_tmt_cell;

typedef struct td_tmt_vt td_tmt_vt;

td_tmt_vt *td_tmt_vt_create(int cols, int rows);
void td_tmt_vt_destroy(td_tmt_vt *vt);
int td_tmt_vt_resize(td_tmt_vt *vt, int cols, int rows);

/* Feed bytes: UTF-8 text plus terminal control sequences. */
void td_tmt_vt_feed(td_tmt_vt *vt, const char *data, size_t len);
void td_tmt_vt_reset(td_tmt_vt *vt);

int td_tmt_vt_cols(const td_tmt_vt *vt);
int td_tmt_vt_rows(const td_tmt_vt *vt);
int td_tmt_vt_cursor_row(const td_tmt_vt *vt);
int td_tmt_vt_cursor_col(const td_tmt_vt *vt);
int td_tmt_vt_cursor_visible(const td_tmt_vt *vt);
int td_tmt_vt_alt_screen(const td_tmt_vt *vt);
/* 0, 1000, 1002 or 1003. */
int td_tmt_vt_mouse_mode(const td_tmt_vt *vt);
int td_tmt_vt_sgr_mouse(const td_tmt_vt *vt);
int td_tmt_vt_bracketed_paste(const td_tmt_vt *vt);
const char *td_tmt_vt_title(const td_tmt_vt *vt);
const char *td_tmt_vt_hyperlink(const td_tmt_vt *vt);

const td_tmt_cell *td_tmt_vt_cell_at(const td_tmt_vt *vt, int row, int col);

/* UTF-8 text of one row with trailing blank cells trimmed; NUL terminated.
 * Returns the byte length (excluding NUL) or TD_ERR_* (< 0). */
int td_tmt_vt_row_text(const td_tmt_vt *vt, int row, char *out, size_t cap);

/* Lines that scrolled off the top of the main screen (alt-screen scrolling is
 * not recorded). Index 0 is the oldest retained line. */
int td_tmt_vt_history_count(const td_tmt_vt *vt);
int td_tmt_vt_history_row_text(const td_tmt_vt *vt, int index, char *out,
                               size_t cap);

/* Text between two cell positions (inclusive), rows joined with '\n' and
 * trailing blanks trimmed per row. Coordinates are normalized, so the end may
 * precede the start. Returns the byte length or TD_ERR_*. */
int td_tmt_vt_selection_text(const td_tmt_vt *vt, int row1, int col1,
                             int row2, int col2, char *out, size_t cap);

/* Approximate display width: 0 combining, 2 wide/fullwidth/emoji, else 1. */
int td_tmt_codepoint_width(uint32_t cp);

/* ------------------------------------------------------------------ */
/* PTY session (posix_openpt + fork/exec)                             */

typedef struct td_tmt_pty td_tmt_pty;

/* Spawn argv[0] on a new pty sized cols×rows. `cwd` may be NULL.
 * Returns NULL on failure (with a message in `err` when provided). */
td_tmt_pty *td_tmt_pty_spawn(const char *cwd, char *const argv[], int cols,
                             int rows, char *err, size_t errcap);

/* Read from the master side; returns bytes, 0 on EOF (slave closed), or -1. */
ssize_t td_tmt_pty_read(td_tmt_pty *pty, void *buf, size_t cap);
ssize_t td_tmt_pty_write(td_tmt_pty *pty, const void *buf, size_t len);
int td_tmt_pty_fd(const td_tmt_pty *pty);
int td_tmt_pty_pid(const td_tmt_pty *pty);
int td_tmt_pty_resize(td_tmt_pty *pty, int cols, int rows);
/* Non-blocking reap: *exited=1 once the child is gone (status is then
 * WEXITSTATUS or -1 when signalled). */
int td_tmt_pty_poll(td_tmt_pty *pty, int *exited, int *exit_status);

/* Wait up to timeout_ms (0 = wait forever) for the child; stores its exit
 * status (or -1 when killed). Returns TD_OK. */
int td_tmt_pty_wait(td_tmt_pty *pty, unsigned timeout_ms, int *exit_status);

/* Close the master fd and reap the child if still running. */
void td_tmt_pty_close(td_tmt_pty *pty);

/* ------------------------------------------------------------------ */
/* Session registry + launch queue                                    */

#define TD_TMT_AGAIN (-2) /* read: no data yet (non-blocking master) */
#define TD_TMT_SESSION_MAX 16
#define TD_TMT_LAUNCH_MAX 50
#define TD_TMT_LAUNCH_TTL_MS 30000u

typedef struct td_tmt_sessions td_tmt_sessions;

td_tmt_sessions *td_tmt_sessions_create(void);
/* Closes every live PTY session. */
void td_tmt_sessions_destroy(td_tmt_sessions *s);

/* Spawn argv on a new PTY as session `t<N>` (cwd NULL/"" = inherit).  Sizes use
 * the API limits (cols 10–1000, rows 5–1000).  The PTY master is non-blocking.
 * Returns TD_OK / TD_ERR_* and copies the id into out_id. */
int td_tmt_sessions_spawn(td_tmt_sessions *s, const char *cwd,
                          char *const argv[], int cols, int rows,
                          char *out_id, size_t cap, char *err, size_t errcap);

int td_tmt_sessions_count(const td_tmt_sessions *s);
const char *td_tmt_sessions_id_at(const td_tmt_sessions *s, int index);
int td_tmt_sessions_find(const td_tmt_sessions *s, const char *id);

/* Read: bytes (> 0), 0 on EOF, TD_TMT_AGAIN when nothing is buffered, -1 on
 * error.  Write/resize/wait/close return TD_OK or TD_ERR_*. */
ssize_t td_tmt_sessions_read(td_tmt_sessions *s, const char *id, void *buf,
                             size_t cap);
ssize_t td_tmt_sessions_write(td_tmt_sessions *s, const char *id,
                              const void *buf, size_t len);
int td_tmt_sessions_resize(td_tmt_sessions *s, const char *id, int cols,
                           int rows);
int td_tmt_sessions_wait(td_tmt_sessions *s, const char *id,
                         unsigned timeout_ms, int *exit_status);
int td_tmt_sessions_close(td_tmt_sessions *s, const char *id);

int td_tmt_sessions_fd(const td_tmt_sessions *s, const char *id);
int td_tmt_sessions_cols(const td_tmt_sessions *s, const char *id);
int td_tmt_sessions_rows(const td_tmt_sessions *s, const char *id);
int td_tmt_sessions_pid(const td_tmt_sessions *s, const char *id);

/* Output journal for `/stream`: every session keeps the last
 * TD_TMT_OUT_BUF bytes of PTY output addressed by an absolute byte sequence
 * (starts at 0 and grows).  `pump` drains all non-blocking PTY masters;
 * `output_seq` is the next sequence number, `output_at` copies buffered bytes
 * at/after `from` and advances *next. */
#define TD_TMT_OUT_BUF (64u * 1024u)
int td_tmt_sessions_pump(td_tmt_sessions *s);
unsigned long td_tmt_sessions_output_seq(const td_tmt_sessions *s,
                                         const char *id);
ssize_t td_tmt_sessions_output_at(td_tmt_sessions *s, const char *id,
                                  unsigned long from, void *buf, size_t cap,
                                  unsigned long *next);
/* 1 when the child has exited (status filled), 0 while running, -1 unknown. */
int td_tmt_sessions_poll_exit(td_tmt_sessions *s, const char *id,
                              int *exit_status);

/* Launch queue shared with the portal: at most 50 entries, each live for
 * TD_TMT_LAUNCH_TTL_MS of the caller's clock (`now_ms`).  Push validates the
 * command (non-empty, no control bytes) and cwd (absolute existing dir). */
int td_tmt_launch_push(td_tmt_sessions *s, const char *cwd,
                       const char *command, uint64_t now_ms, char *err,
                       size_t errcap);
int td_tmt_launch_pending(const td_tmt_sessions *s, uint64_t now_ms);
/* Pops the oldest non-expired entry (TD_OK) or TD_ERR_NOTFOUND. */
int td_tmt_launch_claim(td_tmt_sessions *s, uint64_t now_ms, char *cwd,
                        size_t cwd_cap, char *command, size_t command_cap);

/* ------------------------------------------------------------------ */
/* Loopback JSON API (spec §5)                                        */

/* Bind 127.0.0.1:port (0 = ephemeral) and return the listen fd, or -1.
 * The chosen port is stored in *bound. */
int td_tmt_http_open(unsigned port, unsigned *bound);
/* Accept/route until SIGTERM/SIGINT; owns neither the fd nor the registry. */
int td_tmt_http_run(int listen_fd, td_tmt_sessions *s);

#endif /* TD_TMT_H */