/* td-tmt.c — headless VT screen model (parser + grid). */
#include "td-tmt.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

enum {
  ST_GROUND = 0,
  ST_ESC,
  ST_ESC_CHARSET,
  ST_CSI,
  ST_OSC,
  ST_OSC_ESC,
};

struct td_tmt_vt {
  int cols;
  int rows;
  td_tmt_cell *main_cells;
  td_tmt_cell *alt_cells;
  td_tmt_cell *cells;
  int cursor_row;
  int cursor_col;
  int saved_row;
  int saved_col;
  int cursor_visible;
  int alt;
  int mouse_mode;
  int sgr_mouse;
  int bracketed_paste;
  int wrap_enabled;
  int wrap_pending;
  uint16_t fg;
  uint16_t bg;
  uint8_t bold;
  uint8_t underline;
  uint8_t inverse;
  char title[TD_TMT_TITLE_MAX];
  char link[TD_TMT_LINK_MAX];
  char **history;
  int history_count;
  int history_cap;
  int state;
  int csi_private;
  int csi_params[8];
  int csi_nparams;
  int csi_digit;
  size_t osc_len;
  char osc[TD_TMT_LINK_MAX * 2];
  uint32_t utf8_cp;
  int utf8_need;
};

static void blank_cell(td_tmt_cell *c) {
  memset(c, 0, sizeof(*c));
  c->codepoint = ' ';
  c->width = 1;
  c->fg = TD_TMT_FG_DEFAULT;
  c->bg = TD_TMT_BG_DEFAULT;
}

static void clear_cells(td_tmt_cell *cells, int cols, int rows) {
  for (int i = 0; i < cols * rows; i++) {
    blank_cell(&cells[i]);
  }
}

static int cell_index(const td_tmt_vt *vt, int row, int col) {
  return row * vt->cols + col;
}

static int encode_utf8(uint32_t cp, char *out);
static int cells_row_text(const td_tmt_cell *row, int cols, char *out,
                          size_t cap);
static void history_push(td_tmt_vt *vt);

int td_tmt_codepoint_width(uint32_t cp) {
  if ((cp >= 0x0300 && cp <= 0x036f) || (cp >= 0x0483 && cp <= 0x0489) ||
      (cp >= 0x0591 && cp <= 0x05bd) || (cp >= 0x0610 && cp <= 0x061a) ||
      (cp >= 0x064b && cp <= 0x065f) || (cp >= 0x0e31 && cp <= 0x0e3a) ||
      (cp >= 0x0e47 && cp <= 0x0e4e) || (cp >= 0x1ab0 && cp <= 0x1aff) ||
      (cp >= 0x1dc0 && cp <= 0x1dff) || (cp >= 0x20d0 && cp <= 0x20ff) ||
      (cp >= 0xfe20 && cp <= 0xfe2f)) {
    return 0;
  }
  if ((cp >= 0x1100 && cp <= 0x115f) || cp == 0x2329 || cp == 0x232a ||
      (cp >= 0x2e80 && cp <= 0xa4cf) || (cp >= 0xac00 && cp <= 0xd7a3) ||
      (cp >= 0xf900 && cp <= 0xfaff) || (cp >= 0xfe10 && cp <= 0xfe19) ||
      (cp >= 0xfe30 && cp <= 0xfe6f) || (cp >= 0xff00 && cp <= 0xff60) ||
      (cp >= 0xffe0 && cp <= 0xffe6) || (cp >= 0x1f300 && cp <= 0x1faff) ||
      (cp >= 0x20000 && cp <= 0x3fffd)) {
    return 2;
  }
  return 1;
}

static void scroll_up(td_tmt_vt *vt) {
  size_t row_bytes = (size_t)vt->cols * sizeof(td_tmt_cell);
  history_push(vt);
  if (vt->rows > 1) {
    memmove(vt->cells, vt->cells + vt->cols,
            row_bytes * (size_t)(vt->rows - 1));
  }
  clear_cells(vt->cells + (vt->rows - 1) * vt->cols, vt->cols, 1);
}

static void scroll_down(td_tmt_vt *vt) {
  size_t row_bytes = (size_t)vt->cols * sizeof(td_tmt_cell);
  if (vt->rows > 1) {
    memmove(vt->cells + vt->cols, vt->cells,
            row_bytes * (size_t)(vt->rows - 1));
  }
  clear_cells(vt->cells, vt->cols, 1);
}

static void line_feed(td_tmt_vt *vt) {
  vt->wrap_pending = 0;
  if (vt->cursor_row + 1 >= vt->rows) {
    scroll_up(vt);
    vt->cursor_row = vt->rows - 1;
  } else {
    vt->cursor_row++;
  }
}

