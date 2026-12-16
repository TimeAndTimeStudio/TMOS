/* test-wayland-data-device.c — core wl_data_device_manager clipboard transfer.
 *
 * A real libwayland-client child creates a wl_data_source offering two mime
 * types and sets it as the seat selection through one wl_data_device; a second
 * data device of the same client (standing in for another application) must
 * receive wl_data_device.data_offer + the offered mime types + selection.  The
 * destination then calls wl_data_offer.receive(), and the server forwards
 * wl_data_source.send() to the source, so the data (a short string) travels
 * through a pipe over the Wayland socket — the real clipboard path, verified by
 * reading it back.
 *
 * The server (parent) also records the source/device/offer objects and clears
 * them when the client disconnects.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <wayland-client.h>

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

#define CLIP_TEXT "hello-clipboard"

struct c_globals {
  uint32_t seat_name, seat_version;
  uint32_t mgr_name, mgr_version;
};

static void c_reg_global(void *data, struct wl_registry *reg, uint32_t name,
                         const char *interface, uint32_t version) {
  (void)reg;
  struct c_globals *g = data;
  if (strcmp(interface, "wl_seat") == 0) {
    g->seat_name = name;
    g->seat_version = version;
  } else if (strcmp(interface, "wl_data_device_manager") == 0) {
    g->mgr_name = name;
    g->mgr_version = version;
  }
}
static void c_reg_global_remove(void *data, struct wl_registry *reg,
                                uint32_t name) {
  (void)data;
  (void)reg;
  (void)name;
}
static const struct wl_registry_listener c_reg_listener = {
    .global = c_reg_global,
    .global_remove = c_reg_global_remove,
};

/* State shared by the source and the two data devices in the child. */
struct clip_state {
  /* source side */
  int send_count;
  /* destination side (device 2) */
  struct wl_data_offer *offer;
  int data_offers;
  int selections;
  int mime_count;
};

static void offer_offer(void *data, struct wl_data_offer *o,
                        const char *mime_type) {
  (void)o;
  (void)mime_type;
  ((struct clip_state *)data)->mime_count++;
}
static void offer_source_actions(void *data, struct wl_data_offer *o,
                                 uint32_t actions) {
  (void)data;
  (void)o;
  (void)actions;
}
static void offer_action(void *data, struct wl_data_offer *o,
                         uint32_t action) {
  (void)data;
  (void)o;
  (void)action;
}
static const struct wl_data_offer_listener offer_listener = {
    .offer = offer_offer,
    .source_actions = offer_source_actions,
    .action = offer_action,
};

static void dev_data_offer(void *data, struct wl_data_device *dev,
                           struct wl_data_offer *id) {
  (void)dev;
  struct clip_state *st = data;
  st->offer = id;
  st->data_offers++;
  wl_data_offer_add_listener(id, &offer_listener, st);
}
static void dev_enter(void *data, struct wl_data_device *dev, uint32_t serial,
                      struct wl_surface *surface, wl_fixed_t x, wl_fixed_t y,
                      struct wl_data_offer *id) {
  (void)data;
  (void)dev;
  (void)serial;
  (void)surface;
  (void)x;
  (void)y;
  (void)id;
}
static void dev_leave(void *data, struct wl_data_device *dev) {
  (void)data;
  (void)dev;
}
static void dev_motion(void *data, struct wl_data_device *dev, uint32_t time,
                       wl_fixed_t x, wl_fixed_t y) {
  (void)data;
  (void)dev;
  (void)time;
  (void)x;
  (void)y;
}
static void dev_drop(void *data, struct wl_data_device *dev) {
  (void)data;
  (void)dev;
}
static void dev_selection(void *data, struct wl_data_device *dev,
                          struct wl_data_offer *id) {
  (void)dev;
  struct clip_state *st = data;
  st->selections++;
  if (id != NULL) {
    st->offer = id;
  }
}
static const struct wl_data_device_listener device_listener = {
    .data_offer = dev_data_offer,
    .enter = dev_enter,
    .leave = dev_leave,
    .motion = dev_motion,
    .drop = dev_drop,
    .selection = dev_selection,
};

