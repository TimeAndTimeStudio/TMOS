/* td-tmt-session.c — TMT session registry + launch queue.
 *
 * Keeps the PTY-backed terminal sessions the TMT server exposes over its JSON
 * API (`/api/terminal*`) and the portal hand-off queue used to open a terminal
 * from another app (`/api/launch/terminal`, `/api/launch/claim`).  Everything
 * here is process state; no networking.
 */
#include "td-tmt.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define TD_TMT_SESSION_MAX 16
#define TD_TMT_ID_MAX 16
#define TD_TMT_CWD_MAX 4096
#define TD_TMT_COMMAND_MAX 4096
#define TD_TMT_LAUNCH_MAX 50
#define TD_TMT_LAUNCH_TTL_MS 30000u

struct td_tmt_session {
  int used;
  char id[TD_TMT_ID_MAX];
  td_tmt_pty *pty;
  int cols;
  int rows;
  char *out;
  size_t out_len;
  unsigned long out_base;
  unsigned long out_total;
  unsigned long read_cursor;
  int eof;
  int exited;
  int exit_status;
};

struct td_tmt_launch {
  int used;
  char cwd[TD_TMT_CWD_MAX];
  char command[TD_TMT_COMMAND_MAX];
  uint64_t created_ms;
};

struct td_tmt_sessions {
  unsigned next_id;
  struct td_tmt_session items[TD_TMT_SESSION_MAX];
  struct td_tmt_launch launches[TD_TMT_LAUNCH_MAX];
};

static int size_valid(int cols, int rows) {
  return cols >= 10 && cols <= 1000 && rows >= 5 && rows <= 1000;
}

static int cwd_valid(const char *cwd) {
  if (cwd == NULL || cwd[0] == '\0') {
    return 1;
  }
  if (cwd[0] != '/') {
    return 0;
  }
  struct stat st;
  return stat(cwd, &st) == 0 && S_ISDIR(st.st_mode);
}

static int command_valid(const char *command) {
  if (command == NULL || command[0] == '\0') {
    return 0;
  }
  size_t n = strlen(command);
  if (n >= TD_TMT_COMMAND_MAX) {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)command[i];
    if (c == '\n' || c == '\r' || c < 0x20) {
      return 0;
    }
  }
  return 1;
}

td_tmt_sessions *td_tmt_sessions_create(void) {
  td_tmt_sessions *s = calloc(1, sizeof(*s));
  if (s != NULL) {
    s->next_id = 1;
  }
  return s;
}

void td_tmt_sessions_destroy(td_tmt_sessions *s) {
  if (s == NULL) {
    return;
  }
  for (int i = 0; i < TD_TMT_SESSION_MAX; i++) {
    if (s->items[i].used) {
      if (s->items[i].pty != NULL) {
        td_tmt_pty_close(s->items[i].pty);
      }
      free(s->items[i].out);
    }
  }
  free(s);
}

int td_tmt_sessions_count(const td_tmt_sessions *s) {
  if (s == NULL) {
    return 0;
  }
  int n = 0;
  for (int i = 0; i < TD_TMT_SESSION_MAX; i++) {
    if (s->items[i].used) {
      n++;
    }
  }
  return n;
}

const char *td_tmt_sessions_id_at(const td_tmt_sessions *s, int index) {
  if (s == NULL || index < 0) {
    return NULL;
  }
  int seen = 0;
  for (int i = 0; i < TD_TMT_SESSION_MAX; i++) {
    if (!s->items[i].used) {
      continue;
    }
    if (seen == index) {
      return s->items[i].id;
    }
    seen++;
  }
  return NULL;
}

static struct td_tmt_session *find(td_tmt_sessions *s, const char *id) {
  if (s == NULL || id == NULL || id[0] == '\0') {
    return NULL;
  }
  for (int i = 0; i < TD_TMT_SESSION_MAX; i++) {
    if (s->items[i].used && strcmp(s->items[i].id, id) == 0) {
      return &s->items[i];
    }
  }
  return NULL;
}

