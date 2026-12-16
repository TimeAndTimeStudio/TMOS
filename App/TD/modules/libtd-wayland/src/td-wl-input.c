/* td-wl-input.c — wl_seat / wl_output for libtd-wayland (phase M2).
 *
 * Implements the input globals a client needs:
 *
 *   wl_seat (v5)  -> wl_keyboard, wl_pointer, wl_touch
 *   wl_output (v4) -> geometry + one current/preferred mode + scale
 *
 * Only the wl_seat "get_*"/release requests are handled; the keyboard/pointer
 * objects are event sinks.  Real device events are not wired yet — the
 * compositor's libtd-input glue calls td_wl_server_seat_key() /
 * td_wl_server_seat_pointer_motion() / td_wl_server_seat_pointer_button().
 * Once a toplevel is mapped (td-wl-window.c) input is focus-routed: keys go to
 * the focused window's client and pointer events to the client whose window is
 * under the cursor.  With no mapped windows input is broadcast to every object
 * (kept for the plain seat/output fixture).
 *
 * Each keyboard gets the shared XKB_V1 keymap (a small real keymap string) over
 * a private memfd-style fd created once and kept for the server's lifetime.
 */
#include "td-wl-internal.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <time.h>

#include "td-error.h"

static void input_touch(struct td_wl_server *srv) {
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
    srv->last_input_ns =
        (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
  }
}

/* --------------------------------------------------------------- keymap */

static const char TD_KEYMAP_XKB[] =
    "xkb_keymap {\n"
    "xkb_keycodes { include \"evdev+aliases(qwerty)\" };\n"
    "xkb_types { include \"complete\" };\n"
    "xkb_compat { include \"complete\" };\n"
    "xkb_symbols { include \"pc+us+inet(evdev)\" };\n"
    "xkb_geometry { include \"pc(pc105)\" };\n"
    "};\n";

static int ensure_keymap(struct td_wl_server *srv) {
  if (srv->keymap_fd >= 0) {
    return TD_OK;
  }
  const char *rd = getenv("XDG_RUNTIME_DIR");
  char path[256];
  int n = snprintf(path, sizeof(path), "%s/td-keymap-XXXXXX",
                   rd != NULL ? rd : "/tmp");
  if (n <= 0 || (size_t)n >= sizeof(path)) {
    return TD_ERR_IO;
  }
  int fd = mkstemp(path);
  if (fd < 0) {
    return TD_ERR_IO;
  }
  unlink(path);
  size_t len = sizeof(TD_KEYMAP_XKB) - 1;
  size_t off = 0;
  while (off < len) {
    ssize_t w = write(fd, TD_KEYMAP_XKB + off, len - off);
    if (w < 0) {
      if (errno == EINTR) {
        continue;
      }
      close(fd);
      return TD_ERR_IO;
    }
    off += (size_t)w;
  }
  if (lseek(fd, 0, SEEK_SET) < 0) {
    close(fd);
    return TD_ERR_IO;
  }
  srv->keymap_fd = fd;
  srv->keymap_size = len;
  return TD_OK;
}

/* -------------------------------------------------------------- keyboard */

static void keyboard_resource_destroy(struct wl_resource *res) {
  struct td_wl_keyboard *kb = wl_resource_get_user_data(res);
  if (kb == NULL) {
    return;
  }
  wl_list_remove(&kb->link);
  free(kb);
}

