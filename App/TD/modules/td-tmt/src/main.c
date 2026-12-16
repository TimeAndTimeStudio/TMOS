/* main.c — td-tmt entry point (phase M0.5: TMT VT core → native C).
 *
 * Modes:
 *   --version
 *   --vt COLS ROWS TEXT          feed TEXT and dump the grid
 *   --vt-attr COLS ROWS R C TEXT feed TEXT, dump, then show cell R,C attrs
 */
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "td-core.h"
#include "td-tmt.h"

static void dump(const td_tmt_vt *vt) {
  printf("cols=%d\n", td_tmt_vt_cols(vt));
  printf("rows=%d\n", td_tmt_vt_rows(vt));
  printf("cursor=%d,%d\n", td_tmt_vt_cursor_row(vt), td_tmt_vt_cursor_col(vt));
  printf("cursor-visible=%d\n", td_tmt_vt_cursor_visible(vt));
  printf("alt=%d\n", td_tmt_vt_alt_screen(vt));
  printf("mouse=%d\n", td_tmt_vt_mouse_mode(vt));
  printf("sgr-mouse=%d\n", td_tmt_vt_sgr_mouse(vt));
  printf("paste=%d\n", td_tmt_vt_bracketed_paste(vt));
  printf("title=%s\n", td_tmt_vt_title(vt));
  printf("link=%s\n", td_tmt_vt_hyperlink(vt));
  for (int r = 0; r < td_tmt_vt_rows(vt); r++) {
    char line[8192];
    int rc = td_tmt_vt_row_text(vt, r, line, sizeof(line));
    if (rc < 0) {
      line[0] = '\0';
    }
    printf("row%d=%s\n", r, line);
  }
}

static int cmd_vt(int argc, char **argv, int attr_mode) {
  if (argc < 5) {
    fprintf(stderr, "td-tmt: --vt needs COLS ROWS TEXT\n");
    return 3;
  }
  int cols = atoi(argv[2]);
  int rows = atoi(argv[3]);
  td_tmt_vt *vt = td_tmt_vt_create(cols, rows);
  if (vt == NULL) {
    fprintf(stderr, "td-tmt: invalid grid size\n");
    return 3;
  }
  if (attr_mode) {
    if (argc < 7) {
      td_tmt_vt_destroy(vt);
      fprintf(stderr, "td-tmt: --vt-attr needs R C TEXT\n");
      return 3;
    }
    td_tmt_vt_feed(vt, argv[6], strlen(argv[6]));
    dump(vt);
    int r = atoi(argv[4]);
    int c = atoi(argv[5]);
    const td_tmt_cell *cell = td_tmt_vt_cell_at(vt, r, c);
    if (cell == NULL) {
      td_tmt_vt_destroy(vt);
      fprintf(stderr, "td-tmt: cell out of range\n");
      return 3;
    }
    printf("attr cp=U+%04X fg=%u bg=%u bold=%u underline=%u inverse=%u "
           "width=%u\n",
           (unsigned)cell->codepoint, (unsigned)cell->fg, (unsigned)cell->bg,
           (unsigned)cell->bold, (unsigned)cell->underline,
           (unsigned)cell->inverse, (unsigned)cell->width);
  } else {
    td_tmt_vt_feed(vt, argv[4], strlen(argv[4]));
    dump(vt);
  }
  td_tmt_vt_destroy(vt);
  return 0;
}

static int cmd_history(int argc, char **argv) {
  if (argc < 5) {
    fprintf(stderr, "td-tmt: --vt-history needs COLS ROWS TEXT\n");
    return 3;
  }
  td_tmt_vt *vt = td_tmt_vt_create(atoi(argv[2]), atoi(argv[3]));
  if (vt == NULL) {
    fprintf(stderr, "td-tmt: invalid grid size\n");
    return 3;
  }
  td_tmt_vt_feed(vt, argv[4], strlen(argv[4]));
  int count = td_tmt_vt_history_count(vt);
  printf("history=%d\n", count);
  for (int i = 0; i < count; i++) {
    char line[8192];
    int rc = td_tmt_vt_history_row_text(vt, i, line, sizeof(line));
    if (rc < 0) {
      line[0] = '\0';
    }
    printf("h%d=%s\n", i, line);
  }
  td_tmt_vt_destroy(vt);
  return 0;
}

