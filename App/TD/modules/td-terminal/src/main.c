/* main.c — td-terminal: a minimal PTY terminal window for TD.
 *
 * A normal xdg-toplevel Wayland client: it spawns bash on a pty, feeds the
 * output into an 80x24 character grid and draws it with the shell's bitmap
 * font (wl_shm).  Keyboard input is mapped to bytes and written back to the
 * pty.  This is the smallest real GUI client for the TD desktop; scrollback,
 * tabs, mouse and full VT emulation are out of scope.
 *
 * Usage: td-terminal [--shell /bin/bash] [--cols 80] [--rows 24]
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include <wayland-client.h>

#include "td-error.h"
#include "td-widget.h"
#include "xdg-shell-client-protocol.h"

#define TERM_COLS_DEFAULT 80
#define TERM_ROWS_DEFAULT 24
#define CELL_W 6
#define CELL_H 13
#define MARGIN 8
#define BG 0xFF0E0E14u
#define FG 0xFFE8E8F0u
#define CURSOR 0xFFFF8A1Eu

struct term {
  struct wl_display *dpy;
  struct wl_compositor *compositor;
  struct wl_shm *shm;
  struct wl_seat *seat;
  struct wl_keyboard *keyboard;
  struct xdg_wm_base *wm;
  struct wl_surface *surface;
  struct xdg_surface *xs;
  struct xdg_toplevel *top;
  struct wl_buffer *buffer;
  uint32_t *px;
  int w, h;
  int configured;
  int running;
  int dirty;
  int released;
  int cols, rows;
  char grid[32][128];
  int cx, cy;
  int pty_fd;
  pid_t child;
  int shift;
};

static void fill(uint32_t *px, int w, int h, int x, int y, int rw, int rh,
                 uint32_t c) {
  for (int yy = y; yy < y + rh; yy++) {
    if (yy < 0 || yy >= h) {
      continue;
    }
    for (int xx = x; xx < x + rw; xx++) {
      if (xx >= 0 && xx < w) {
        px[(size_t)yy * (size_t)w + (size_t)xx] = c;
      }
    }
  }
}

static void tlog(const char *msg) {
  fprintf(stderr, "td-terminal: %s\n", msg);
  fflush(stderr);
}

static void draw(struct term *t) {
  if (t->px == NULL) {
    return;
  }
  fill(t->px, t->w, t->h, 0, 0, t->w, t->h, BG);
  for (int r = 0; r < t->rows; r++) {
    t->grid[r][t->cols] = '\0';
    (void)td_bitmap_text_draw((uint8_t *)t->px, t->w, t->h, t->w * 4,
                              MARGIN, MARGIN + r * CELL_H, t->grid[r], FG, 1);
  }
  int cxp = MARGIN + t->cx * CELL_W;
  int cyp = MARGIN + t->cy * CELL_H;
  fill(t->px, t->w, t->h, cxp, cyp, CELL_W - 1, CELL_H - 3, CURSOR);
  t->dirty = 0;
}

static void buffer_release(void *data, struct wl_buffer *b) {
  (void)b;
  ((struct term *)data)->released = 1;
}
static const struct wl_buffer_listener buffer_listener = {.release =
                                                              buffer_release};

static int make_buffer(struct term *t) {
  const char *rd = getenv("XDG_RUNTIME_DIR");
  char path[300];
  snprintf(path, sizeof(path), "%s/td-terminal-XXXXXX",
           rd != NULL ? rd : "/tmp");
  int fd = mkstemp(path);
  if (fd < 0) {
    return -1;
  }
  unlink(path);
  int stride = t->w * 4;
  if (ftruncate(fd, (off_t)stride * t->h) != 0) {
    close(fd);
    return -1;
  }
  t->px = mmap(NULL, (size_t)stride * t->h, PROT_READ | PROT_WRITE, MAP_SHARED,
               fd, 0);
  if (t->px == MAP_FAILED) {
    t->px = NULL;
    close(fd);
    return -1;
  }
  struct wl_shm_pool *pool = wl_shm_create_pool(t->shm, fd, stride * t->h);
  close(fd);
  if (pool == NULL) {
    return -1;
  }
  t->buffer = wl_shm_pool_create_buffer(pool, 0, t->w, t->h, stride,
                                        WL_SHM_FORMAT_ARGB8888);
  wl_shm_pool_destroy(pool);
  if (t->buffer == NULL) {
    return -1;
  }
  wl_buffer_add_listener(t->buffer, &buffer_listener, t);
  t->released = 1;
  return 0;
}

static void present(struct term *t) {
  if (!t->configured || t->buffer == NULL || !t->released) {
    return;
  }
  t->released = 0;
  draw(t);
  wl_surface_attach(t->surface, t->buffer, 0, 0);
  wl_surface_damage(t->surface, 0, 0, t->w, t->h);
  wl_surface_commit(t->surface);
}

static void grid_scroll(struct term *t) {
  for (int r = 1; r < t->rows; r++) {
    memcpy(t->grid[r - 1], t->grid[r], (size_t)t->cols);
  }
  memset(t->grid[t->rows - 1], ' ', (size_t)t->cols);
}

static void feed(struct term *t, const char *buf, size_t len) {
  for (size_t i = 0; i < len; i++) {
    unsigned char c = (unsigned char)buf[i];
    if (c == 0x1b) {
      /* Skip a CSI/OSC sequence up to its final byte. */
      i++;
      if (i < len && buf[i] == '[') {
        i++;
        while (i < len && (buf[i] < 0x40 || buf[i] > 0x7e)) {
          i++;
        }
      } else if (i < len && buf[i] == ']') {
        while (i < len && buf[i] != 0x07 && buf[i] != 0x1b) {
          i++;
        }
      }
      continue;
    }
    if (c == '\r') {
      t->cx = 0;
    } else if (c == '\n') {
      t->cy++;
    } else if (c == '\b') {
      if (t->cx > 0) {
        t->cx--;
      }
    } else if (c == '\t') {
      t->cx = (t->cx + 8) & ~7;
    } else if (c >= 0x20 && c < 0x7f) {
      if (t->cx >= t->cols) {
        t->cx = 0;
        t->cy++;
      }
      if (t->cy >= 0 && t->cy < t->rows) {
        t->grid[t->cy][t->cx] = (char)c;
      }
      t->cx++;
    }
    if (t->cy >= t->rows) {
      grid_scroll(t);
      t->cy = t->rows - 1;
    }
  }
  t->dirty = 1;
}