static void keyboard_release(struct wl_client *client,
                             struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static const struct wl_keyboard_interface keyboard_impl = {
    .release = keyboard_release,
};

/* --------------------------------------------------------------- pointer */

static void pointer_resource_destroy(struct wl_resource *res) {
  struct td_wl_pointer *p = wl_resource_get_user_data(res);
  if (p == NULL) {
    return;
  }
  wl_list_remove(&p->link);
  free(p);
}

static void pointer_set_cursor(struct wl_client *client, struct wl_resource *res,
                               uint32_t serial, struct wl_resource *surface,
                               int32_t hotspot_x, int32_t hotspot_y) {
  (void)client;
  (void)res;
  (void)serial;
  (void)surface;
  (void)hotspot_x;
  (void)hotspot_y;
}

static void pointer_release(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static const struct wl_pointer_interface pointer_impl = {
    .set_cursor = pointer_set_cursor,
    .release = pointer_release,
};

/* ------------------------------------------------------------------ seat */

static void seat_get_keyboard(struct wl_client *client, struct wl_resource *res,
                              uint32_t id) {
  struct td_wl_seat *seat = wl_resource_get_user_data(res);
  struct td_wl_server *srv = seat->srv;
  if ((srv->seat_caps & WL_SEAT_CAPABILITY_KEYBOARD) == 0) {
    wl_resource_post_error(res, WL_SEAT_ERROR_MISSING_CAPABILITY,
                           "wl_seat has no keyboard capability");
    return;
  }
  int ver = wl_resource_get_version(res);
  struct wl_resource *kres =
      wl_resource_create(client, &wl_keyboard_interface, ver, id);
  if (kres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  struct td_wl_keyboard *kb = calloc(1, sizeof(*kb));
  if (kb == NULL) {
    wl_resource_destroy(kres);
    wl_client_post_no_memory(client);
    return;
  }
  kb->resource = kres;
  kb->seat = seat;
  wl_list_insert(&seat->keyboards, &kb->link);
  wl_resource_set_implementation(kres, &keyboard_impl, kb,
                                 keyboard_resource_destroy);

  if (ensure_keymap(srv) == TD_OK) {
    wl_keyboard_send_keymap(kres, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1,
                            srv->keymap_fd, (uint32_t)srv->keymap_size);
  }
  if (ver >= 4) {
    wl_keyboard_send_repeat_info(kres, 25, 600);
  }
}

static void seat_get_pointer(struct wl_client *client, struct wl_resource *res,
                             uint32_t id) {
  struct td_wl_seat *seat = wl_resource_get_user_data(res);
  struct td_wl_server *srv = seat->srv;
  if ((srv->seat_caps & WL_SEAT_CAPABILITY_POINTER) == 0) {
    wl_resource_post_error(res, WL_SEAT_ERROR_MISSING_CAPABILITY,
                           "wl_seat has no pointer capability");
    return;
  }
  struct wl_resource *pres = wl_resource_create(
      client, &wl_pointer_interface, wl_resource_get_version(res), id);
  if (pres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  struct td_wl_pointer *p = calloc(1, sizeof(*p));
  if (p == NULL) {
    wl_resource_destroy(pres);
    wl_client_post_no_memory(client);
    return;
  }
  p->resource = pres;
  p->seat = seat;
  wl_list_insert(&seat->pointers, &p->link);
  wl_resource_set_implementation(pres, &pointer_impl, p,
                                 pointer_resource_destroy);
}

static void seat_get_touch(struct wl_client *client, struct wl_resource *res,
                           uint32_t id) {
  (void)client;
  (void)id;
  wl_resource_post_error(res, WL_SEAT_ERROR_MISSING_CAPABILITY,
                         "wl_seat has no touch capability");
}

static void seat_release(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static const struct wl_seat_interface seat_impl = {
    .get_pointer = seat_get_pointer,
    .get_keyboard = seat_get_keyboard,
    .get_touch = seat_get_touch,
    .release = seat_release,
};

static void bind_seat(struct wl_client *client, void *data, uint32_t version,
                      uint32_t id) {
  struct td_wl_server *srv = data;
  uint32_t ver = version > 5 ? 5 : version;
  struct wl_resource *res =
      wl_resource_create(client, &wl_seat_interface, (int)ver, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &seat_impl, &srv->seat, NULL);
  wl_seat_send_capabilities(res, srv->seat_caps);
  if (ver >= 2) {
    wl_seat_send_name(res, "td-seat0");
  }
}

/* ---------------------------------------------------------------- output */

static void output_resource_destroy(struct wl_resource *res) {
  (void)res;
}

static void output_release(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static const struct wl_output_interface output_impl = {
    .release = output_release,
};

static void bind_output(struct wl_client *client, void *data, uint32_t version,
                        uint32_t id) {
  struct td_wl_output *o = data;
  uint32_t ver = version > 4 ? 4 : version;
  struct wl_resource *res =
      wl_resource_create(client, &wl_output_interface, (int)ver, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &output_impl, o,
                                 output_resource_destroy);
  int32_t w = o != NULL && o->width > 0 ? o->width : TD_WL_OUTPUT_WIDTH;
  int32_t h = o != NULL && o->height > 0 ? o->height : TD_WL_OUTPUT_HEIGHT;
  uint32_t refresh =
      o != NULL && o->refresh_mhz > 0 ? o->refresh_mhz : 60000;
  wl_output_send_geometry(res, o != NULL ? o->x : 0, o != NULL ? o->y : 0, 300,
                          200, WL_OUTPUT_SUBPIXEL_UNKNOWN, "TD", "Virtual",
                          WL_OUTPUT_TRANSFORM_NORMAL);
  wl_output_send_mode(res,
                      WL_OUTPUT_MODE_CURRENT | WL_OUTPUT_MODE_PREFERRED, w, h,
                      (int32_t)refresh);
  if (ver >= 2) {
    wl_output_send_scale(res, 1);
    wl_output_send_done(res);
  }
  if (ver >= 4) {
    wl_output_send_name(res,
                        o != NULL && o->name[0] != '\0' ? o->name
                                                         : TD_WL_OUTPUT_NAME);
    wl_output_send_description(
        res, o != NULL && o->description[0] != '\0' ? o->description
                                                      : TD_WL_OUTPUT_DESCRIPTION);
  }
}

/* --------------------------------------------------------------- install */

int td_wl_server_install_seat(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->seat_installed) {
    return TD_ERR_BUSY;
  }
  srv->seat_caps = WL_SEAT_CAPABILITY_KEYBOARD | WL_SEAT_CAPABILITY_POINTER;
  srv->seat_global =
      wl_global_create(srv->display, &wl_seat_interface, 5, srv, bind_seat);
  if (srv->seat_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->seat_installed = 1;
  return TD_OK;
}

static struct td_wl_output *output_alloc(struct td_wl_server *srv,
                                         const char *name, int32_t x, int32_t y,
                                         int32_t w, int32_t h,
                                         uint32_t refresh_mhz) {
  struct td_wl_output *o = calloc(1, sizeof(*o));
  if (o == NULL) {
    return NULL;
  }
  o->srv = srv;
  o->id = srv->next_output_id++;
  snprintf(o->name, sizeof(o->name), "%s",
           name != NULL && name[0] != '\0' ? name : TD_WL_OUTPUT_NAME);
  snprintf(o->description, sizeof(o->description),
           "TD virtual output %s", o->name);
  o->x = x;
  o->y = y;
  o->width = w > 0 ? w : TD_WL_OUTPUT_WIDTH;
  o->height = h > 0 ? h : TD_WL_OUTPUT_HEIGHT;
  o->refresh_mhz = refresh_mhz > 0 ? refresh_mhz : 60000;
  o->global = wl_global_create(srv->display, &wl_output_interface, 4, o,
                               bind_output);
  if (o->global == NULL) {
    free(o);
    return NULL;
  }
  wl_list_init(&o->link);
  wl_list_insert(srv->outputs.prev, &o->link);
  return o;
}

int td_wl_server_install_output(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->output_installed) {
    return TD_ERR_BUSY;
  }
  int32_t w = srv->output_width > 0 ? srv->output_width : TD_WL_OUTPUT_WIDTH;
  int32_t h = srv->output_height > 0 ? srv->output_height : TD_WL_OUTPUT_HEIGHT;
  struct td_wl_output *o =
      output_alloc(srv, TD_WL_OUTPUT_NAME, 0, 0, w, h, srv->output_refresh_mhz);
  if (o == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->output_global = o->global;
  srv->output_installed = 1;
  return TD_OK;
}

int td_wl_server_add_output(td_wl_server *srv, const char *name, int32_t x,
                            int32_t y, int32_t width, int32_t height,
                            uint32_t refresh_mhz, uint32_t *id_out) {
  if (srv == NULL || srv->display == NULL || width <= 0 || height <= 0) {
    return TD_ERR_INVALID;
  }
  struct td_wl_output *o =
      output_alloc(srv, name, x, y, width, height, refresh_mhz);
  if (o == NULL) {
    return TD_ERR_NOMEM;
  }
  if (id_out != NULL) {
    *id_out = o->id;
  }
  return TD_OK;
}

int td_wl_server_remove_output(td_wl_server *srv, uint32_t id) {
  if (srv == NULL) {
    return TD_ERR_INVALID;
  }
  struct td_wl_output *o;
  wl_list_for_each(o, &srv->outputs, link) {
    if (o->id == id) {
      struct wl_global *global = o->global;
      if (srv->output_global == global) {
        srv->output_global = NULL;
      }
      if (global != NULL) {
        wl_global_destroy(global);
      }
      o->global = NULL;
      wl_list_remove(&o->link);
      wl_list_init(&o->link);
      free(o);
      return TD_OK;
    }
  }
  return TD_ERR_NOTFOUND;
}

int td_wl_server_sync_outputs(td_wl_server *srv,
                              const td_wl_output_desc *entries,
                              uint32_t count) {
  if (srv == NULL || (entries == NULL && count > 0)) {
    return TD_ERR_INVALID;
  }
  int applied = 0;
  if (count <= 1) {
    /* Only the primary output is left: drop every extra head. */
    struct td_wl_output *o, *tmp;
    wl_list_for_each_safe(o, tmp, &srv->outputs, link) {
      if (o->synced) {
        (void)td_wl_server_remove_output(srv, o->id);
        applied++;
      }
    }
    return applied;
  }
  /* Remove extra heads that are gone or changed (they are re-added below). */
  struct td_wl_output *o, *tmp;
  wl_list_for_each_safe(o, tmp, &srv->outputs, link) {
    if (!o->synced) {
      continue;
    }
    int keep = 0;
    int32_t x = entries[0].width;
    for (uint32_t j = 1; j < count; j++) {
      if (strcmp(o->name, entries[j].name) == 0 && o->x == x &&
          o->width == entries[j].width && o->height == entries[j].height &&
          o->refresh_mhz == entries[j].refresh_mhz) {
        keep = 1;
        break;
      }
      x += entries[j].width;
    }
    if (!keep) {
      (void)td_wl_server_remove_output(srv, o->id);
      applied++;
    }
  }
  /* Create the heads that are missing. */
  int32_t x = entries[0].width;
  for (uint32_t j = 1; j < count; j++) {
    int have = 0;
    wl_list_for_each(o, &srv->outputs, link) {
      if (o->synced && strcmp(o->name, entries[j].name) == 0 && o->x == x &&
          o->width == entries[j].width && o->height == entries[j].height &&
          o->refresh_mhz == entries[j].refresh_mhz) {
        have = 1;
        break;
      }
    }
    if (!have) {
      uint32_t id = 0;
      if (td_wl_server_add_output(srv, entries[j].name, x, 0,
                                  entries[j].width, entries[j].height,
                                  entries[j].refresh_mhz, &id) != TD_OK) {
        return TD_ERR_NOMEM;
      }
      wl_list_for_each(o, &srv->outputs, link) {
        if (o->id == id) {
          o->synced = 1;
          break;
        }
      }
      applied++;
    }
    x += entries[j].width;
  }
  return applied;
}

uint64_t td_wl_server_output_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  uint64_t n = 0;
  struct td_wl_output *o;
  wl_list_for_each(o, (struct wl_list *)&srv->outputs, link) {
    (void)o;
    n++;
  }
  return n;
}

int td_wl_server_output_info(const td_wl_server *srv, uint64_t index,
                             td_wl_output_desc *out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  uint64_t i = 0;
  struct td_wl_output *o;
  wl_list_for_each(o, (struct wl_list *)&srv->outputs, link) {
    if (i == index) {
      memset(out, 0, sizeof(*out));
      out->id = o->id;
      snprintf(out->name, sizeof(out->name), "%s", o->name);
      out->x = o->x;
      out->y = o->y;
      out->width = o->width;
      out->height = o->height;
      out->refresh_mhz = o->refresh_mhz;
      return TD_OK;
    }
    i++;
  }
  return TD_ERR_NOTFOUND;
}

uint32_t td_wl_server_output_at(const td_wl_server *srv, int32_t x, int32_t y) {
  if (srv == NULL) {
    return 0;
  }
  struct td_wl_output *o;
  wl_list_for_each(o, (struct wl_list *)&srv->outputs, link) {
    if (x >= o->x && x < o->x + o->width && y >= o->y &&
        y < o->y + o->height) {
      return o->id;
    }
  }
  return 0;
}

/* ------------------------------------------------------------ input flow */

uint64_t td_wl_server_keyboard_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  struct td_wl_keyboard *kb;
  uint64_t n = 0;
  wl_list_for_each(kb, (struct wl_list *)&srv->seat.keyboards, link) {
    (void)kb;
    n++;
  }
  return n;
}

uint64_t td_wl_server_pointer_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  struct td_wl_pointer *p;
  uint64_t n = 0;
  wl_list_for_each(p, (struct wl_list *)&srv->seat.pointers, link) {
    (void)p;
    n++;
  }
  return n;
}

/* Top-most TOP/OVERLAY layer surface of `client` under the point, or NULL. */
static struct td_wl_layer_surface *layer_top_at(struct td_wl_server *srv,
                                                int32_t x, int32_t y) {
  for (int want = 3; want >= 2; want--) { /* overlay, top */
    struct td_wl_layer_surface *l;
    wl_list_for_each_reverse(l, &srv->layer_surfaces, link) {
      if (!l->mapped || (int)l->layer != want) {
        continue;
      }
      if (x >= l->x && x < l->x + l->w && y >= l->y && y < l->y + l->h) {
        return l;
      }
    }
  }
  return NULL;
}

static int keyboard_on_window(const struct td_wl_window *win,
                              struct wl_resource *res) {
  if (win == NULL || win->surface == NULL || win->surface->resource == NULL) {
    return 0;
  }
  return wl_resource_get_client(res) ==
         wl_resource_get_client(win->surface->resource);
}

static int td_wl_server_seat_key_send(td_wl_server *srv, uint32_t time, uint32_t key,
                          uint32_t state) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (state != WL_KEYBOARD_KEY_STATE_RELEASED &&
      state != WL_KEYBOARD_KEY_STATE_PRESSED &&
      state != WL_KEYBOARD_KEY_STATE_REPEATED) {
    return TD_ERR_INVALID;
  }
  srv->key_events++;
  srv->last_key = key;
  srv->last_key_state = state;
  input_touch(srv);

  /* A keyboard grab routes keys to the grab owner's client, regardless of
   * which window is focused. */
  if (srv->kbd_grab_active && srv->kbd_grab_surface != NULL) {
    struct wl_client *owner = wl_resource_get_client(srv->kbd_grab_surface);
    uint32_t gserial = wl_display_next_serial(srv->display);
    int gsent = 0;
    struct td_wl_keyboard *gkb;
    wl_list_for_each(gkb, &srv->seat.keyboards, link) {
      if (wl_resource_get_client(gkb->resource) == owner) {
        wl_keyboard_send_key(gkb->resource, gserial, time, key, state);
        gsent++;
      }
    }
    if (gsent > 0) {
      srv->kbd_grab_keys++;
      return gsent;
    }
    /* Owner has no keyboard object: fall through to normal focus routing. */
  }

  /* A layer with keyboard interactivity (open Overview) gets keys first. */
  {
    struct td_wl_layer_surface *kl = td_wl_layer_keyboard_owner(srv);
    if (kl != NULL && kl->resource != NULL) {
      struct wl_client *owner = wl_resource_get_client(kl->resource);
      uint32_t kserial = wl_display_next_serial(srv->display);
      int ksent = 0;
      struct td_wl_keyboard *kkb;
      wl_list_for_each(kkb, &srv->seat.keyboards, link) {
        if (wl_resource_get_client(kkb->resource) == owner) {
          wl_keyboard_send_key(kkb->resource, kserial, time, key, state);
          ksent++;
        }
      }
      if (ksent > 0) {
        return ksent;
      }
    }
  }


  /* With no mapped windows, keep the legacy broadcast behaviour. */
  if (td_wl_server_window_count(srv) == 0) {
    uint32_t serial = wl_display_next_serial(srv->display);
    struct td_wl_keyboard *kb;
    int sent = 0;
    wl_list_for_each(kb, &srv->seat.keyboards, link) {
      wl_keyboard_send_key(kb->resource, serial, time, key, state);
      sent++;
    }
    return sent;
  }

  struct td_wl_window *win = srv->focused;
  if (win == NULL) {
    return 0;
  }
  uint32_t serial = wl_display_next_serial(srv->display);
  struct td_wl_keyboard *kb;
  int sent = 0;
  wl_list_for_each(kb, &srv->seat.keyboards, link) {
    if (keyboard_on_window(win, kb->resource)) {
      wl_keyboard_send_key(kb->resource, serial, time, key, state);
      sent++;
    }
  }
  return sent;
}

static int td_wl_server_seat_pointer_motion_send(td_wl_server *srv, uint32_t time, double x,
                                     double y) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  wl_fixed_t prev_x = srv->last_ptr_x;
  wl_fixed_t prev_y = srv->last_ptr_y;
  wl_fixed_t fx = wl_fixed_from_double(x);
  wl_fixed_t fy = wl_fixed_from_double(y);
  srv->pointer_events++;
  srv->last_ptr_x = fx;
  srv->last_ptr_y = fy;
  input_touch(srv);

  /* A relative pointer sees the raw delta even while the pointer is locked
   * (that is exactly when wl_pointer.motion is suppressed). */
  td_wl_server_emit_relative_motion(srv, time, fx - prev_x, fy - prev_y);

  /* A pointer grab keeps motion (and the following buttons) on one client,
   * using coordinates local to the grabbed surface; no enter/leave/raise. */
  if (srv->ptr_grab_active && srv->ptr_grab_surface != NULL) {
    struct td_wl_surface *gs = wl_resource_get_user_data(srv->ptr_grab_surface);
    if (gs == NULL || gs->window == NULL) {
      srv->ptr_grab_active = 0;
      srv->ptr_grab_surface = NULL;
    } else {
      struct wl_client *owner = wl_resource_get_client(srv->ptr_grab_surface);
      wl_fixed_t lx = wl_fixed_from_double(x - gs->window->x);
      wl_fixed_t ly = wl_fixed_from_double(y - gs->window->y);
      int gsent = 0;
      struct td_wl_pointer *gp;
      wl_list_for_each(gp, &srv->seat.pointers, link) {
        if (wl_resource_get_client(gp->resource) == owner) {
          wl_pointer_send_motion(gp->resource, time, lx, ly);
          if (wl_resource_get_version(gp->resource) >= 5) {
            wl_pointer_send_frame(gp->resource);
          }
          gsent++;
        }
      }
      if (gsent > 0) {
        srv->ptr_grab_motions++;
        return gsent;
      }
    }
  }

  /* An active drag tracks the pointer and drives enter/motion/leave. */
  td_wl_dnd_motion(srv, time, x, y);


  /* A TOP/OVERLAY layer (shell panel) takes pointer motion above windows. */
  {
    struct td_wl_layer_surface *lay =
        layer_top_at(srv, (int32_t)x, (int32_t)y);
    if (lay != NULL && lay->resource != NULL) {
      struct wl_client *owner = wl_resource_get_client(lay->resource);
      wl_fixed_t lx = wl_fixed_from_double(x - lay->x);
      wl_fixed_t ly = wl_fixed_from_double(y - lay->y);
      int lsent = 0;
      struct td_wl_pointer *lp;
      wl_list_for_each(lp, &srv->seat.pointers, link) {
        if (wl_resource_get_client(lp->resource) == owner) {
          struct wl_resource *lsurf =
              lay->surface != NULL ? lay->surface->resource : NULL;
          if (lp->entered_layer != lsurf) {
            if (lp->entered_layer != NULL) {
              uint32_t lserial = wl_display_next_serial(srv->display);
              wl_pointer_send_leave(lp->resource, lserial, lp->entered_layer);
            }
            if (lsurf != NULL) {
              uint32_t eserial = wl_display_next_serial(srv->display);
              wl_pointer_send_enter(lp->resource, eserial, lsurf, lx, ly);
            }
            lp->entered_layer = lsurf;
            lp->entered = NULL;
          }
          wl_pointer_send_motion(lp->resource, time, lx, ly);
          if (wl_resource_get_version(lp->resource) >= 5) {
            wl_pointer_send_frame(lp->resource);
          }
          lsent++;
        }
      }
      if (lsent > 0) {
        return lsent;
      }
    }
  }

  int locked = td_wl_server_pointer_locked(srv);
  int confined = td_wl_server_pointer_confined(srv);


  /* With no mapped windows, keep the legacy broadcast behaviour. */
  if (td_wl_server_window_count(srv) == 0) {
    struct td_wl_pointer *p;
    int sent = 0;
    wl_list_for_each(p, &srv->seat.pointers, link) {
      if (!locked) {
        wl_pointer_send_motion(p->resource, time, fx, fy);
      }
      if (wl_resource_get_version(p->resource) >= 5) {
        wl_pointer_send_frame(p->resource);
      }
      sent++;
    }
    return sent;
  }

  struct td_wl_window *win = td_wl_window_at_point(srv, x, y);
  struct td_wl_pointer *p;
  int sent = 0;
  wl_list_for_each(p, &srv->seat.pointers, link) {
    /* While confined, a pointer that already entered a surface sticks to it
     * even when the raw position leaves the window. */
    struct td_wl_window *target = win;
    if (target == NULL && confined && p->entered != NULL &&
        p->entered->window != NULL) {
      target = p->entered->window;
    }
    int should = keyboard_on_window(target, p->resource);
    if (p->entered_layer != NULL) {
      uint32_t lserial = wl_display_next_serial(srv->display);
      wl_pointer_send_leave(p->resource, lserial, p->entered_layer);
      p->entered_layer = NULL;
    }
    if (should && p->entered != target->surface) {
      if (p->entered != NULL && p->entered->resource != NULL) {
        uint32_t s = wl_display_next_serial(srv->display);
        wl_pointer_send_leave(p->resource, s, p->entered->resource);
        srv->pointer_leaves++;
      }
      uint32_t s = wl_display_next_serial(srv->display);
      wl_fixed_t sx = wl_fixed_from_double(x - target->x);
      wl_fixed_t sy = wl_fixed_from_double(y - target->y);
      wl_pointer_send_enter(p->resource, s, target->surface->resource, sx, sy);
      p->entered = target->surface;
      srv->pointer_enters++;
    } else if (!should && p->entered != NULL) {
      if (p->entered->resource != NULL) {
        uint32_t s = wl_display_next_serial(srv->display);
        wl_pointer_send_leave(p->resource, s, p->entered->resource);
        srv->pointer_leaves++;
      }
      p->entered = NULL;
    }
    if (should) {
      double lx = x - target->x;
      double ly = y - target->y;
      if (confined) {
        if (lx < 0) {
          lx = 0;
        } else if (lx > target->width) {
          lx = target->width;
        }
        if (ly < 0) {
          ly = 0;
        } else if (ly > target->height) {
          ly = target->height;
        }
      }
      if (!locked) {
        wl_pointer_send_motion(p->resource, time, wl_fixed_from_double(lx),
                               wl_fixed_from_double(ly));
      }
      if (wl_resource_get_version(p->resource) >= 5) {
        wl_pointer_send_frame(p->resource);
      }
      sent++;
    }
  }
  return sent;
}

static int td_wl_server_seat_pointer_button_send(td_wl_server *srv, uint32_t time,
                                     uint32_t button, uint32_t state) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (state != WL_POINTER_BUTTON_STATE_PRESSED &&
      state != WL_POINTER_BUTTON_STATE_RELEASED) {
    return TD_ERR_INVALID;
  }
  srv->buttons++;
  input_touch(srv);

  /* A pointer grab owns buttons: deliver to the grab owner, never raise/focus. */
  if (srv->ptr_grab_active && srv->ptr_grab_surface != NULL) {
    struct wl_client *owner = wl_resource_get_client(srv->ptr_grab_surface);
    int gsent = 0;
    struct td_wl_pointer *gp;
    wl_list_for_each(gp, &srv->seat.pointers, link) {
      if (wl_resource_get_client(gp->resource) == owner) {
        uint32_t serial = wl_display_next_serial(srv->display);
        wl_pointer_send_button(gp->resource, serial, time, button, state);
        if (wl_resource_get_version(gp->resource) >= 5) {
          wl_pointer_send_frame(gp->resource);
        }
        gsent++;
      }
    }
    if (gsent > 0) {
      srv->ptr_grab_buttons++;
      return gsent;
    }
  }

  /* A drag owns the button: a release performs the drop or cancels. */
  if (td_wl_dnd_button(srv, time, button, state)) {
    return 1;
  }

  /* Clicks on a TOP/OVERLAY layer go to that client (shell panel/popover);
   * they never raise or change window focus. */
  {
    double lx = wl_fixed_to_double(srv->last_ptr_x);
    double ly = wl_fixed_to_double(srv->last_ptr_y);
    struct td_wl_layer_surface *lay =
        layer_top_at(srv, (int32_t)lx, (int32_t)ly);
    if (lay != NULL && lay->resource != NULL) {
      struct wl_client *owner = wl_resource_get_client(lay->resource);
      int lsent = 0;
      struct td_wl_pointer *lp;
      wl_list_for_each(lp, &srv->seat.pointers, link) {
        if (wl_resource_get_client(lp->resource) == owner) {
          uint32_t serial = wl_display_next_serial(srv->display);
          wl_pointer_send_button(lp->resource, serial, time, button, state);
          if (wl_resource_get_version(lp->resource) >= 5) {
            wl_pointer_send_frame(lp->resource);
          }
          lsent++;
        }
      }
      if (lsent > 0) {
        return lsent;
      }
    }
  }


  /* With no mapped windows, keep the legacy broadcast behaviour. */
  if (td_wl_server_window_count(srv) == 0) {
    struct td_wl_pointer *p;
    int sent = 0;
    wl_list_for_each(p, &srv->seat.pointers, link) {
      uint32_t serial = wl_display_next_serial(srv->display);
      wl_pointer_send_button(p->resource, serial, time, button, state);
      if (wl_resource_get_version(p->resource) >= 5) {
        wl_pointer_send_frame(p->resource);
      }
      sent++;
    }
    return sent;
  }

  double x = wl_fixed_to_double(srv->last_ptr_x);
  double y = wl_fixed_to_double(srv->last_ptr_y);
  struct td_wl_window *win = td_wl_window_at_point(srv, x, y);
  if (win == NULL) {
    return 0;
  }
  if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
    td_wl_window_raise(win);
    td_wl_focus_window(srv, win); /* click-to-focus */
  }
  struct td_wl_pointer *p;
  int sent = 0;
  wl_list_for_each(p, &srv->seat.pointers, link) {
    if (keyboard_on_window(win, p->resource)) {
      uint32_t serial = wl_display_next_serial(srv->display);
      wl_pointer_send_button(p->resource, serial, time, button, state);
      if (wl_resource_get_version(p->resource) >= 5) {
        wl_pointer_send_frame(p->resource);
      }
      sent++;
    }
  }
  return sent;
}