int td_tmt_sessions_find(const td_tmt_sessions *s, const char *id) {
  return find((td_tmt_sessions *)s, id) != NULL ? 0 : TD_ERR_NOTFOUND;
}

int td_tmt_sessions_spawn(td_tmt_sessions *s, const char *cwd,
                          char *const argv[], int cols, int rows,
                          char *out_id, size_t cap, char *err, size_t errcap) {
  if (out_id != NULL && cap > 0) {
    out_id[0] = '\0';
  }
  if (s == NULL || argv == NULL || argv[0] == NULL || out_id == NULL ||
      cap == 0) {
    return TD_ERR_INVALID;
  }
  if (!size_valid(cols, rows)) {
    if (err != NULL && errcap > 0) {
      snprintf(err, errcap, "size out of range");
    }
    return TD_ERR_INVALID;
  }
  if (!cwd_valid(cwd)) {
    if (err != NULL && errcap > 0) {
      snprintf(err, errcap, "cwd is not an absolute directory");
    }
    return TD_ERR_INVALID;
  }
  struct td_tmt_session *slot = NULL;
  for (int i = 0; i < TD_TMT_SESSION_MAX; i++) {
    if (!s->items[i].used) {
      slot = &s->items[i];
      break;
    }
  }
  if (slot == NULL) {
    if (err != NULL && errcap > 0) {
      snprintf(err, errcap, "session limit reached");
    }
    return TD_ERR_BUSY;
  }
  td_tmt_pty *pty = td_tmt_pty_spawn(cwd, argv, cols, rows, err, errcap);
  if (pty == NULL) {
    return TD_ERR_IO;
  }
  char *out = malloc(TD_TMT_OUT_BUF);
  if (out == NULL) {
    td_tmt_pty_close(pty);
    return TD_ERR_NOMEM;
  }
  int fd = td_tmt_pty_fd(pty);
  int flags = fcntl(fd, F_GETFL, 0);
  if (flags >= 0) {
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
  }
  slot->used = 1;
  slot->pty = pty;
  slot->cols = cols;
  slot->rows = rows;
  slot->out = out;
  slot->out_len = 0;
  slot->out_base = 0;
  slot->out_total = 0;
  slot->read_cursor = 0;
  snprintf(slot->id, sizeof(slot->id), "t%u", s->next_id++);
  snprintf(out_id, cap, "%s", slot->id);
  return TD_OK;
}

/* Append PTY bytes to the journal, dropping the oldest bytes past the cap.
 * Invariant: out_total == out_base + out_len. */
static void out_append(struct td_tmt_session *slot, const char *data,
                       size_t len) {
  if (len > TD_TMT_OUT_BUF) {
    size_t drop = len - TD_TMT_OUT_BUF;
    data += drop;
    len = TD_TMT_OUT_BUF;
    slot->out_base += drop;
    slot->out_total += drop;
  }
  if (slot->out_len + len > TD_TMT_OUT_BUF) {
    size_t drop = slot->out_len + len - TD_TMT_OUT_BUF;
    if (drop > slot->out_len) {
      drop = slot->out_len;
    }
    memmove(slot->out, slot->out + drop, slot->out_len - drop);
    slot->out_len -= drop;
    slot->out_base += drop;
  }
  memcpy(slot->out + slot->out_len, data, len);
  slot->out_len += len;
  slot->out_total += len;
}

static void pump_one(struct td_tmt_session *slot) {
  if (!slot->used || slot->exited) {
    return;
  }
  for (;;) {
    char tmp[4096];
    ssize_t r = td_tmt_pty_read(slot->pty, tmp, sizeof(tmp));
    if (r > 0) {
      out_append(slot, tmp, (size_t)r);
      continue;
    }
    if (r == 0) {
      slot->eof = 1;
      break;
    }
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
      break;
    }
    slot->eof = 1;
    break;
  }
  int exited = 0;
  int status = 0;
  if (td_tmt_pty_poll(slot->pty, &exited, &status) == TD_OK && exited) {
    slot->exited = 1;
    slot->exit_status = status;
  }
}