static void pt_write(struct term *t, const char *s) {
  if (t->pty_fd >= 0) {
    (void)write(t->pty_fd, s, strlen(s));
  }
}

static char key_char(uint32_t key, int shift) {
  static const char plain[] = "1234567890-=";
  static const char shifted[] = "!@#$%^&*()_+";
  if (key >= 2 && key <= 13) {
    return (shift ? shifted : plain)[key - 2];
  }
  static const char letters[] = "qwertyuiopasdfghjklzxcvbnm";
  static const uint32_t codes[] = {16, 17, 18, 19, 20, 21, 22, 23, 24, 25,
                                   30, 31, 32, 33, 34, 35, 36, 37, 38,
                                   44, 45, 46, 47, 48, 49, 50};
  for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
    if (codes[i] == key) {
      char c = letters[i];
      return shift ? (char)(c - 'a' + 'A') : c;
    }
  }
  switch (key) {
  case 28:
    return '\n';
  case 15:
    return '\t';
  case 57:
    return ' ';
  case 12:
    return shift ? '_' : '-';
  case 13:
    return shift ? '+' : '=';
  case 26:
    return shift ? ':' : ';';
  case 39:
    return shift ? '"' : '\'';
  case 51:
    return shift ? '|' : '\\';
  case 52:
    return shift ? '<' : ',';
  case 53:
    return shift ? '>' : '.';
  case 54:
    return shift ? '?' : '/';
  default:
    return 0;
  }
}

static const char *special_key(uint32_t key) {
  switch (key) {
  case 14:
    return "\x7f";   /* backspace */
  case 103:
    return "\x1b[A"; /* up */
  case 108:
    return "\x1b[B"; /* down */
  case 105:
    return "\x1b[D"; /* left */
  case 106:
    return "\x1b[C"; /* right */
  case 102:
    return "\x1b[H"; /* home */
  case 107:
    return "\x1b[F"; /* end */
  case 111:
    return "\x1b[3~"; /* delete */
  case 1:
    return "\x1b";    /* esc */
  default:
    return NULL;
  }
}

static void kb_keymap(void *data, struct wl_keyboard *kb, uint32_t format,
                      int32_t fd, uint32_t size) {
  (void)data;
  (void)kb;
  (void)format;
  (void)size;
  close(fd);
}
static void kb_enter(void *data, struct wl_keyboard *kb, uint32_t serial,
                     struct wl_surface *surface, struct wl_array *keys) {
  (void)data;
  (void)kb;
  (void)serial;
  (void)surface;
  (void)keys;
}
static void kb_leave(void *data, struct wl_keyboard *kb, uint32_t serial,
                     struct wl_surface *surface) {
  (void)data;
  (void)kb;
  (void)serial;
  (void)surface;
}
static void kb_modifiers(void *data, struct wl_keyboard *kb, uint32_t serial,
                         uint32_t dep, uint32_t lat, uint32_t lock, uint32_t grp) {
  (void)kb;
  (void)serial;
  (void)lat;
  (void)lock;
  (void)grp;
  struct term *t = data;
  t->shift = (dep & 1u) != 0;
}
static void kb_key(void *data, struct wl_keyboard *kb, uint32_t serial,
                   uint32_t time, uint32_t key, uint32_t state) {
  (void)kb;
  (void)serial;
  (void)time;
  if (state != 1) {
    return;
  }
  struct term *t = data;
  uint32_t code = key; /* wl_keyboard key is already an evdev code */
  const char *special = special_key(code);
  if (special != NULL) {
    pt_write(t, special);
    return;
  }
  char c = key_char(code, t->shift);
  if (c != 0) {
    char buf[2] = {c, 0};
    pt_write(t, buf);
  }
}
static const struct wl_keyboard_listener kb_listener = {
    .keymap = kb_keymap,
    .enter = kb_enter,
    .leave = kb_leave,
    .modifiers = kb_modifiers,
    .key = kb_key,
};