int td_wl_server_pointer_grab(td_wl_server *srv, struct wl_resource *surface,
                              uint32_t serial) {
  if (srv == NULL || surface == NULL) {
    return TD_ERR_INVALID;
  }
  struct td_wl_surface *surf = wl_resource_get_user_data(surface);
  if (surf == NULL || surf->window == NULL) {
    return TD_ERR_NOTFOUND;
  }
  srv->ptr_grab_surface = surface;
  srv->ptr_grab_serial = serial;
  srv->ptr_grab_active = 1;
  return TD_OK;
}

int td_wl_server_pointer_ungrab(td_wl_server *srv, uint32_t serial) {
  if (srv == NULL) {
    return TD_ERR_INVALID;
  }
  if (!srv->ptr_grab_active) {
    return TD_ERR_NOTFOUND;
  }
  if (serial != srv->ptr_grab_serial) {
    return TD_ERR_INVALID;
  }
  srv->ptr_grab_active = 0;
  srv->ptr_grab_surface = NULL;
  srv->ptr_grab_ends++;
  return TD_OK;
}

void td_wl_pointer_grab_strip_surface(struct td_wl_server *srv,
                                      struct wl_resource *res) {
  if (srv == NULL || res == NULL || !srv->ptr_grab_active) {
    return;
  }
  if (srv->ptr_grab_surface == res) {
    srv->ptr_grab_active = 0;
    srv->ptr_grab_surface = NULL;
  }
}