int td_tmt_sessions_pump(td_tmt_sessions *s) {
  if (s == NULL) {
    return TD_ERR_INVALID;
  }
  for (int i = 0; i < TD_TMT_SESSION_MAX; i++) {
    if (s->items[i].used) {
      pump_one(&s->items[i]);
    }
  }
  return TD_OK;
}

unsigned long td_tmt_sessions_output_seq(const td_tmt_sessions *s,
                                         const char *id) {
  struct td_tmt_session *slot = find((td_tmt_sessions *)s, id);
  return slot != NULL ? slot->out_total : 0;
}

ssize_t td_tmt_sessions_output_at(td_tmt_sessions *s, const char *id,
                                  unsigned long from, void *buf, size_t cap,
                                  unsigned long *next) {
  struct td_tmt_session *slot = find(s, id);
  if (slot == NULL || buf == NULL || cap == 0) {
    return -1;
  }
  if (from < slot->out_base) {
    from = slot->out_base;
  }
  if (from >= slot->out_total) {
    if (next != NULL) {
      *next = slot->out_total;
    }
    return 0;
  }
  size_t off = (size_t)(from - slot->out_base);
  size_t avail = slot->out_len - off;
  size_t n = avail < cap ? avail : cap;
  memcpy(buf, slot->out + off, n);
  if (next != NULL) {
    *next = from + (unsigned long)n;
  }
  return (ssize_t)n;
}

int td_tmt_sessions_poll_exit(td_tmt_sessions *s, const char *id,
                              int *exit_status) {
  struct td_tmt_session *slot = find(s, id);
  if (slot == NULL) {
    return -1;
  }
  pump_one(slot);
  if (slot->exited) {
    if (exit_status != NULL) {
      *exit_status = slot->exit_status;
    }
    return 1;
  }
  return 0;
}

ssize_t td_tmt_sessions_read(td_tmt_sessions *s, const char *id, void *buf,
                             size_t cap) {
  struct td_tmt_session *slot = find(s, id);
  if (slot == NULL || buf == NULL || cap == 0) {
    return -1;
  }
  pump_one(slot);
  if (slot->read_cursor < slot->out_base) {
    slot->read_cursor = slot->out_base;
  }
  if (slot->read_cursor >= slot->out_total) {
    return slot->exited || slot->eof ? 0 : TD_TMT_AGAIN;
  }
  size_t off = (size_t)(slot->read_cursor - slot->out_base);
  size_t avail = slot->out_len - off;
  size_t n = avail < cap ? avail : cap;
  memcpy(buf, slot->out + off, n);
  slot->read_cursor += (unsigned long)n;
  return (ssize_t)n;
}

ssize_t td_tmt_sessions_write(td_tmt_sessions *s, const char *id,
                              const void *buf, size_t len) {
  struct td_tmt_session *slot = find(s, id);
  if (slot == NULL || buf == NULL || len == 0) {
    return -1;
  }
  return td_tmt_pty_write(slot->pty, buf, len);
}

int td_tmt_sessions_resize(td_tmt_sessions *s, const char *id, int cols,
                           int rows) {
  struct td_tmt_session *slot = find(s, id);
  if (slot == NULL) {
    return TD_ERR_NOTFOUND;
  }
  if (!size_valid(cols, rows)) {
    return TD_ERR_INVALID;
  }
  if (td_tmt_pty_resize(slot->pty, cols, rows) != TD_OK) {
    return TD_ERR_IO;
  }
  slot->cols = cols;
  slot->rows = rows;
  return TD_OK;
}

int td_tmt_sessions_cols(const td_tmt_sessions *s, const char *id) {
  struct td_tmt_session *slot = find((td_tmt_sessions *)s, id);
  return slot != NULL ? slot->cols : 0;
}

int td_tmt_sessions_rows(const td_tmt_sessions *s, const char *id) {
  struct td_tmt_session *slot = find((td_tmt_sessions *)s, id);
  return slot != NULL ? slot->rows : 0;
}

int td_tmt_sessions_pid(const td_tmt_sessions *s, const char *id) {
  struct td_tmt_session *slot = find((td_tmt_sessions *)s, id);
  return slot != NULL ? td_tmt_pty_pid(slot->pty) : 0;
}