static int cmd_select(int argc, char **argv) {
  if (argc < 9) {
    fprintf(stderr, "td-tmt: --vt-select needs COLS ROWS R1 C1 R2 C2 TEXT\n");
    return 3;
  }
  td_tmt_vt *vt = td_tmt_vt_create(atoi(argv[2]), atoi(argv[3]));
  if (vt == NULL) {
    fprintf(stderr, "td-tmt: invalid grid size\n");
    return 3;
  }
  td_tmt_vt_feed(vt, argv[8], strlen(argv[8]));
  char sel[16384];
  int n = td_tmt_vt_selection_text(vt, atoi(argv[4]), atoi(argv[5]),
                                   atoi(argv[6]), atoi(argv[7]), sel,
                                   sizeof(sel));
  if (n < 0) {
    td_tmt_vt_destroy(vt);
    fprintf(stderr, "td-tmt: selection failed (%d)\n", n);
    return 3;
  }
  printf("chars=%d\n", n);
  printf("sel-begin\n");
  fwrite(sel, 1, (size_t)n, stdout);
  printf("\nsel-end\n");
  td_tmt_vt_destroy(vt);
  return 0;
}

static int drain(td_tmt_sessions *s, const char *id, char *out, size_t cap) {
  size_t used = 0;
  int fd = td_tmt_sessions_fd(s, id);
  for (;;) {
    char tmp[4096];
    ssize_t r = td_tmt_sessions_read(s, id, tmp, sizeof(tmp));
    if (r > 0) {
      size_t n = (size_t)r;
      if (used + n + 1 > cap) {
        n = cap - used - 1;
      }
      memcpy(out + used, tmp, n);
      used += n;
      if (used + 1 >= cap) {
        break;
      }
      continue;
    }
    if (r == 0) {
      break;
    }
    struct pollfd p = {.fd = fd, .events = POLLIN, .revents = 0};
    if (poll(&p, 1, 2000) <= 0) {
      break;
    }
  }
  out[used] = '\0';
  return 0;
}

static int cmd_session_demo(void) {
  td_tmt_sessions *s = td_tmt_sessions_create();
  if (s == NULL) {
    return 3;
  }
  char id[32];
  char err[256];
  char out[4096];
  char *hello[] = {"/bin/sh", "-c", "printf hello", NULL};
  if (td_tmt_sessions_spawn(s, "/", hello, 80, 24, id, sizeof(id), err,
                            sizeof(err)) != TD_OK) {
    fprintf(stderr, "td-tmt: spawn failed: %s\n", err);
    td_tmt_sessions_destroy(s);
    return 3;
  }
  printf("id=%s\n", id);
  printf("count=%d\n", td_tmt_sessions_count(s));
  drain(s, id, out, sizeof(out));
  printf("out=%s\n", out);
  int status = -1;
  td_tmt_sessions_wait(s, id, 2000, &status);
  printf("exit=%d\n", status);
  printf("resize=%d\n", td_tmt_sessions_resize(s, id, 100, 40));
  printf("cols=%d\n", td_tmt_sessions_cols(s, id));
  printf("rows=%d\n", td_tmt_sessions_rows(s, id));
  printf("resize-bad=%d\n", td_tmt_sessions_resize(s, id, 5, 40));

  char id2[32];
  char *fail[] = {"/bin/sh", "-c", "exit 7", NULL};
  if (td_tmt_sessions_spawn(s, NULL, fail, 80, 24, id2, sizeof(id2), err,
                            sizeof(err)) != TD_OK) {
    fprintf(stderr, "td-tmt: second spawn failed: %s\n", err);
    td_tmt_sessions_destroy(s);
    return 3;
  }
  printf("count=%d\n", td_tmt_sessions_count(s));
  int status2 = -1;
  td_tmt_sessions_wait(s, id2, 2000, &status2);
  printf("exit2=%d\n", status2);
  td_tmt_sessions_close(s, id);
  printf("count-after-close=%d\n", td_tmt_sessions_count(s));
  td_tmt_sessions_close(s, id2);
  printf("count-final=%d\n", td_tmt_sessions_count(s));
  printf("find-missing=%d\n", td_tmt_sessions_find(s, "nope"));
  td_tmt_sessions_destroy(s);
  return 0;
}

