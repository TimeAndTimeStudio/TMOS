/* td-wl-window.c — multi-window scene + keyboard focus for libtd-wayland.
 *
 * A committed xdg_toplevel becomes a "window": it is placed on the output with
 * a simple cascade policy and pushed on top of the stacking order.  Keyboard
 * focus follows the top-most window (initially, and on click-to-focus); the
 * top-most window under the cursor receives pointer events.
 *
 * This is a scene model + input routing: there is no GPU/CPU pixel compositing
 * and no real output yet, but the compositor can enumerate the windows and
 * their buffers via td_wl_server_window_info().
 */
#include "td-wl-internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-error.h"

static int client_same_window(struct td_wl_window *win,
                              struct wl_resource *res) {
  if (win == NULL || win->surface == NULL || win->surface->resource == NULL) {
    return 0;
  }
  return wl_resource_get_client(res) ==
         wl_resource_get_client(win->surface->resource);
}

int td_wl_window_visible(const struct td_wl_window *win) {
  if (win == NULL || win->srv == NULL) {
    return 0;
  }
  return win->mapped && win->surface != NULL &&
         win->workspace == (int)win->srv->active_workspace;
}

void td_wl_window_raise(struct td_wl_window *win) {
  if (win == NULL) {
    return;
  }
  wl_list_remove(&win->link);
  wl_list_insert(win->srv->windows.prev, &win->link);
}

void td_wl_focus_window(struct td_wl_server *srv, struct td_wl_window *win) {
  if (srv == NULL || srv->focused == win) {
    return;
  }
  struct td_wl_window *old = srv->focused;
  srv->focused = win;
  srv->focus_changes++;

  struct td_wl_keyboard *kb;
  wl_list_for_each(kb, &srv->seat.keyboards, link) {
    int should = client_same_window(win, kb->resource);
    if (should && !kb->focused) {
      if (win->surface != NULL && win->surface->resource != NULL) {
        uint32_t serial = wl_display_next_serial(srv->display);
        struct wl_array keys;
        wl_array_init(&keys);
        wl_keyboard_send_enter(kb->resource, serial, win->surface->resource,
                               &keys);
        wl_array_release(&keys);
      }
      kb->focused = 1;
    } else if (!should && kb->focused) {
      if (old != NULL && old->surface != NULL &&
          old->surface->resource != NULL) {
        uint32_t serial = wl_display_next_serial(srv->display);
        wl_keyboard_send_leave(kb->resource, serial, old->surface->resource);
      }
      kb->focused = 0;
    }
  }
}

void td_wl_window_on_commit(struct td_wl_surface *surf,
                            const struct td_wl_buffer *buf) {
  struct td_wl_xdg_surface *xdg = surf->xdg;
  if (xdg == NULL || xdg->toplevel == NULL) {
    return; /* only toplevels are placed as windows */
  }
  struct td_wl_server *srv = surf->srv;
  struct td_wl_window *win = surf->window;
  if (win == NULL) {
    win = calloc(1, sizeof(*win));
    if (win == NULL) {
      return;
    }
    win->srv = srv;
    win->surface = surf;
    win->workspace = (int)srv->active_workspace;
    /* Simple cascade inside the work area reserved by panels. */
    win->x = srv->work_left + 32 * (int32_t)(srv->windows_mapped % 8);
    win->y = srv->work_top + 32 * (int32_t)(srv->windows_mapped % 8);
    surf->window = win;
    wl_list_insert(srv->windows.prev, &win->link); /* top */
    srv->windows_mapped++;
  }
  win->width = buf->width;
  win->height = buf->height;
  win->buffer_kind = buf->kind;
  win->buffer_format = buf->format;
  win->mapped = 1;
  /* Retain the committed buffer so the compositor can still sample it after
   * the client's wl_buffer.release (the client may otherwise reuse or free it). */
  if (win->buffer != buf) {
    td_wl_buffer_ref((struct td_wl_buffer *)buf);
    td_wl_buffer_unref(win->buffer);
    win->buffer = (struct td_wl_buffer *)buf;
  }
  if (xdg->app_id[0] != '\0') {
    snprintf(win->app_id, sizeof(win->app_id), "%s", xdg->app_id);
  }
  if (xdg->title[0] != '\0') {
    snprintf(win->title, sizeof(win->title), "%s", xdg->title);
  }
  td_wl_window_raise(win);
  td_wl_focus_window(srv, win);
  printf("window: app=%s title=%s %dx%d\n", win->app_id, win->title,
         win->width, win->height);
  fflush(stdout);
}