int td_wl_server_pointer_grab_active(const td_wl_server *srv) {
  return srv != NULL && srv->ptr_grab_active;
}

uint32_t td_wl_server_pointer_grab_serial(const td_wl_server *srv) {
  return srv != NULL ? srv->ptr_grab_serial : 0;
}

uint64_t td_wl_server_pointer_grab_motion_count(const td_wl_server *srv) {
  return srv != NULL ? srv->ptr_grab_motions : 0;
}

uint64_t td_wl_server_pointer_grab_button_count(const td_wl_server *srv) {
  return srv != NULL ? srv->ptr_grab_buttons : 0;
}

uint64_t td_wl_server_pointer_grab_end_count(const td_wl_server *srv) {
  return srv != NULL ? srv->ptr_grab_ends : 0;
}

int td_wl_server_keyboard_grab(td_wl_server *srv, struct wl_resource *surface,
                               uint32_t serial) {
  if (srv == NULL || surface == NULL) {
    return TD_ERR_INVALID;
  }
  struct td_wl_surface *surf = wl_resource_get_user_data(surface);
  if (surf == NULL || surf->window == NULL) {
    return TD_ERR_NOTFOUND;
  }
  srv->kbd_grab_surface = surface;
  srv->kbd_grab_serial = serial;
  srv->kbd_grab_active = 1;
  return TD_OK;
}