static void clear_row(td_tmt_vt *vt, int row, int from, int to) {
  if (row < 0 || row >= vt->rows) {
    return;
  }
  if (from < 0) {
    from = 0;
  }
  if (to >= vt->cols) {
    to = vt->cols - 1;
  }
  for (int c = from; c <= to; c++) {
    blank_cell(&vt->cells[cell_index(vt, row, c)]);
  }
}

static void emit_codepoint(td_tmt_vt *vt, uint32_t cp) {
  int width = td_tmt_codepoint_width(cp);
  if (width == 0) {
    return; /* combining marks are not attached yet */
  }
  if (width == 2 && vt->cols < 2) {
    width = 1;
  }
  if (vt->wrap_pending && vt->wrap_enabled) {
    vt->cursor_col = 0;
    line_feed(vt);
  }
  vt->wrap_pending = 0;
  if (vt->cursor_col + width > vt->cols) {
    vt->cursor_col = 0;
    line_feed(vt);
  }
  td_tmt_cell *cell = &vt->cells[cell_index(vt, vt->cursor_row, vt->cursor_col)];
  cell->codepoint = cp;
  cell->width = (uint8_t)width;
  cell->fg = vt->fg;
  cell->bg = vt->bg;
  cell->bold = vt->bold;
  cell->underline = vt->underline;
  cell->inverse = vt->inverse;
  if (width == 2) {
    td_tmt_cell *cont =
        &vt->cells[cell_index(vt, vt->cursor_row, vt->cursor_col + 1)];
    memset(cont, 0, sizeof(*cont));
    cont->width = 0;
    cont->fg = vt->fg;
    cont->bg = vt->bg;
  }
  vt->cursor_col += width;
  if (vt->cursor_col >= vt->cols) {
    vt->cursor_col = vt->cols - 1;
    vt->wrap_pending = 1;
  }
}

static void put_char(td_tmt_vt *vt, uint32_t cp) {
  if (vt->utf8_need > 0) {
    vt->utf8_cp = (vt->utf8_cp << 6) | (cp & 0x3F);
    vt->utf8_need--;
    if (vt->utf8_need == 0) {
      emit_codepoint(vt, vt->utf8_cp);
    }
    return;
  }
  unsigned char b = (unsigned char)cp;
  if (b < 0x80) {
    emit_codepoint(vt, b);
  } else if ((b & 0xE0) == 0xC0) {
    vt->utf8_cp = b & 0x1F;
    vt->utf8_need = 1;
  } else if ((b & 0xF0) == 0xE0) {
    vt->utf8_cp = b & 0x0F;
    vt->utf8_need = 2;
  } else if ((b & 0xF8) == 0xF0) {
    vt->utf8_cp = b & 0x07;
    vt->utf8_need = 3;
  }
}

static int param(const td_tmt_vt *vt, int index, int fallback) {
  if (index >= vt->csi_nparams) {
    return fallback;
  }
  return vt->csi_params[index] == 0 ? fallback : vt->csi_params[index];
}

static void sgr(td_tmt_vt *vt) {
  if (vt->csi_nparams == 0) {
    vt->fg = TD_TMT_FG_DEFAULT;
    vt->bg = TD_TMT_BG_DEFAULT;
    vt->bold = 0;
    vt->underline = 0;
    vt->inverse = 0;
    return;
  }
  for (int i = 0; i < vt->csi_nparams; i++) {
    int p = vt->csi_params[i];
    if (p == 0) {
      vt->fg = TD_TMT_FG_DEFAULT;
      vt->bg = TD_TMT_BG_DEFAULT;
      vt->bold = 0;
      vt->underline = 0;
      vt->inverse = 0;
    } else if (p == 1) {
      vt->bold = 1;
    } else if (p == 4) {
      vt->underline = 1;
    } else if (p == 7) {
      vt->inverse = 1;
    } else if (p == 22) {
      vt->bold = 0;
    } else if (p == 24) {
      vt->underline = 0;
    } else if (p == 27) {
      vt->inverse = 0;
    } else if (p >= 30 && p <= 37) {
      vt->fg = (uint16_t)(p - 30);
    } else if (p == 39) {
      vt->fg = TD_TMT_FG_DEFAULT;
    } else if (p >= 40 && p <= 47) {
      vt->bg = (uint16_t)(p - 40);
    } else if (p == 49) {
      vt->bg = TD_TMT_BG_DEFAULT;
    } else if (p >= 90 && p <= 97) {
      vt->fg = (uint16_t)(p - 90 + 8);
    } else if (p >= 100 && p <= 107) {
      vt->bg = (uint16_t)(p - 100 + 8);
    } else if (p == 38 || p == 48) {
      /* Extended colours are accepted and ignored; skip their arguments. */
      if (i + 1 < vt->csi_nparams && vt->csi_params[i + 1] == 5) {
        i += 2;
      } else if (i + 1 < vt->csi_nparams && vt->csi_params[i + 1] == 2) {
        i += 4;
      }
    }
  }
}