void td_wl_window_on_surface_destroy(struct td_wl_surface *surf) {
  if (surf == NULL || surf->window == NULL) {
    return;
  }
  struct td_wl_window *win = surf->window;
  struct td_wl_server *srv = win->srv;
  surf->window = NULL;
  win->surface = NULL;
  wl_list_remove(&win->link);
  td_wl_buffer_unref(win->buffer);
  win->buffer = NULL;
  if (srv->focused == win) {
    srv->focused = NULL;
  }
  /* Any pointer that entered this surface must forget it. */
  struct td_wl_pointer *p;
  wl_list_for_each(p, &srv->seat.pointers, link) {
    if (p->entered == surf) {
      p->entered = NULL;
    }
  }
  free(win);
}

struct td_wl_window *td_wl_window_at_point(struct td_wl_server *srv, double x,
                                           double y) {
  if (srv == NULL) {
    return NULL;
  }
  struct td_wl_window *win;
  wl_list_for_each_reverse(win, &srv->windows, link) { /* top..bottom */
    if (!td_wl_window_visible(win)) {
      continue;
    }
    if (x >= win->x && x < win->x + win->width && y >= win->y &&
        y < win->y + win->height) {
      return win;
    }
  }
  return NULL;
}

/* ---------------------------------------------------------- public query */

static void fill_info(const struct td_wl_window *win, int focused,
                      td_wl_window_info *out) {
  memset(out, 0, sizeof(*out));
  out->x = win->x;
  out->y = win->y;
  out->width = win->width;
  out->height = win->height;
  out->mapped = win->mapped;
  out->focused = focused;
  out->buffer_kind = win->buffer_kind;
  out->format = win->buffer_format;
  out->workspace = win->workspace;
  out->visible = td_wl_window_visible(win);
  snprintf(out->app_id, sizeof(out->app_id), "%s", win->app_id);
  snprintf(out->title, sizeof(out->title), "%s", win->title);
}

uint64_t td_wl_server_window_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  struct td_wl_window *win;
  uint64_t n = 0;
  wl_list_for_each(win, (struct wl_list *)&srv->windows, link) {
    (void)win;
    n++;
  }
  return n;
}

int td_wl_server_window_surface_resource(const td_wl_server *srv,
                                         uint64_t index,
                                         struct wl_resource **out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  struct td_wl_window *win;
  uint64_t i = 0;
  wl_list_for_each(win, (struct wl_list *)&srv->windows, link) {
    if (i == index) {
      *out = win->surface != NULL ? win->surface->resource : NULL;
      return TD_OK;
    }
    i++;
  }
  return TD_ERR_NOTFOUND;
}

int td_wl_server_window_info(const td_wl_server *srv, uint64_t index,
                             td_wl_window_info *out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  struct td_wl_window *win;
  uint64_t i = 0;
  wl_list_for_each(win, (struct wl_list *)&srv->windows, link) {
    if (i == index) {
      fill_info(win, srv->focused == win, out);
      return TD_OK;
    }
    i++;
  }
  return TD_ERR_NOTFOUND;
}

static struct td_wl_window *window_by_index(td_wl_server *srv,
                                            uint64_t index) {
  if (srv == NULL) {
    return NULL;
  }
  struct td_wl_window *win;
  uint64_t i = 0;
  wl_list_for_each(win, &srv->windows, link) {
    if (i == index) {
      return win;
    }
    i++;
  }
  return NULL;
}

int td_wl_server_window_move(td_wl_server *srv, uint64_t index, int32_t x,
                             int32_t y) {
  struct td_wl_window *win = window_by_index(srv, index);
  if (win == NULL) {
    return TD_ERR_NOTFOUND;
  }
  win->x = x;
  win->y = y;
  return TD_OK;
}

int td_wl_server_window_raise(td_wl_server *srv, uint64_t index) {
  struct td_wl_window *win = window_by_index(srv, index);
  if (win == NULL) {
    return TD_ERR_NOTFOUND;
  }
  td_wl_window_raise(win);
  td_wl_focus_window(srv, win);
  return TD_OK;
}