static void src_target(void *data, struct wl_data_source *s,
                       const char *mime_type) {
  (void)data;
  (void)s;
  (void)mime_type;
}
static void src_send(void *data, struct wl_data_source *s, const char *mime_type,
                     int32_t fd) {
  (void)s;
  (void)mime_type;
  struct clip_state *st = data;
  const char *msg = CLIP_TEXT;
  ssize_t n = write(fd, msg, strlen(msg));
  (void)n;
  close(fd);
  st->send_count++;
}
static void src_cancelled(void *data, struct wl_data_source *s) {
  (void)data;
  (void)s;
}
static void src_dnd_drop(void *data, struct wl_data_source *s) {
  (void)data;
  (void)s;
}
static void src_dnd_finished(void *data, struct wl_data_source *s) {
  (void)data;
  (void)s;
}
static void src_action(void *data, struct wl_data_source *s, uint32_t action) {
  (void)data;
  (void)s;
  (void)action;
}
static const struct wl_data_source_listener source_listener = {
    .target = src_target,
    .send = src_send,
    .cancelled = src_cancelled,
    .dnd_drop_performed = src_dnd_drop,
    .dnd_finished = src_dnd_finished,
    .action = src_action,
};

/* Runs in the forked child.  On success it writes 'R' to `ready_fd` (telling the
 * parent the transfer is complete), then blocks on `stop_fd` until the parent
 * has observed the server state and releases it. */
static int run_client(const char *socket_name, int stop_fd, int ready_fd) {
  struct wl_display *dpy = wl_display_connect(socket_name);
  if (dpy == NULL) {
    return 2;
  }
  struct c_globals g;
  memset(&g, 0, sizeof(g));
  struct wl_registry *reg = wl_display_get_registry(dpy);
  wl_registry_add_listener(reg, &c_reg_listener, &g);
  if (wl_display_roundtrip(dpy) < 0) {
    return 3;
  }
  if (g.seat_name == 0 || g.mgr_name == 0) {
    return 4;
  }

  uint32_t sver = g.seat_version < 5 ? g.seat_version : 5;
  uint32_t mver = g.mgr_version < 3 ? g.mgr_version : 3;
  struct wl_seat *seat =
      wl_registry_bind(reg, g.seat_name, &wl_seat_interface, sver);
  struct wl_data_device_manager *mgr = wl_registry_bind(
      reg, g.mgr_name, &wl_data_device_manager_interface, mver);

  struct clip_state st;
  memset(&st, 0, sizeof(st));

  /* Source: offer two mime types, support copy. */
  struct wl_data_source *source =
      wl_data_device_manager_create_data_source(mgr);
  wl_data_source_add_listener(source, &source_listener, &st);
  wl_data_source_offer(source, "text/plain");
  wl_data_source_offer(source, "text/html");
  wl_data_source_set_actions(source, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);

  /* Two data devices on the same seat. */
  struct wl_data_device *setter =
      wl_data_device_manager_get_data_device(mgr, seat);
  struct wl_data_device *dest = wl_data_device_manager_get_data_device(mgr, seat);
  wl_data_device_add_listener(setter, &device_listener, &st);
  wl_data_device_add_listener(dest, &device_listener, &st);

  /* The server broadcasts the selection only to the other data device. */
  wl_data_device_set_selection(setter, source, 1);
  if (wl_display_roundtrip(dpy) < 0) {
    return 5;
  }
  if (st.data_offers < 1 || st.selections < 1) {
    return 6;
  }
  if (st.offer == NULL) {
    return 7;
  }
  if (st.mime_count < 2) {
    return 8;
  }

  /* Destination fetches the data through a pipe. */
  int pfd[2];
  if (pipe(pfd) != 0) {
    return 9;
  }
  wl_data_offer_accept(st.offer, 2, "text/plain");
  wl_data_offer_receive(st.offer, "text/plain", pfd[1]);
  /* Send the fd to the server, then drop our copy of the write end. */
  if (wl_display_flush(dpy) < 0) {
    return 10;
  }
  close(pfd[1]);
  /* Pump events so the forwarded wl_data_source.send arrives and is written. */
  if (wl_display_roundtrip(dpy) < 0) {
    return 11;
  }

  char buf[128];
  ssize_t n;
  do {
    n = read(pfd[0], buf, sizeof(buf) - 1);
  } while (n < 0 && errno == EINTR);
  close(pfd[0]);
  if (n <= 0) {
    return 12;
  }
  buf[n] = '\0';
  if (strcmp(buf, CLIP_TEXT) != 0) {
    return 13;
  }
  if (st.send_count < 1) {
    return 14;
  }

  /* Tell the parent the transfer is done, then hold the objects (and the
   * selection) alive until it releases us.  The parent keeps servicing the
   * server loop until it reads this byte, so our last roundtrip always
   * completes. */
  char sig = 'R';
  if (write(ready_fd, &sig, 1) != 1) {
    return 15;
  }
  close(ready_fd);

  char c;
  ssize_t r;
  do {
    r = read(stop_fd, &c, 1);
  } while (r < 0 && errno == EINTR);
  close(stop_fd);

  wl_data_offer_destroy(st.offer);
  wl_data_device_destroy(setter);
  wl_data_device_destroy(dest);
  wl_data_source_destroy(source);
  wl_data_device_manager_destroy(mgr);
  wl_seat_destroy(seat);
  wl_display_disconnect(dpy);
  return 0;
}