int td_wl_server_keyboard_ungrab(td_wl_server *srv, uint32_t serial) {
  if (srv == NULL) {
    return TD_ERR_INVALID;
  }
  if (!srv->kbd_grab_active) {
    return TD_ERR_NOTFOUND;
  }
  if (serial != srv->kbd_grab_serial) {
    return TD_ERR_INVALID; /* stale end: keep the current grab */
  }
  srv->kbd_grab_active = 0;
  srv->kbd_grab_surface = NULL;
  srv->kbd_grab_ends++;
  return TD_OK;
}

void td_wl_keyboard_grab_strip_surface(struct td_wl_server *srv,
                                       struct wl_resource *res) {
  if (srv == NULL || res == NULL || !srv->kbd_grab_active) {
    return;
  }
  if (srv->kbd_grab_surface == res) {
    srv->kbd_grab_active = 0;
    srv->kbd_grab_surface = NULL;
  }
}

int td_wl_server_keyboard_grab_active(const td_wl_server *srv) {
  return srv != NULL && srv->kbd_grab_active;
}

uint32_t td_wl_server_keyboard_grab_serial(const td_wl_server *srv) {
  return srv != NULL ? srv->kbd_grab_serial : 0;
}

uint64_t td_wl_server_keyboard_grab_key_count(const td_wl_server *srv) {
  return srv != NULL ? srv->kbd_grab_keys : 0;
}