int td_tmt_sessions_fd(const td_tmt_sessions *s, const char *id) {
  struct td_tmt_session *slot = find((td_tmt_sessions *)s, id);
  return slot != NULL ? td_tmt_pty_fd(slot->pty) : -1;
}

int td_tmt_sessions_wait(td_tmt_sessions *s, const char *id,
                         unsigned timeout_ms, int *exit_status) {
  struct td_tmt_session *slot = find(s, id);
  if (slot == NULL) {
    return TD_ERR_NOTFOUND;
  }
  return td_tmt_pty_wait(slot->pty, timeout_ms, exit_status);
}

int td_tmt_sessions_close(td_tmt_sessions *s, const char *id) {
  struct td_tmt_session *slot = find(s, id);
  if (slot == NULL) {
    return TD_ERR_NOTFOUND;
  }
  td_tmt_pty_close(slot->pty);
  free(slot->out);
  memset(slot, 0, sizeof(*slot));
  return TD_OK;
}

/* ------------------------------------------------------------------ */
/* Launch queue                                                       */

int td_tmt_launch_push(td_tmt_sessions *s, const char *cwd,
                       const char *command, uint64_t now_ms, char *err,
                       size_t errcap) {
  if (s == NULL) {
    return TD_ERR_INVALID;
  }
  if (!command_valid(command)) {
    if (err != NULL && errcap > 0) {
      snprintf(err, errcap, "invalid command");
    }
    return TD_ERR_INVALID;
  }
  if (!cwd_valid(cwd)) {
    if (err != NULL && errcap > 0) {
      snprintf(err, errcap, "cwd is not an absolute directory");
    }
    return TD_ERR_INVALID;
  }
  struct td_tmt_launch *slot = NULL;
  for (int i = 0; i < TD_TMT_LAUNCH_MAX; i++) {
    if (!s->launches[i].used) {
      slot = &s->launches[i];
      break;
    }
  }
  if (slot == NULL) {
    if (err != NULL && errcap > 0) {
      snprintf(err, errcap, "launch queue full");
    }
    return TD_ERR_BUSY;
  }
  slot->used = 1;
  snprintf(slot->cwd, sizeof(slot->cwd), "%s", cwd != NULL ? cwd : "");
  snprintf(slot->command, sizeof(slot->command), "%s", command);
  slot->created_ms = now_ms;
  return TD_OK;
}

static void drop_expired(td_tmt_sessions *s, uint64_t now_ms) {
  for (int i = 0; i < TD_TMT_LAUNCH_MAX; i++) {
    if (!s->launches[i].used) {
      continue;
    }
    uint64_t created = s->launches[i].created_ms;
    if (now_ms >= created && now_ms - created > TD_TMT_LAUNCH_TTL_MS) {
      memset(&s->launches[i], 0, sizeof(s->launches[i]));
    }
  }
}

int td_tmt_launch_pending(const td_tmt_sessions *s, uint64_t now_ms) {
  if (s == NULL) {
    return 0;
  }
  int n = 0;
  for (int i = 0; i < TD_TMT_LAUNCH_MAX; i++) {
    if (!s->launches[i].used) {
      continue;
    }
    uint64_t created = s->launches[i].created_ms;
    if (now_ms >= created && now_ms - created <= TD_TMT_LAUNCH_TTL_MS) {
      n++;
    }
  }
  return n;
}

int td_tmt_launch_claim(td_tmt_sessions *s, uint64_t now_ms, char *cwd,
                        size_t cwd_cap, char *command, size_t command_cap) {
  if (s == NULL || command == NULL || command_cap == 0) {
    return TD_ERR_INVALID;
  }
  drop_expired(s, now_ms);
  for (int i = 0; i < TD_TMT_LAUNCH_MAX; i++) {
    if (!s->launches[i].used) {
      continue;
    }
    snprintf(cwd, cwd_cap, "%s", s->launches[i].cwd);
    snprintf(command, command_cap, "%s", s->launches[i].command);
    memset(&s->launches[i], 0, sizeof(s->launches[i]));
    return TD_OK;
  }
  return TD_ERR_NOTFOUND;
}