static void seat_caps(void *data, struct wl_seat *seat, uint32_t caps) {
  struct term *t = data;
  if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && t->keyboard == NULL) {
    t->keyboard = wl_seat_get_keyboard(seat);
    wl_keyboard_add_listener(t->keyboard, &kb_listener, t);
  }
}
static const struct wl_seat_listener seat_listener = {.capabilities =
                                                          seat_caps};

static void wm_ping(void *data, struct xdg_wm_base *wm, uint32_t serial) {
  (void)data;
  xdg_wm_base_pong(wm, serial);
}
static const struct xdg_wm_base_listener wm_listener = {.ping = wm_ping};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *iface, uint32_t version) {
  struct term *t = data;
  if (strcmp(iface, "wl_compositor") == 0) {
    t->compositor = wl_registry_bind(reg, name, &wl_compositor_interface,
                                     version < 4 ? version : 4);
  } else if (strcmp(iface, "wl_shm") == 0) {
    t->shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
  } else if (strcmp(iface, "wl_seat") == 0) {
    t->seat = wl_registry_bind(reg, name, &wl_seat_interface, version < 5 ? version : 5);
    wl_seat_add_listener(t->seat, &seat_listener, t);
  } else if (strcmp(iface, "xdg_wm_base") == 0) {
    t->wm = wl_registry_bind(reg, name, &xdg_wm_base_interface, 1);
    xdg_wm_base_add_listener(t->wm, &wm_listener, t);
  }
}
static void reg_remove(void *data, struct wl_registry *reg, uint32_t name) {
  (void)data;
  (void)reg;
  (void)name;
}
static const struct wl_registry_listener reg_listener = {.global = reg_global,
                                                         .global_remove =
                                                             reg_remove};

static void xs_configure(void *data, struct xdg_surface *xs, uint32_t serial) {
  struct term *t = data;
  tlog("xs configure");
  xdg_surface_ack_configure(xs, serial);
  tlog("acked configure");
  if (!t->configured && t->w > 0 && t->h > 0) {
    t->configured = 1;
    if (make_buffer(t) == 0) {
      present(t);
    }
  }
}
static const struct xdg_surface_listener xs_listener = {.configure =
                                                            xs_configure};

static void top_configure(void *data, struct xdg_toplevel *top, int32_t w,
                          int32_t h, struct wl_array *states) {
  (void)top;
  tlog("top configure");
  (void)states;
  struct term *t = data;
  if (w > 0 && h > 0) {
    t->w = w;
    t->h = h;
  }
}
static void top_close(void *data, struct xdg_toplevel *top) {
  (void)top;
  ((struct term *)data)->running = 0;
}
static const struct xdg_toplevel_listener top_listener = {
    .configure = top_configure, .close = top_close};