static int cmd_launch_demo(void) {
  td_tmt_sessions *s = td_tmt_sessions_create();
  if (s == NULL) {
    return 3;
  }
  char cwd[4096];
  char command[4096];
  char err[256];
  td_tmt_launch_push(s, "/tmp", "one", 1000, err, sizeof(err));
  td_tmt_launch_push(s, "", "two", 2000, err, sizeof(err));
  printf("pending-before=%d\n", td_tmt_launch_pending(s, 1000));
  printf("pending=%d\n", td_tmt_launch_pending(s, 2000));
  if (td_tmt_launch_claim(s, 2000, cwd, sizeof(cwd), command,
                          sizeof(command)) == TD_OK) {
    printf("claim=%s\n", command);
    printf("cwd=%s\n", cwd);
  }
  if (td_tmt_launch_claim(s, 2000, cwd, sizeof(cwd), command,
                          sizeof(command)) == TD_OK) {
    printf("claim=%s\n", command);
    printf("cwd=%s\n", cwd);
  }
  printf("claim-missing=%d\n",
         td_tmt_launch_claim(s, 2000, cwd, sizeof(cwd), command,
                             sizeof(command)) == TD_ERR_NOTFOUND);
  td_tmt_sessions_destroy(s);

  s = td_tmt_sessions_create();
  if (s == NULL) {
    return 3;
  }
  td_tmt_launch_push(s, "", "late", 0, err, sizeof(err));
  printf("expired-pending=%d\n", td_tmt_launch_pending(s, 30001));
  printf("expired-claim-missing=%d\n",
         td_tmt_launch_claim(s, 30001, cwd, sizeof(cwd), command,
                             sizeof(command)) == TD_ERR_NOTFOUND);
  printf("bad-command=%d",
         td_tmt_launch_push(s, "", "bad\ncommand", 5000, err, sizeof(err)));
  printf("\nbad-cwd=%d\n",
         td_tmt_launch_push(s, "relative", "cmd", 5000, err, sizeof(err)));
  td_tmt_sessions_destroy(s);

  s = td_tmt_sessions_create();
  if (s == NULL) {
    return 3;
  }
  int pushed = 0;
  for (int i = 0; i < TD_TMT_LAUNCH_MAX; i++) {
    char cmd[32];
    snprintf(cmd, sizeof(cmd), "f%d", i);
    if (td_tmt_launch_push(s, "", cmd, 5000, err, sizeof(err)) == TD_OK) {
      pushed++;
    }
  }
  printf("full=%d\n",
         td_tmt_launch_push(s, "", "overflow", 5000, err, sizeof(err)));
  printf("filled=%d\n", pushed);
  printf("pending-filled=%d\n", td_tmt_launch_pending(s, 5000));
  if (td_tmt_launch_claim(s, 5000, cwd, sizeof(cwd), command,
                          sizeof(command)) == TD_OK) {
    printf("first=%s\n", command);
  }
  td_tmt_sessions_destroy(s);
  return 0;
}

static int cmd_serve(const char *port_text) {
  char *end = NULL;
  unsigned long port = strtoul(port_text, &end, 10);
  if (end == port_text || *end != '\0' || port > 65535) {
    fprintf(stderr, "td-tmt: bad port\n");
    return 3;
  }
  unsigned bound = 0;
  int fd = td_tmt_http_open((unsigned)port, &bound);
  if (fd < 0) {
    fprintf(stderr, "td-tmt: cannot bind 127.0.0.1:%lu\n", port);
    return 3;
  }
  td_tmt_sessions *s = td_tmt_sessions_create();
  if (s == NULL) {
    close(fd);
    return 3;
  }
  printf("listening=%u\n", bound);
  fflush(stdout);
  int rc = td_tmt_http_run(fd, s);
  close(fd);
  td_tmt_sessions_destroy(s);
  return rc == TD_OK ? 0 : 3;
}