int main(void) {
  char run_dir[] = "/tmp/td-wldata-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_data_device(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_data_device(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_data_device(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-data"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  CHECK_EQ_INT(td_wl_server_selection(srv, NULL), TD_ERR_INVALID);
  td_wl_selection_info before;
  CHECK_EQ_INT(td_wl_server_selection(srv, &before), TD_ERR_NOTFOUND);

  int rel[2];
  int ready[2];
  CHECK_EQ_INT(pipe(rel), 0);
  CHECK_EQ_INT(pipe(ready), 0);
  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    close(rel[1]);
    close(ready[0]);
    _exit(run_client("wayland-td-data", rel[0], ready[1]));
  }
  close(rel[0]);
  close(ready[1]);
  CHECK_EQ_INT(fcntl(ready[0], F_SETFL, O_NONBLOCK), 0);

  /* Service the server loop until the client reports the transfer is complete
   * (or it dies).  We must keep dispatching: the client's final roundtrip needs
   * this process to answer it. */
  int child_done = 0;
  int child_exited = 0;
  int status = 0;
  for (int i = 0; i < 3000; i++) {
    char b;
    if (read(ready[0], &b, 1) == 1) {
      child_done = 1;
      break;
    }
    if (waitpid(pid, &status, WNOHANG) == pid) {
      child_exited = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  close(ready[0]);

  if (!child_done && !child_exited) {
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
    CHECK(0 && "client did not complete the transfer in time");
    td_wl_server_detach(srv);
    td_loop_free(loop);
    td_wl_server_destroy(srv);
    rmdir(run_dir);
    return 1;
  }
  CHECK(child_done && "client failed before completing the transfer");
  if (!child_done) {
    td_wl_server_detach(srv);
    td_loop_free(loop);
    td_wl_server_destroy(srv);
    rmdir(run_dir);
    return 1;
  }

  /* The client is still connected, so the objects are all alive. */
  CHECK(td_wl_server_data_source_count(srv) >= 1);
  CHECK(td_wl_server_data_device_count(srv) >= 2);
  CHECK(td_wl_server_data_offer_count(srv) >= 1);
  CHECK(td_wl_server_set_selection_count(srv) >= 1);

  td_wl_selection_info sel;
  CHECK_EQ_INT(td_wl_server_selection(srv, &sel), TD_OK);
  CHECK(sel.has_selection);
  CHECK(strcmp(sel.mime, "text/plain") == 0);

  /* The receive-path tee kept a copy of the transferred bytes in the server's
   * clipboard store, so the data survives the source client. */
  {
    char cb[128];
    size_t cbn = 0;
    CHECK_EQ_INT(td_wl_server_clipboard_get(srv, 0, "text/plain", cb, sizeof(cb),
                                            &cbn),
                 TD_OK);
    CHECK(strcmp(cb, CLIP_TEXT) == 0);
    CHECK_EQ_INT((int)cbn, (int)strlen(CLIP_TEXT));
    CHECK(td_wl_server_clipboard_mime_count(srv, 0) >= 1);
    CHECK(td_wl_server_clipboard_mime_count(srv, 1) == 0); /* not primary */
  }

  /* Release the client and let the disconnect be processed. */
  CHECK_EQ_INT((int)write(rel[1], "x", 1), 1);
  close(rel[1]);
  waitpid(pid, &status, 0);
  CHECK(WIFEXITED(status));
  CHECK_EQ_INT(WEXITSTATUS(status), 0);

  for (int i = 0; i < 300 && td_wl_server_client_count(srv) != 0; i++) {
    CHECK(td_loop_run_once(loop, 50) >= 0);
  }
  /* Every data-device object must be released with the client. */
  CHECK_EQ_INT(td_wl_server_data_source_count(srv), 0);
  CHECK_EQ_INT(td_wl_server_data_device_count(srv), 0);
  CHECK_EQ_INT(td_wl_server_data_offer_count(srv), 0);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-data-device: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-data-device: ok\n");
  return 0;
}