static void erase_display(td_tmt_vt *vt, int mode) {
  if (mode == 0) {
    clear_row(vt, vt->cursor_row, vt->cursor_col, vt->cols - 1);
    for (int r = vt->cursor_row + 1; r < vt->rows; r++) {
      clear_row(vt, r, 0, vt->cols - 1);
    }
  } else if (mode == 1) {
    for (int r = 0; r < vt->cursor_row; r++) {
      clear_row(vt, r, 0, vt->cols - 1);
    }
    clear_row(vt, vt->cursor_row, 0, vt->cursor_col);
  } else {
    clear_cells(vt->cells, vt->cols, vt->rows);
  }
}

static void erase_line(td_tmt_vt *vt, int mode) {
  if (mode == 0) {
    clear_row(vt, vt->cursor_row, vt->cursor_col, vt->cols - 1);
  } else if (mode == 1) {
    clear_row(vt, vt->cursor_row, 0, vt->cursor_col);
  } else {
    clear_row(vt, vt->cursor_row, 0, vt->cols - 1);
  }
}

static void set_mode(td_tmt_vt *vt, int enable) {
  if (!vt->csi_private) {
    return;
  }
  for (int i = 0; i < vt->csi_nparams; i++) {
    int p = vt->csi_params[i];
    switch (p) {
      case 7:
        vt->wrap_enabled = enable;
        break;
      case 25:
        vt->cursor_visible = enable;
        break;
      case 1000:
      case 1002:
      case 1003:
        vt->mouse_mode = enable ? p : 0;
        break;
      case 1006:
        vt->sgr_mouse = enable;
        break;
      case 2004:
        vt->bracketed_paste = enable;
        break;
      case 1048:
        if (enable) {
          vt->saved_row = vt->cursor_row;
          vt->saved_col = vt->cursor_col;
        } else {
          vt->cursor_row = vt->saved_row;
          vt->cursor_col = vt->saved_col;
        }
        break;
      case 47:
      case 1047:
      case 1049:
        if (enable && !vt->alt) {
          if (p == 1049) {
            vt->saved_row = vt->cursor_row;
            vt->saved_col = vt->cursor_col;
          }
          vt->alt = 1;
          vt->cells = vt->alt_cells;
          clear_cells(vt->alt_cells, vt->cols, vt->rows);
          vt->cursor_row = 0;
          vt->cursor_col = 0;
          vt->wrap_pending = 0;
        } else if (!enable && vt->alt) {
          vt->alt = 0;
          vt->cells = vt->main_cells;
          if (p == 1049) {
            vt->cursor_row = vt->saved_row;
            vt->cursor_col = vt->saved_col;
          }
          vt->wrap_pending = 0;
        }
        break;
      default:
        break;
    }
  }
}

static void csi_dispatch(td_tmt_vt *vt, char final) {
  int n = param(vt, 0, 1);
  switch (final) {
    case 'A':
      vt->cursor_row -= n;
      break;
    case 'B':
      vt->cursor_row += n;
      break;
    case 'C':
      vt->cursor_col += n;
      break;
    case 'D':
      vt->cursor_col -= n;
      break;
    case 'E':
      vt->cursor_row += n;
      vt->cursor_col = 0;
      break;
    case 'F':
      vt->cursor_row -= n;
      vt->cursor_col = 0;
      break;
    case 'G':
      vt->cursor_col = n - 1;
      break;
    case 'd':
      vt->cursor_row = n - 1;
      break;
    case 'H':
    case 'f':
      vt->cursor_row = param(vt, 0, 1) - 1;
      vt->cursor_col = param(vt, 1, 1) - 1;
      break;
    case 'J':
      erase_display(vt, param(vt, 0, 0));
      break;
    case 'K':
      erase_line(vt, param(vt, 0, 0));
      break;
    case 'm':
      sgr(vt);
      break;
    case 's':
      vt->saved_row = vt->cursor_row;
      vt->saved_col = vt->cursor_col;
      break;
    case 'u':
      vt->cursor_row = vt->saved_row;
      vt->cursor_col = vt->saved_col;
      break;
    case 'h':
      set_mode(vt, 1);
      break;
    case 'l':
      set_mode(vt, 0);
      break;
    default:
      break;
  }
  vt->wrap_pending = 0;
  if (vt->cursor_row < 0) {
    vt->cursor_row = 0;
  }
  if (vt->cursor_row >= vt->rows) {
    vt->cursor_row = vt->rows - 1;
  }
  if (vt->cursor_col < 0) {
    vt->cursor_col = 0;
  }
  if (vt->cursor_col >= vt->cols) {
    vt->cursor_col = vt->cols - 1;
  }
}