uint64_t td_wl_server_keyboard_grab_end_count(const td_wl_server *srv) {
  return srv != NULL ? srv->kbd_grab_ends : 0;
}

uint64_t td_wl_server_key_count(const td_wl_server *srv) {
  return srv != NULL ? srv->key_events : 0;
}

uint64_t td_wl_server_last_input_time_ns(const td_wl_server *srv) {
  return srv != NULL ? srv->last_input_ns : 0;
}

uint64_t td_wl_input_latency_us(uint64_t present_ns, uint64_t input_ns) {
  if (present_ns == 0 || input_ns == 0 || present_ns < input_ns) {
    return 0;
  }
  return (present_ns - input_ns) / 1000ull;
}

uint64_t td_wl_server_pointer_event_count(const td_wl_server *srv) {
  return srv != NULL ? srv->pointer_events : 0;
}

int td_wl_server_last_input(const td_wl_server *srv, uint32_t *key,
                            uint32_t *state, double *x, double *y) {
  if (srv == NULL) {
    return TD_ERR_INVALID;
  }
  if (key != NULL) {
    *key = srv->last_key;
  }
  if (state != NULL) {
    *state = srv->last_key_state;
  }
  if (x != NULL) {
    *x = wl_fixed_to_double(srv->last_ptr_x);
  }
  if (y != NULL) {
    *y = wl_fixed_to_double(srv->last_ptr_y);
  }
  return TD_OK;
}