static long mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static int cmd_pty(int argc, char **argv, int send_mode) {
  int base = send_mode ? 5 : 4;
  if (argc <= base) {
    fprintf(stderr, "td-tmt: --pty needs TIMEOUT_MS CWD %sCMD\n",
            send_mode ? "SEND " : "");
    return 3;
  }
  unsigned timeout = (unsigned)strtoul(argv[2], NULL, 10);
  const char *cwd = strcmp(argv[3], "-") == 0 ? NULL : argv[3];
  const char *send = send_mode ? argv[4] : NULL;
  char **cmd = &argv[send_mode ? 5 : 4];

  char err[512];
  td_tmt_pty *pty = td_tmt_pty_spawn(cwd, cmd, 80, 24, err, sizeof(err));
  if (pty == NULL) {
    fprintf(stderr, "td-tmt: pty spawn failed: %s\n", err);
    return 3;
  }
  if (send != NULL) {
    (void)td_tmt_pty_write(pty, send, strlen(send));
  }

  size_t cap = 256 * 1024;
  char *out = malloc(cap);
  if (out == NULL) {
    td_tmt_pty_close(pty);
    return 3;
  }
  size_t used = 0;
  long deadline = mono_ms() + (long)timeout;
  for (;;) {
    long left = deadline - mono_ms();
    if (left < 0) {
      left = 0;
    }
    struct pollfd pfd;
    pfd.fd = td_tmt_pty_fd(pty);
    pfd.events = POLLIN;
    pfd.revents = 0;
    int pr = poll(&pfd, 1, (int)left);
    if (pr <= 0) {
      break;
    }
    if (!(pfd.revents & (POLLIN | POLLHUP))) {
      continue;
    }
    if (used + 4096 >= cap) {
      break;
    }
    ssize_t r = td_tmt_pty_read(pty, out + used, cap - used - 1);
    if (r == 0) {
      break;
    }
    if (r < 0) {
      break;
    }
    used += (size_t)r;
  }
  int exit_status = -1;
  td_tmt_pty_wait(pty, 1000, &exit_status);
  td_tmt_pty_close(pty);

  out[used] = '\0';
  printf("exit=%d\n", exit_status);
  printf("output-begin\n");
  fwrite(out, 1, used, stdout);
  printf("output-end\n");
  free(out);
  return 0;
}

int main(int argc, char **argv) {
  (void)td_core_module_info();

  if (argc >= 2 && strcmp(argv[1], "--version") == 0) {
    printf("td-tmt %s\n", TD_MODULE_VERSION);
    return 0;
  }
  if (argc >= 5 && strcmp(argv[1], "--vt") == 0) {
    return cmd_vt(argc, argv, 0);
  }
  if (argc >= 5 && strcmp(argv[1], "--vt-history") == 0) {
    return cmd_history(argc, argv);
  }
  if (argc >= 9 && strcmp(argv[1], "--vt-select") == 0) {
    return cmd_select(argc, argv);
  }
  if (argc >= 2 && strcmp(argv[1], "--session-demo") == 0) {
    return cmd_session_demo();
  }
  if (argc >= 2 && strcmp(argv[1], "--launch-demo") == 0) {
    return cmd_launch_demo();
  }
  if (argc >= 3 && strcmp(argv[1], "--serve") == 0) {
    return cmd_serve(argv[2]);
  }
  if (argc >= 7 && strcmp(argv[1], "--vt-attr") == 0) {
    return cmd_vt(argc, argv, 1);
  }
  if (argc >= 5 && strcmp(argv[1], "--pty-run") == 0) {
    return cmd_pty(argc, argv, 0);
  }
  if (argc >= 6 && strcmp(argv[1], "--pty-send") == 0) {
    return cmd_pty(argc, argv, 1);
  }
  printf("td-tmt %s: stub (VT core via --vt/--vt-attr/--vt-history/"
         "--vt-select; PTY via --pty-run/--pty-send; sessions via "
         "--session-demo/--launch-demo; JSON API via --serve PORT)\n",
         TD_MODULE_VERSION);
  return 0;
}