static void handle_osc(td_tmt_vt *vt) {
  vt->osc[vt->osc_len] = '\0';
  char *sep = strchr(vt->osc, ';');
  if (sep == NULL) {
    vt->osc_len = 0;
    return;
  }
  *sep = '\0';
  char *value = sep + 1;
  if (strcmp(vt->osc, "0") == 0 || strcmp(vt->osc, "2") == 0) {
    size_t n = strlen(value);
    if (n >= sizeof(vt->title)) {
      n = sizeof(vt->title) - 1;
    }
    memcpy(vt->title, value, n);
    vt->title[n] = '\0';
  } else if (strcmp(vt->osc, "8") == 0) {
    char *url = strchr(value, ';');
    if (url != NULL) {
      url++;
      if ((strncmp(url, "http://", 7) == 0 ||
           strncmp(url, "https://", 8) == 0) &&
          url[0] != '\0') {
        size_t n = strlen(url);
        if (n >= sizeof(vt->link)) {
          n = sizeof(vt->link) - 1;
        }
        memcpy(vt->link, url, n);
        vt->link[n] = '\0';
      } else if (url[0] == '\0') {
        vt->link[0] = '\0';
      }
    }
  }
  vt->osc_len = 0;
}

static void feed_byte(td_tmt_vt *vt, unsigned char b) {
  switch (vt->state) {
    case ST_GROUND:
      if (b == 0x1b) {
        vt->state = ST_ESC;
      } else if (b == '\r') {
        vt->cursor_col = 0;
        vt->wrap_pending = 0;
      } else if (b == '\n') {
        line_feed(vt);
      } else if (b == '\b') {
        if (vt->cursor_col > 0) {
          vt->cursor_col--;
        }
        vt->wrap_pending = 0;
      } else if (b == '\t') {
        int next = (vt->cursor_col / 8 + 1) * 8;
        vt->cursor_col = next < vt->cols ? next : vt->cols - 1;
        vt->wrap_pending = 0;
      } else if (b == 0x07) {
        /* bell: no audible model */
      } else if (b >= 0x20) {
        put_char(vt, b);
      }
      break;
    case ST_ESC:
      if (b == '[') {
        vt->state = ST_CSI;
        vt->csi_private = 0;
        vt->csi_nparams = 0;
        vt->csi_digit = 0;
        vt->csi_params[0] = 0;
      } else if (b == ']') {
        vt->state = ST_OSC;
        vt->osc_len = 0;
      } else if (b == '7') {
        vt->saved_row = vt->cursor_row;
        vt->saved_col = vt->cursor_col;
        vt->state = ST_GROUND;
      } else if (b == '8') {
        vt->cursor_row = vt->saved_row;
        vt->cursor_col = vt->saved_col;
        vt->state = ST_GROUND;
      } else if (b == 'D') {
        line_feed(vt);
        vt->state = ST_GROUND;
      } else if (b == 'M') {
        if (vt->cursor_row == 0) {
          scroll_down(vt);
        } else {
          vt->cursor_row--;
        }
        vt->state = ST_GROUND;
      } else if (b == 'E') {
        vt->cursor_col = 0;
        line_feed(vt);
        vt->state = ST_GROUND;
      } else if (b == 'c') {
        td_tmt_vt_reset(vt);
        vt->state = ST_GROUND;
      } else if (b == '(' || b == ')' || b == '*' || b == '+') {
        vt->state = ST_ESC_CHARSET;
      } else {
        vt->state = ST_GROUND;
      }
      break;
    case ST_ESC_CHARSET:
      vt->state = ST_GROUND;
      break;
    case ST_CSI:
      if (b == '?') {
        vt->csi_private = 1;
      } else if (b >= '0' && b <= '9') {
        if (vt->csi_nparams == 0) {
          vt->csi_nparams = 1;
        }
        int *p = &vt->csi_params[vt->csi_nparams - 1];
        if (*p < 100000) {
          *p = *p * 10 + (b - '0');
        }
        vt->csi_digit = 1;
      } else if (b == ';') {
        if (vt->csi_nparams < 8) {
          vt->csi_nparams++;
          vt->csi_params[vt->csi_nparams - 1] = 0;
        }
        vt->csi_digit = 0;
      } else if (b >= 0x40 && b <= 0x7e) {
        if (vt->csi_nparams == 0 && vt->csi_digit) {
          vt->csi_nparams = 1;
        }
        csi_dispatch(vt, (char)b);
        vt->state = ST_GROUND;
      }
      break;
    case ST_OSC:
      if (b == 0x07) {
        handle_osc(vt);
        vt->state = ST_GROUND;
      } else if (b == 0x1b) {
        vt->state = ST_OSC_ESC;
      } else if (vt->osc_len + 1 < sizeof(vt->osc)) {
        vt->osc[vt->osc_len++] = (char)b;
      }
      break;
    case ST_OSC_ESC:
      if (b == '\\') {
        handle_osc(vt);
        vt->state = ST_GROUND;
      } else {
        vt->state = ST_OSC;
      }
      break;
    default:
      vt->state = ST_GROUND;
      break;
  }
}