/* In-process emitters (fixtures, QEMU scripted input) are not driven by a
 * libinput fd, so nothing would otherwise wake the server's event loop to
 * flush the events we just posted.  Flush right away so a client that has
 * stopped committing (idle panel) still receives input. */
static int input_flush(td_wl_server *srv, int rc) {
  if (srv != NULL && srv->display != NULL) {
    wl_display_flush_clients(srv->display);
  }
  return rc;
}

int td_wl_server_seat_key(td_wl_server *srv, uint32_t time, uint32_t key,
                          uint32_t state) {
  return input_flush(srv, td_wl_server_seat_key_send(srv, time, key, state));
}

int td_wl_server_seat_pointer_motion(td_wl_server *srv, uint32_t time, double x,
                                     double y) {
  return input_flush(srv, td_wl_server_seat_pointer_motion_send(srv, time, x, y));
}

int td_wl_server_seat_pointer_button(td_wl_server *srv, uint32_t time,
                                     uint32_t button, uint32_t state) {
  return input_flush(srv,
                     td_wl_server_seat_pointer_button_send(srv, time, button,
                                                           state));
}

int td_wl_server_seat_modifiers(td_wl_server *srv, uint32_t depressed,
                                uint32_t latched, uint32_t locked,
                                uint32_t group) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  struct wl_client *owner = NULL;
  if (srv->kbd_grab_active && srv->kbd_grab_surface != NULL) {
    owner = wl_resource_get_client(srv->kbd_grab_surface);
  }
  if (owner == NULL) {
    struct td_wl_layer_surface *kl = td_wl_layer_keyboard_owner(srv);
    if (kl != NULL && kl->resource != NULL) {
      owner = wl_resource_get_client(kl->resource);
    }
  }
  if (owner == NULL && srv->focused != NULL && srv->focused->surface != NULL) {
    owner = wl_resource_get_client(srv->focused->surface->resource);
  }
  uint32_t serial = wl_display_next_serial(srv->display);
  int sent = 0;
  struct td_wl_keyboard *kb;
  wl_list_for_each(kb, &srv->seat.keyboards, link) {
    if (owner == NULL || wl_resource_get_client(kb->resource) == owner) {
      wl_keyboard_send_modifiers(kb->resource, serial, depressed, latched,
                                 locked, group);
      sent++;
    }
  }
  return input_flush(srv, sent);
}