int main(int argc, char **argv) {
  const char *shell = "/bin/bash";
  int cols = TERM_COLS_DEFAULT;
  int rows = TERM_ROWS_DEFAULT;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--version") == 0) {
      printf("td-terminal 0.1.0\n");
      return 0;
    }
    if (strcmp(argv[i], "--shell") == 0 && i + 1 < argc) {
      shell = argv[++i];
    } else if (strcmp(argv[i], "--cols") == 0 && i + 1 < argc) {
      cols = atoi(argv[++i]);
    } else if (strcmp(argv[i], "--rows") == 0 && i + 1 < argc) {
      rows = atoi(argv[++i]);
    }
  }
  if (cols < 20 || cols > 127 || rows < 4 || rows > 31) {
    fprintf(stderr, "td-terminal: bad geometry\n");
    return 2;
  }

  struct term t;
  memset(&t, 0, sizeof(t));
  t.cols = cols;
  t.rows = rows;
  t.pty_fd = -1;
  for (int r = 0; r < rows; r++) {
    memset(t.grid[r], ' ', (size_t)cols);
  }
  t.w = MARGIN * 2 + cols * CELL_W;
  t.h = MARGIN * 2 + rows * CELL_H;

  t.dpy = wl_display_connect(NULL);
  if (t.dpy == NULL) {
    fprintf(stderr, "td-terminal: cannot connect to Wayland\n");
    return 1;
  }
  struct wl_registry *reg = wl_display_get_registry(t.dpy);
  wl_registry_add_listener(reg, &reg_listener, &t);
  if (wl_display_roundtrip(t.dpy) < 0 || t.compositor == NULL ||
      t.shm == NULL || t.wm == NULL) {
    fprintf(stderr, "td-terminal: missing compositor/shm/xdg-shell "
                    "(compositor=%p shm=%p wm=%p)\n",
            (void *)t.compositor, (void *)t.shm, (void *)t.wm);
    return 1;
  }
  tlog("globals bound");
  tlog("creating surface");
  t.surface = wl_compositor_create_surface(t.compositor);
  tlog("surface created");
  t.xs = xdg_wm_base_get_xdg_surface(t.wm, t.surface);
  tlog("xdg_surface created");
  xdg_surface_add_listener(t.xs, &xs_listener, &t);
  t.top = xdg_surface_get_toplevel(t.xs);
  tlog("toplevel created");
  xdg_toplevel_add_listener(t.top, &top_listener, &t);
  xdg_toplevel_set_title(t.top, "Terminal");
  xdg_toplevel_set_app_id(t.top, "th.tmos.TD.Terminal");
  xdg_toplevel_set_min_size(t.top, t.w, t.h);
  tlog("committing");
  wl_surface_commit(t.surface);
  tlog("committed");

  int master = posix_openpt(O_RDWR | O_NOCTTY);
  if (master < 0) {
    fprintf(stderr, "td-terminal: no pty: %s\n", strerror(errno));
    return 1;
  }
  fcntl(master, F_SETFD, FD_CLOEXEC);
  if (grantpt(master) != 0 || unlockpt(master) != 0) {
    fprintf(stderr, "td-terminal: pty setup failed\n");
    return 1;
  }
  char slave[256];
  snprintf(slave, sizeof(slave), "%s", ptsname(master));
  struct winsize ws = {.ws_row = (unsigned short)rows,
                       .ws_col = (unsigned short)cols,
                       .ws_xpixel = 0,
                       .ws_ypixel = 0};
  (void)ioctl(master, TIOCSWINSZ, &ws);
  pid_t pid = fork();
  if (pid == 0) {
    setsid();
    int s = open(slave, O_RDWR);
    if (s < 0) {
      _exit(127);
    }
    (void)ioctl(s, TIOCSCTTY, 0);
    dup2(s, STDIN_FILENO);
    dup2(s, STDOUT_FILENO);
    dup2(s, STDERR_FILENO);
    if (s > STDERR_FILENO) {
      close(s);
    }
    setenv("TERM", "vt100", 1);
    execl(shell, shell, "-i", (char *)NULL);
    _exit(127);
  }
  tlog("pty spawned");
  t.pty_fd = master;
  t.child = pid;
  int flags = fcntl(master, F_GETFL, 0);
  if (flags >= 0) {
    fcntl(master, F_SETFL, flags | O_NONBLOCK);
  }
  t.running = 1;
  tlog("entering loop");
  int wl_fd = wl_display_get_fd(t.dpy);

  while (t.running) {
    wl_display_flush(t.dpy);
    struct pollfd pfds[2] = {{.fd = wl_fd, .events = POLLIN},
                             {.fd = master, .events = POLLIN}};
    int pr = poll(pfds, 2, 50);
    if (pr > 0 && (pfds[0].revents & POLLIN)) {
      if (wl_display_dispatch(t.dpy) < 0) {
        break;
      }
    } else if (pr > 0 && (pfds[0].revents & (POLLHUP | POLLERR))) {
      break;
    } else if (wl_display_dispatch_pending(t.dpy) < 0) {
      break;
    }
    if (pr > 0 && (pfds[1].revents & POLLIN)) {
      char buf[1024];
      ssize_t n = read(master, buf, sizeof(buf));
      if (n > 0) {
        feed(&t, buf, (size_t)n);
      }
    }
    if (t.dirty && t.released) {
      present(&t);
    }
    int status = 0;
    if (t.child > 0 && waitpid(t.child, &status, WNOHANG) == t.child) {
      t.child = 0;
      feed(&t, "\n[process exited; press any key to close]\n", 44);
      /* Keep the window until the compositor closes it. */
    }
  }
  if (t.child > 0) {
    kill(t.child, SIGHUP);
  }
  if (t.buffer != NULL) {
    wl_buffer_destroy(t.buffer);
  }
  if (t.px != NULL) {
    munmap(t.px, (size_t)t.w * (size_t)t.h * 4u);
  }
  return 0;
}