td_tmt_vt *td_tmt_vt_create(int cols, int rows) {
  if (cols <= 0 || rows <= 0 || cols > 1000 || rows > 1000) {
    return NULL;
  }
  td_tmt_vt *vt = calloc(1, sizeof(*vt));
  if (vt == NULL) {
    return NULL;
  }
  vt->cols = cols;
  vt->rows = rows;
  vt->main_cells = malloc((size_t)cols * (size_t)rows * sizeof(td_tmt_cell));
  vt->alt_cells = malloc((size_t)cols * (size_t)rows * sizeof(td_tmt_cell));
  if (vt->main_cells == NULL || vt->alt_cells == NULL) {
    free(vt->main_cells);
    free(vt->alt_cells);
    free(vt);
    return NULL;
  }
  vt->cells = vt->main_cells;
  td_tmt_vt_reset(vt);
  return vt;
}

void td_tmt_vt_destroy(td_tmt_vt *vt) {
  if (vt == NULL) {
    return;
  }
  for (int i = 0; i < vt->history_count; i++) {
    free(vt->history[i]);
  }
  free(vt->history);
  free(vt->main_cells);
  free(vt->alt_cells);
  free(vt);
}

static void history_clear(td_tmt_vt *vt) {
  for (int i = 0; i < vt->history_count; i++) {
    free(vt->history[i]);
  }
  free(vt->history);
  vt->history = NULL;
  vt->history_count = 0;
  vt->history_cap = 0;
}

void td_tmt_vt_reset(td_tmt_vt *vt) {
  if (vt == NULL) {
    return;
  }
  history_clear(vt);
  clear_cells(vt->main_cells, vt->cols, vt->rows);
  clear_cells(vt->alt_cells, vt->cols, vt->rows);
  vt->cells = vt->main_cells;
  vt->alt = 0;
  vt->cursor_row = 0;
  vt->cursor_col = 0;
  vt->saved_row = 0;
  vt->saved_col = 0;
  vt->cursor_visible = 1;
  vt->mouse_mode = 0;
  vt->sgr_mouse = 0;
  vt->bracketed_paste = 0;
  vt->wrap_enabled = 1;
  vt->wrap_pending = 0;
  vt->fg = TD_TMT_FG_DEFAULT;
  vt->bg = TD_TMT_BG_DEFAULT;
  vt->bold = 0;
  vt->underline = 0;
  vt->inverse = 0;
  vt->title[0] = '\0';
  vt->link[0] = '\0';
  vt->state = ST_GROUND;
  vt->csi_private = 0;
  vt->csi_nparams = 0;
  vt->csi_digit = 0;
  vt->osc_len = 0;
  vt->utf8_cp = 0;
  vt->utf8_need = 0;
}

void td_tmt_vt_feed(td_tmt_vt *vt, const char *data, size_t len) {
  if (vt == NULL || data == NULL) {
    return;
  }
  for (size_t i = 0; i < len; i++) {
    feed_byte(vt, (unsigned char)data[i]);
  }
}

int td_tmt_vt_resize(td_tmt_vt *vt, int cols, int rows) {
  if (vt == NULL || cols <= 0 || rows <= 0 || cols > 1000 || rows > 1000) {
    return TD_ERR_INVALID;
  }
  td_tmt_cell *main_new =
      malloc((size_t)cols * (size_t)rows * sizeof(td_tmt_cell));
  td_tmt_cell *alt_new =
      malloc((size_t)cols * (size_t)rows * sizeof(td_tmt_cell));
  if (main_new == NULL || alt_new == NULL) {
    free(main_new);
    free(alt_new);
    return TD_ERR_NOMEM;
  }
  clear_cells(main_new, cols, rows);
  clear_cells(alt_new, cols, rows);
  int copy_rows = rows < vt->rows ? rows : vt->rows;
  int copy_cols = cols < vt->cols ? cols : vt->cols;
  for (int r = 0; r < copy_rows; r++) {
    memcpy(main_new + (size_t)r * cols, vt->main_cells + (size_t)r * vt->cols,
           (size_t)copy_cols * sizeof(td_tmt_cell));
    memcpy(alt_new + (size_t)r * cols, vt->alt_cells + (size_t)r * vt->cols,
           (size_t)copy_cols * sizeof(td_tmt_cell));
  }
  free(vt->main_cells);
  free(vt->alt_cells);
  vt->main_cells = main_new;
  vt->alt_cells = alt_new;
  vt->cells = vt->alt ? alt_new : main_new;
  vt->cols = cols;
  vt->rows = rows;
  if (vt->cursor_row >= rows) {
    vt->cursor_row = rows - 1;
  }
  if (vt->cursor_col >= cols) {
    vt->cursor_col = cols - 1;
  }
  return TD_OK;
}