int td_wl_server_window_request_size(td_wl_server *srv, uint64_t index,
                                     int32_t width, int32_t height) {
  struct td_wl_window *win = window_by_index(srv, index);
  if (win == NULL) {
    return TD_ERR_NOTFOUND;
  }
  if (win->surface == NULL || win->surface->xdg == NULL) {
    return TD_ERR_NOTFOUND;
  }
  return td_wl_xdg_request_size(win->surface->xdg, width, height);
}

uint64_t td_wl_server_window_configure_count(const td_wl_server *srv) {
  return srv != NULL ? srv->win_configures : 0;
}

int td_wl_server_last_window_configure(const td_wl_server *srv, int32_t *w,
                                       int32_t *h, uint32_t *serial) {
  if (srv == NULL || srv->win_configures == 0) {
    return TD_ERR_NOTFOUND;
  }
  if (w != NULL) {
    *w = srv->last_win_conf_w;
  }
  if (h != NULL) {
    *h = srv->last_win_conf_h;
  }
  if (serial != NULL) {
    *serial = srv->last_win_conf_serial;
  }
  return TD_OK;
}

int td_wl_server_window_at(const td_wl_server *srv, int32_t x, int32_t y,
                           td_wl_window_info *out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  struct td_wl_window *win =
      td_wl_window_at_point((struct td_wl_server *)srv, (double)x, (double)y);
  if (win == NULL) {
    return TD_ERR_NOTFOUND;
  }
  fill_info(win, srv->focused == win, out);
  return TD_OK;
}

uint32_t td_wl_server_active_workspace(const td_wl_server *srv) {
  return srv != NULL ? srv->active_workspace : 0;
}

uint64_t td_wl_server_visible_window_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  struct td_wl_window *win;
  uint64_t n = 0;
  wl_list_for_each(win, (struct wl_list *)&srv->windows, link) {
    if (td_wl_window_visible(win)) {
      n++;
    }
  }
  return n;
}

int td_wl_server_window_workspace(const td_wl_server *srv, uint64_t index,
                                  uint32_t *out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  struct td_wl_window *win;
  uint64_t i = 0;
  wl_list_for_each(win, (struct wl_list *)&srv->windows, link) {
    if (i == index) {
      *out = (uint32_t)win->workspace;
      return TD_OK;
    }
    i++;
  }
  return TD_ERR_NOTFOUND;
}

int td_wl_server_window_set_workspace(td_wl_server *srv, uint64_t index,
                                       uint32_t workspace) {
  if (srv == NULL || workspace >= TD_WL_MAX_WORKSPACES) {
    return TD_ERR_INVALID;
  }
  struct td_wl_window *win = window_by_index(srv, index);
  if (win == NULL) {
    return TD_ERR_NOTFOUND;
  }
  win->workspace = (int)workspace;
  if (srv->focused == win && !td_wl_window_visible(win)) {
    td_wl_focus_window(srv, NULL);
  }
  return TD_OK;
}

int td_wl_server_set_active_workspace(td_wl_server *srv, uint32_t index) {
  if (srv == NULL) {
    return TD_ERR_INVALID;
  }
  if (index >= TD_WL_MAX_WORKSPACES) {
    return TD_ERR_NOTFOUND;
  }
  srv->active_workspace = index;
  /* Keep focus inside what the user can actually see. */
  if (srv->focused != NULL && !td_wl_window_visible(srv->focused)) {
    struct td_wl_window *top = NULL;
    struct td_wl_window *win;
    wl_list_for_each_reverse(win, &srv->windows, link) {
      if (td_wl_window_visible(win)) {
        top = win;
        break;
      }
    }
    td_wl_focus_window(srv, top);
  }
  return TD_OK;
}

uint64_t td_wl_server_pointer_enter_count(const td_wl_server *srv) {
  return srv != NULL ? srv->pointer_enters : 0;
}

uint64_t td_wl_server_pointer_leave_count(const td_wl_server *srv) {
  return srv != NULL ? srv->pointer_leaves : 0;
}

uint64_t td_wl_server_focus_change_count(const td_wl_server *srv) {
  return srv != NULL ? srv->focus_changes : 0;
}
