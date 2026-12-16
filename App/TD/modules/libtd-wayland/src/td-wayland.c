/* td-wayland.c — libtd-wayland server core (phase M2).
 *
 * Owns a bare libwayland-server `wl_display` and integrates its event loop with
 * a libtd-core epoll loop.  libwayland runs its own epoll; adding that epoll fd
 * to the libtd-core loop (nested epoll) lets one reactor drive both.  When the
 * inner epoll is readable we call wl_event_loop_dispatch() to drain it and then
 * wl_display_flush_clients() to push replies.
 */
#include "td-wayland.h"

#include <errno.h>
#include <stdlib.h>
#include <sys/epoll.h>
#include <unistd.h>

#include <wayland-server.h>

#include "td-core.h"
#include "td-error.h"
#include "td-vkcomp.h"
#include "td-wl-internal.h"

TD_MODULE_DEFINE(td_wayland_module_info, TD_MODULE_NAME, TD_MODULE_VERSION,
                 TD_WAYLAND_ABI_VERSION)

int td_wayland_selftest(void) {
  if (td_module_guard(td_core_module_info(), TD_MODULE_ABI_MAGIC,
                      TD_CORE_ABI_VERSION) != TD_MODULE_OK) {
    return -1;
  }
  return 0;
}

td_wl_server *td_wl_server_create(void) {
  td_wl_server *srv = calloc(1, sizeof(*srv));
  if (srv == NULL) {
    return NULL;
  }
  srv->display = wl_display_create();
  if (srv->display == NULL) {
    free(srv);
    return NULL;
  }
  srv->wl_loop = wl_display_get_event_loop(srv->display);
  if (srv->wl_loop == NULL) {
    wl_display_destroy(srv->display);
    free(srv);
    return NULL;
  }
  srv->wl_fd = wl_event_loop_get_fd(srv->wl_loop);
  srv->loop = NULL;
  srv->keymap_fd = -1;
  srv->clipboard = td_clipboard_create();
  if (srv->clipboard == NULL) {
    wl_display_destroy(srv->display);
    free(srv);
    return NULL;
  }
  srv->seat.srv = srv;
  wl_list_init(&srv->seat.keyboards);
  wl_list_init(&srv->seat.pointers);
  wl_list_init(&srv->xdg_wm_bases);
  wl_list_init(&srv->decorations);
  wl_list_init(&srv->windows);
  wl_list_init(&srv->subsurfaces);
  wl_list_init(&srv->data_sources);
  wl_list_init(&srv->data_devices);
  wl_list_init(&srv->data_offers);
  wl_list_init(&srv->captures);
  wl_list_init(&srv->outputs);
  srv->next_output_id = 1;
  wl_list_init(&srv->xdg_outputs);
  wl_list_init(&srv->presentation_pending);
  wl_list_init(&srv->primary_sources);
  wl_list_init(&srv->primary_devices);
  wl_list_init(&srv->primary_offers);
  wl_list_init(&srv->activation_tokens);
  wl_list_init(&srv->issued_tokens);
  wl_list_init(&srv->activations);
  wl_list_init(&srv->pc_locks);
  wl_list_init(&srv->pc_confines);
  wl_list_init(&srv->rel_pointers);
  wl_list_init(&srv->layer_surfaces);
  srv->output_width = 1920;
  srv->output_refresh_mhz = 60000;
  srv->output_height = 1080;
  return srv;
}

/* libtd-core loop callback: drain the Wayland event loop, then flush replies. */
static void wayland_ready(td_loop *loop, int fd, uint32_t events, void *user) {
  (void)loop;
  (void)fd;
  (void)events;
  td_wl_server *srv = user;
  if (srv->wl_loop != NULL) {
    wl_event_loop_dispatch(srv->wl_loop, 0);
  }
  if (srv->display != NULL) {
    wl_display_flush_clients(srv->display);
  }
}

int td_wl_server_attach(td_wl_server *srv, td_loop *loop) {
  if (srv == NULL || loop == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->loop != NULL) {
    return TD_ERR_BUSY;
  }
  int rc = td_loop_add(loop, srv->wl_fd, EPOLLIN, wayland_ready, srv);
  if (rc != TD_OK) {
    return rc;
  }
  srv->loop = loop;
  return TD_OK;
}

void td_wl_server_detach(td_wl_server *srv) {
  if (srv == NULL || srv->loop == NULL) {
    return;
  }
  td_wl_captures_flush(srv);
  (void)td_loop_remove(srv->loop, srv->wl_fd);
  srv->loop = NULL;
}