int td_tmt_vt_cols(const td_tmt_vt *vt) { return vt != NULL ? vt->cols : 0; }
int td_tmt_vt_rows(const td_tmt_vt *vt) { return vt != NULL ? vt->rows : 0; }

int td_tmt_vt_cursor_row(const td_tmt_vt *vt) {
  return vt != NULL ? vt->cursor_row : -1;
}

int td_tmt_vt_cursor_col(const td_tmt_vt *vt) {
  return vt != NULL ? vt->cursor_col : -1;
}

int td_tmt_vt_cursor_visible(const td_tmt_vt *vt) {
  return vt != NULL ? vt->cursor_visible : 0;
}

int td_tmt_vt_alt_screen(const td_tmt_vt *vt) {
  return vt != NULL ? vt->alt : 0;
}

int td_tmt_vt_mouse_mode(const td_tmt_vt *vt) {
  return vt != NULL ? vt->mouse_mode : 0;
}

int td_tmt_vt_sgr_mouse(const td_tmt_vt *vt) {
  return vt != NULL ? vt->sgr_mouse : 0;
}

int td_tmt_vt_bracketed_paste(const td_tmt_vt *vt) {
  return vt != NULL ? vt->bracketed_paste : 0;
}

const char *td_tmt_vt_title(const td_tmt_vt *vt) {
  return vt != NULL ? vt->title : "";
}

const char *td_tmt_vt_hyperlink(const td_tmt_vt *vt) {
  return vt != NULL ? vt->link : "";
}

const td_tmt_cell *td_tmt_vt_cell_at(const td_tmt_vt *vt, int row, int col) {
  if (vt == NULL || row < 0 || row >= vt->rows || col < 0 || col >= vt->cols) {
    return NULL;
  }
  return &vt->cells[cell_index(vt, row, col)];
}

static int encode_utf8(uint32_t cp, char *out) {
  if (cp < 0x80) {
    out[0] = (char)cp;
    return 1;
  }
  if (cp < 0x800) {
    out[0] = (char)(0xC0 | (cp >> 6));
    out[1] = (char)(0x80 | (cp & 0x3F));
    return 2;
  }
  if (cp < 0x10000) {
    out[0] = (char)(0xE0 | (cp >> 12));
    out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
  }
  out[0] = (char)(0xF0 | (cp >> 18));
  out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
  out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
  out[3] = (char)(0x80 | (cp & 0x3F));
  return 4;
}

static int cells_row_text(const td_tmt_cell *row, int cols, char *out,
                          size_t cap) {
  int last = -1;
  for (int c = 0; c < cols; c++) {
    if (row[c].codepoint != ' ' || row[c].width != 1) {
      last = c;
    }
  }
  size_t used = 0;
  for (int c = 0; c <= last; c++) {
    if (row[c].width == 0) {
      continue;
    }
    char tmp[4];
    int n = encode_utf8(row[c].codepoint, tmp);
    if (used + (size_t)n + 1 > cap) {
      out[used] = '\0';
      return TD_ERR_NOMEM;
    }
    memcpy(out + used, tmp, (size_t)n);
    used += (size_t)n;
  }
  out[used] = '\0';
  return (int)used;
}

static void history_push(td_tmt_vt *vt) {
  if (vt->alt || vt->rows <= 0) {
    return;
  }
  size_t cap = (size_t)vt->cols * 4 + 1;
  char *line = malloc(cap);
  if (line == NULL) {
    return;
  }
  if (cells_row_text(vt->cells, vt->cols, line, cap) < 0) {
    line[0] = '\0';
  }
  if (vt->history_count == vt->history_cap) {
    if (vt->history_cap < TD_TMT_HISTORY_MAX) {
      int next = vt->history_cap == 0 ? 64 : vt->history_cap * 2;
      if (next > TD_TMT_HISTORY_MAX) {
        next = TD_TMT_HISTORY_MAX;
      }
      char **grown = realloc(vt->history, (size_t)next * sizeof(char *));
      if (grown == NULL) {
        free(line);
        return;
      }
      vt->history = grown;
      vt->history_cap = next;
    } else {
      free(vt->history[0]);
      memmove(vt->history, vt->history + 1,
              (size_t)(vt->history_count - 1) * sizeof(char *));
      vt->history_count--;
    }
  }
  vt->history[vt->history_count++] = line;
}

int td_tmt_vt_row_text(const td_tmt_vt *vt, int row, char *out, size_t cap) {
  if (vt == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  if (row < 0 || row >= vt->rows) {
    return TD_ERR_INVALID;
  }
  return cells_row_text(&vt->cells[cell_index(vt, row, 0)], vt->cols, out,
                        cap);
}
int td_tmt_vt_history_count(const td_tmt_vt *vt) {
  return vt != NULL ? vt->history_count : 0;
}

int td_tmt_vt_history_row_text(const td_tmt_vt *vt, int index, char *out,
                               size_t cap) {
  if (vt == NULL || out == NULL || cap == 0 || index < 0 ||
      index >= vt->history_count) {
    return TD_ERR_INVALID;
  }
  size_t n = strlen(vt->history[index]);
  if (n + 1 > cap) {
    return TD_ERR_NOMEM;
  }
  memcpy(out, vt->history[index], n + 1);
  return (int)n;
}

int td_tmt_vt_selection_text(const td_tmt_vt *vt, int row1, int col1,
                             int row2, int col2, char *out, size_t cap) {
  if (vt == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  if (row1 > row2 || (row1 == row2 && col1 > col2)) {
    int tr = row1;
    int tc = col1;
    row1 = row2;
    col1 = col2;
    row2 = tr;
    col2 = tc;
  }
  if (row1 < 0 || row2 >= vt->rows || col1 < 0 || col1 >= vt->cols ||
      col2 < 0 || col2 >= vt->cols) {
    return TD_ERR_INVALID;
  }
  size_t used = 0;
  for (int r = row1; r <= row2; r++) {
    int from = r == row1 ? col1 : 0;
    int to = r == row2 ? col2 : vt->cols - 1;
    int last = from - 1;
    for (int c = from; c <= to; c++) {
      const td_tmt_cell *cell = &vt->cells[cell_index(vt, r, c)];
      if (cell->codepoint != ' ' || cell->width != 1) {
        last = c;
      }
    }
    if (r > row1) {
      if (used + 1 >= cap) {
        out[used] = '\0';
        return TD_ERR_NOMEM;
      }
      out[used++] = '\n';
    }
    for (int c = from; c <= last; c++) {
      const td_tmt_cell *cell = &vt->cells[cell_index(vt, r, c)];
      if (cell->width == 0) {
        continue;
      }
      char tmp[4];
      int n = encode_utf8(cell->codepoint, tmp);
      if (used + (size_t)n + 1 > cap) {
        out[used] = '\0';
        return TD_ERR_NOMEM;
      }
      memcpy(out + used, tmp, (size_t)n);
      used += (size_t)n;
    }
  }
  out[used] = '\0';
  return (int)used;
}

/* ------------------------------------------------------------------ */
/* PTY session                                                        */

struct td_tmt_pty {
  int master;
  pid_t pid;
  int reaped;
  int status;
};

static void set_winsize(int fd, int cols, int rows) {
  struct winsize ws;
  memset(&ws, 0, sizeof(ws));
  ws.ws_col = (unsigned short)cols;
  ws.ws_row = (unsigned short)rows;
  ioctl(fd, TIOCSWINSZ, &ws);
}

td_tmt_pty *td_tmt_pty_spawn(const char *cwd, char *const argv[], int cols,
                             int rows, char *err, size_t errcap) {
  if (argv == NULL || argv[0] == NULL || cols <= 0 || rows <= 0) {
    return NULL;
  }
  int master = posix_openpt(O_RDWR | O_NOCTTY);
  if (master < 0) {
    if (err != NULL && errcap > 0) {
      snprintf(err, errcap, "posix_openpt: %s", strerror(errno));
    }
    return NULL;
  }
  fcntl(master, F_SETFD, FD_CLOEXEC);
  if (grantpt(master) != 0 || unlockpt(master) != 0) {
    if (err != NULL && errcap > 0) {
      snprintf(err, errcap, "grantpt/unlockpt: %s", strerror(errno));
    }
    close(master);
    return NULL;
  }
  char *slave_name = ptsname(master);
  if (slave_name == NULL) {
    if (err != NULL && errcap > 0) {
      snprintf(err, errcap, "ptsname failed");
    }
    close(master);
    return NULL;
  }
  char name_buf[256];
  snprintf(name_buf, sizeof(name_buf), "%s", slave_name);
  set_winsize(master, cols, rows);

  pid_t pid = fork();
  if (pid < 0) {
    if (err != NULL && errcap > 0) {
      snprintf(err, errcap, "fork: %s", strerror(errno));
    }
    close(master);
    return NULL;
  }
  if (pid == 0) {
    setsid();
    int slave = open(name_buf, O_RDWR);
    if (slave < 0) {
      _exit(127);
    }
    ioctl(slave, TIOCSCTTY, 0);
    dup2(slave, STDIN_FILENO);
    dup2(slave, STDOUT_FILENO);
    dup2(slave, STDERR_FILENO);
    if (slave > STDERR_FILENO) {
      close(slave);
    }
    if (cwd != NULL && cwd[0] != '\0' && chdir(cwd) != 0) {
      _exit(127);
    }
    execvp(argv[0], argv);
    _exit(127);
  }

  td_tmt_pty *pty = calloc(1, sizeof(*pty));
  if (pty == NULL) {
    close(master);
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    return NULL;
  }
  pty->master = master;
  pty->pid = pid;
  return pty;
}

ssize_t td_tmt_pty_read(td_tmt_pty *pty, void *buf, size_t cap) {
  if (pty == NULL || buf == NULL || cap == 0) {
    return -1;
  }
  for (;;) {
    ssize_t r = read(pty->master, buf, cap);
    if (r >= 0) {
      return r;
    }
    if (errno == EIO) {
      return 0; /* slave side closed */
    }
    if (errno == EINTR) {
      continue;
    }
    return -1;
  }
}

ssize_t td_tmt_pty_write(td_tmt_pty *pty, const void *buf, size_t len) {
  if (pty == NULL || buf == NULL) {
    return -1;
  }
  size_t done = 0;
  while (done < len) {
    ssize_t w = write(pty->master, (const char *)buf + done, len - done);
    if (w < 0) {
      if (errno == EINTR) {
        continue;
      }
      return -1;
    }
    done += (size_t)w;
  }
  return (ssize_t)done;
}

int td_tmt_pty_fd(const td_tmt_pty *pty) {
  return pty != NULL ? pty->master : -1;
}

int td_tmt_pty_pid(const td_tmt_pty *pty) {
  return pty != NULL ? (int)pty->pid : -1;
}

int td_tmt_pty_resize(td_tmt_pty *pty, int cols, int rows) {
  if (pty == NULL || cols <= 0 || rows <= 0) {
    return TD_ERR_INVALID;
  }
  set_winsize(pty->master, cols, rows);
  return TD_OK;
}

int td_tmt_pty_poll(td_tmt_pty *pty, int *exited, int *exit_status) {
  if (pty == NULL) {
    return TD_ERR_INVALID;
  }
  if (!pty->reaped) {
    pid_t w = waitpid(pty->pid, &pty->status, WNOHANG);
    if (w == pty->pid) {
      pty->reaped = 1;
    } else if (w < 0 && errno != EINTR) {
      pty->status = 0;
      pty->reaped = 1;
    }
  }
  if (exited != NULL) {
    *exited = pty->reaped;
  }
  if (pty->reaped && exit_status != NULL) {
    *exit_status = WIFEXITED(pty->status) ? WEXITSTATUS(pty->status) : -1;
  }
  return TD_OK;
}

int td_tmt_pty_wait(td_tmt_pty *pty, unsigned timeout_ms, int *exit_status) {
  if (pty == NULL) {
    return TD_ERR_INVALID;
  }
  unsigned waited = 0;
  for (;;) {
    if (!pty->reaped) {
      pid_t w = waitpid(pty->pid, &pty->status, WNOHANG);
      if (w == pty->pid) {
        pty->reaped = 1;
      } else if (w < 0 && errno != EINTR) {
        pty->status = 0;
        pty->reaped = 1;
      }
    }
    if (pty->reaped) {
      break;
    }
    if (timeout_ms != 0 && waited >= timeout_ms) {
      kill(pty->pid, SIGKILL);
      while (waitpid(pty->pid, &pty->status, 0) < 0 && errno == EINTR) {
      }
      pty->reaped = 1;
      if (exit_status != NULL) {
        *exit_status = -1;
      }
      return TD_OK;
    }
    poll(NULL, 0, 10);
    waited += 10;
  }
  if (exit_status != NULL) {
    *exit_status = WIFEXITED(pty->status) ? WEXITSTATUS(pty->status) : -1;
  }
  return TD_OK;
}

void td_tmt_pty_close(td_tmt_pty *pty) {
  if (pty == NULL) {
    return;
  }
  if (pty->master >= 0) {
    close(pty->master);
    pty->master = -1;
  }
  if (!pty->reaped) {
    kill(pty->pid, SIGKILL);
    while (waitpid(pty->pid, &pty->status, 0) < 0 && errno == EINTR) {
    }
    pty->reaped = 1;
  }
  free(pty);
}