int td_wl_server_add_socket(td_wl_server *srv, const char *name) {
  if (srv == NULL || srv->display == NULL || name == NULL || name[0] == '\0') {
    return TD_ERR_INVALID;
  }
  if (wl_display_add_socket(srv->display, name) != 0) {
    if (errno == EADDRINUSE || errno == EWOULDBLOCK || errno == EAGAIN) {
      return TD_ERR_BUSY; /* socket name already locked */
    }
    return TD_ERR_IO;
  }
  return TD_OK;
}

uint64_t td_wl_server_client_count(const td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return 0;
  }
  struct wl_list *clients = wl_display_get_client_list(srv->display);
  uint64_t n = 0;
  struct wl_client *c = NULL;
  wl_client_for_each(c, clients) {
    (void)c;
    n++;
  }
  return n;
}

int td_wl_server_dispatch(td_wl_server *srv) {
  if (srv == NULL || srv->wl_loop == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  wl_event_loop_dispatch(srv->wl_loop, 0);
  wl_display_flush_clients(srv->display);
  return TD_OK;
}

int td_wl_server_flush(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  wl_display_flush_clients(srv->display);
  return TD_OK;
}

struct wl_display *td_wl_server_display(td_wl_server *srv) {
  return srv != NULL ? srv->display : NULL;
}

void td_wl_server_destroy(td_wl_server *srv) {
  if (srv == NULL) {
    return;
  }
  td_wl_server_detach(srv);
  if (srv->vkcomp != NULL) {
    td_vkcomp_frame_free((td_vkcomp_frame *)srv->frame);
    srv->frame = NULL;
    td_vkcomp_destroy((td_vkcomp *)srv->vkcomp);
    srv->vkcomp = NULL;
  }
  if (srv->keymap_fd >= 0) {
    close(srv->keymap_fd);
    srv->keymap_fd = -1;
  }
  if (srv->clipboard != NULL) {
    td_clipboard_destroy(srv->clipboard);
    srv->clipboard = NULL;
  }
  if (srv->display != NULL) {
    wl_display_destroy_clients(srv->display);
    wl_display_destroy(srv->display);
    srv->display = NULL;
  }
  srv->wl_loop = NULL;
  srv->wl_fd = -1;
  free(srv);
}

int td_wl_server_set_output_geometry(td_wl_server *srv, int32_t width,
                                     int32_t height, uint32_t refresh_mhz) {
  if (srv == NULL || width <= 0 || height <= 0) {
    return TD_ERR_INVALID;
  }
  if (refresh_mhz == 0) {
    refresh_mhz = 60000;
  }
  srv->output_width = width;
  srv->output_height = height;
  srv->output_refresh_mhz = refresh_mhz;
  /* Keep the primary output's advertised mode in sync. */
  struct td_wl_output *o;
  wl_list_for_each(o, &srv->outputs, link) {
    o->width = width;
    o->height = height;
    o->refresh_mhz = refresh_mhz;
    break;
  }
  return TD_OK;
}

int td_wl_server_set_work_area(td_wl_server *srv, int32_t top, int32_t left,
                               int32_t right, int32_t bottom) {
  if (srv == NULL || top < 0 || left < 0 || right < 0 || bottom < 0) {
    return TD_ERR_INVALID;
  }
  srv->work_top = top;
  srv->work_left = left;
  srv->work_right = right;
  srv->work_bottom = bottom;
  return TD_OK;
}

void td_wl_server_work_area(const td_wl_server *srv, int32_t *top, int32_t *left,
                            int32_t *right, int32_t *bottom) {
  if (top != NULL) {
    *top = srv != NULL ? srv->work_top : 0;
  }
  if (left != NULL) {
    *left = srv != NULL ? srv->work_left : 0;
  }
  if (right != NULL) {
    *right = srv != NULL ? srv->work_right : 0;
  }
  if (bottom != NULL) {
    *bottom = srv != NULL ? srv->work_bottom : 0;
  }
}

td_clipboard *td_wl_server_clipboard(td_wl_server *srv) {
  return srv != NULL ? srv->clipboard : NULL;
}

int td_wl_server_clipboard_get(const td_wl_server *srv, int primary,
                               const char *mime, void *out, size_t cap,
                               size_t *out_len) {
  if (srv == NULL || srv->clipboard == NULL) {
    return TD_ERR_INVALID;
  }
  return td_clipboard_get(srv->clipboard, primary, mime, out, cap, out_len);
}

size_t td_wl_server_clipboard_mime_count(const td_wl_server *srv,
                                         int primary) {
  if (srv == NULL || srv->clipboard == NULL) {
    return 0;
  }
  return td_clipboard_mime_count(srv->clipboard, primary);
}
