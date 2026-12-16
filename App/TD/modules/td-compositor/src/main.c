/* main.c — td-compositor entry point.
 *
 * Two modes:
 *  - default: M1 bring-up dry run.  It exercises the real hardware paths (seat,
 *    DRM/KMS enumeration, Vulkan bootstrap via a dlopen'd ICD, evdev
 *    enumeration) and reports what it found.  It deliberately stops before
 *    scanout when there is no drivable connected output, and never claims a
 *    display was driven.
 *  - `--serve [--socket NAME]`: M2.  Hosts a real Wayland server (all protocol
 *    globals installed) and accepts clients until SIGINT/SIGTERM.  No display is
 *    required; it is how `td-compositor` acts as a compositor.
 */
#include <signal.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "td-core.h"
#include "td-drm.h"
#include "td-evdev.h"
#include "td-input.h"
#include "td-loop.h"
#include "td-render.h"
#include "td-scanout.h"
#include "td-seat.h"
#include "td-vulkan.h"
#include "td-wayland.h"
#include "td-widget-render.h"
#include "td-widget.h"

static volatile sig_atomic_t g_stop = 0;
static const char *g_seed_clipboard;

static void on_stop_signal(int sig) {
  (void)sig;
  g_stop = 1;
}


/* Install every Wayland global the compositor advertises.  Returns 0 on
 * success, printing which protocol failed otherwise. */
static int install_globals(td_wl_server *srv) {
  struct {
    const char *name;
    int (*fn)(td_wl_server *);
  } const steps[] = {
      {"wl_compositor/wl_shm", td_wl_server_install_core},
      {"wl_seat", td_wl_server_install_seat},
      {"wl_output", td_wl_server_install_output},
      {"zxdg_output_manager_v1", td_wl_server_install_xdg_output},
      {"xdg_wm_base", td_wl_server_install_xdg},
      {"zwp_linux_dmabuf_v1", td_wl_server_install_dmabuf},
      {"wp_presentation", td_wl_server_install_presentation},
      {"zxdg_decoration_manager_v1", td_wl_server_install_decoration},
      {"wp_viewporter", td_wl_server_install_viewporter},
      {"wp_fractional_scale_manager_v1", td_wl_server_install_fractional_scale},
      {"wp_single_pixel_buffer_manager_v1",
       td_wl_server_install_single_pixel_buffer},
      {"wp_cursor_shape_manager_v1", td_wl_server_install_cursor_shape},
      {"wl_data_device_manager", td_wl_server_install_data_device},
      {"zwp_primary_selection_device_manager_v1",
       td_wl_server_install_primary_selection},
      {"xdg_activation_v1", td_wl_server_install_activation},
      {"zwp_pointer_constraints_v1", td_wl_server_install_pointer_constraints},
      {"zwp_relative_pointer_manager_v1",
       td_wl_server_install_relative_pointer},
      {"zwlr_layer_shell_v1", td_wl_server_install_layer_shell},
  };
  for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
    int rc = steps[i].fn(srv);
    if (rc != TD_OK) {
      fprintf(stderr, "td-compositor: install %s failed (%d)\n", steps[i].name,
              rc);
      return 1;
    }
  }
  return 0;
}

/* --- scanout of the composited frame (--serve --scanout) --- */

/* Extra heads we are willing to advertise from DRM connector polling. */
#define TD_HOTPLUG_MAX 8

struct scanout_state {
  td_wl_server *srv;
  td_scanout_target *target;
  int32_t width;
  int32_t height;
  uint64_t last_commits;
  uint64_t flips;
  int have_frame;
  int reported_no_icd;
  int reported_flip_error;
  int cursor_logged;
  uint32_t last_shape;
  int32_t last_px;
  int32_t last_py;
  td_frame_clock *frame; /* vblank-paced frame clock, or NULL */
  uint64_t last_seen_input;
  uint64_t last_measured_input;
  uint64_t lat_count;
  uint64_t lat_sum_us;
  uint64_t lat_max_us;
  /* Connector hotplug polling (plan 4.4): last DRM snapshot and the wl_output
   * ids this process created for the extra heads (0 = primary/none). */
  td_drm_output_snapshot hot_snap[TD_HOTPLUG_MAX];
  uint32_t hot_count;
  uint64_t hot_next_ms;
  int hot_seen;
};

/* Composite the current window scene and page-flip it when a client commit
 * changed the scene.  Runs on a 16 ms timer (≈60 Hz); the flip itself is
 * vblank-synchronised by td_kms_wait_flip. */
static void scanout_tick(td_loop *loop, int fd, uint32_t events, void *user) {
  (void)loop;
  (void)fd;
  (void)events;
  struct scanout_state *st = user;
  /* Track the last pointer position as a composited cursor (no sprite yet). */
  uint32_t key = 0, kstate = 0;
  double px = 0, py = 0;
  if (td_wl_server_last_input(st->srv, &key, &kstate, &px, &py) == TD_OK &&
      td_wl_server_pointer_event_count(st->srv) > 0) {
    if (td_wl_server_set_cursor(st->srv, (int32_t)px, (int32_t)py, 8,
                                0xFFFFFFFFu) == TD_OK &&
        !st->cursor_logged) {
      printf("cursor: composited 8px at %d,%d\n", (int32_t)px, (int32_t)py);
      fflush(stdout);
      st->cursor_logged = 1;
    }
  }
  int cursor_moved =
      td_wl_server_cursor_info(st->srv, NULL, NULL, NULL, NULL) &&
      (st->last_px != (int32_t)px || st->last_py != (int32_t)py);
  uint64_t commits = td_wl_server_commit_count(st->srv);
  uint64_t in_now = td_wl_server_last_input_time_ns(st->srv);
  int input_new = in_now != 0 && in_now != st->last_seen_input;
  uint32_t shape = td_wl_server_last_cursor_shape(st->srv);
  int shape_changed = shape != st->last_shape;
  if (shape_changed) {
    st->last_shape = shape;
    if (shape != 0) {
      printf("cursor: shape %u (sprite)\n", shape);
      fflush(stdout);
    }
  }
  int has_damage = !st->have_frame || commits != st->last_commits ||
                   cursor_moved || shape_changed || input_new;
  struct timespec nowts;
  clock_gettime(CLOCK_MONOTONIC, &nowts);
  uint64_t now_ns =
      (uint64_t)nowts.tv_sec * 1000000000ull + (uint64_t)nowts.tv_nsec;
  if (st->frame != NULL &&
      td_frame_clock_should_draw(st->frame, now_ns, has_damage) != 1) {
    return; /* frame clock: too early, or idle with nothing to draw */
  }
  int rc = td_wl_server_composite(st->srv, st->width, st->height);
  if (rc != TD_OK) {
    if (!st->reported_no_icd) {
      printf("scanout: no GPU compositing available (rc=%d); display not driven\n",
             rc);
      fflush(stdout);
      st->reported_no_icd = 1;
    }
    return;
  }
  int32_t w = 0;
  int32_t h = 0;
  size_t stride = 0;
  const uint8_t *pixels =
      td_wl_server_composited_pixels(st->srv, &w, &h, &stride);
  if (pixels == NULL) {
    return;
  }
  rc = td_scanout_target_present(st->target, pixels, w, h, (uint32_t)stride);
  if (rc != TD_OK) {
    if (!st->reported_flip_error) {
      fprintf(stderr, "td-compositor: page flip failed (%d)\n", rc);
      st->reported_flip_error = 1;
    }
    return;
  }
  st->last_commits = commits;
  st->have_frame = 1;
  st->last_px = (int32_t)px;
  st->last_py = (int32_t)py;
  if (input_new) {
    st->last_seen_input = in_now;
  }
  st->flips++;
  uint64_t vblank = td_scanout_target_last_flip_ns(st->target);
  if (st->frame != NULL) {
    (void)td_frame_clock_present(st->frame, vblank > 0 ? vblank : now_ns);
  }
  /* Input-to-present latency: measure once per input burst, against the
   * vblank of the frame that carried it. */
  uint64_t in_ns = in_now;
  if (in_ns > 0 && in_ns != st->last_measured_input) {
    st->last_measured_input = in_ns;
    uint64_t us = td_wl_input_latency_us(vblank > 0 ? vblank : now_ns, in_ns);
    if (us > 0) {
      st->lat_count++;
      st->lat_sum_us += us;
      if (us > st->lat_max_us) {
        st->lat_max_us = us;
      }
      printf("latency: input->present %llu.%02llu ms\n",
             (unsigned long long)(us / 1000ull),
             (unsigned long long)((us % 1000ull) / 10ull));
      fflush(stdout);
    }
  }
  /* Presentation feedback rides the real vblank just waited for. */
  (void)td_wl_server_presentation_page_flipped(
      st->srv, td_scanout_target_last_flip_ns(st->target),
      td_scanout_target_refresh_ns(st->target),
      td_scanout_target_flip_count(st->target));
  if (st->flips == 1) {
    printf("scanout: first page flip on %s %dx%d\n",
           td_scanout_target_output(st->target), st->width, st->height);
    fflush(stdout);
    /* Pixel evidence: hash the frame that was actually flipped, so a log can
     * distinguish a real composited desktop from an all-black buffer. */
    uint64_t hash = 1469598103934665603ull;
    size_t nonblack = 0;
    for (int32_t y = 0; y < h; y++) {
      const uint8_t *row = pixels + (size_t)y * stride;
      for (int32_t x = 0; x < w; x++) {
        const uint8_t *p = row + (size_t)x * 4;
        if ((p[0] | p[1] | p[2]) != 0) {
          nonblack++;
        }
        for (int b = 0; b < 4; b++) {
          hash = (hash ^ p[b]) * 1099511628211ull;
        }
      }
    }
    printf("scanout: frame %dx%d nonblack=%zu hash=%016llx\n", w, h, nonblack,
           (unsigned long long)hash);
    fflush(stdout);
  }
}

/* Open the requested card, or the first /dev/dri/cardN that accepts a
 * modeset.  Prints the reason when none works. */
static td_scanout_target *open_scanout(const char *card) {
  if (card != NULL) {
    td_scanout_target *t = NULL;
    int rc = td_scanout_target_open(card, &t);
    if (rc != TD_OK) {
      fprintf(stderr, "td-compositor: scanout open %s failed (%d)\n", card, rc);
      return NULL;
    }
    return t;
  }
  int last = TD_ERR_NOTFOUND;
  for (int i = 0; i < 10; i++) {
    char path[32];
    snprintf(path, sizeof(path), "/dev/dri/card%d", i);
    td_scanout_target *t = NULL;
    int rc = td_scanout_target_open(path, &t);
    if (rc == TD_OK) {
      return t;
    }
    last = rc;
  }
  fprintf(stderr,
          "td-compositor: scanout found no drivable output (rc=%d); "
          "is another display server DRM master?\n",
          last);
  return NULL;
}

/* Reconcile the advertised wl_outputs with the connectors a DRM poll found.
 * Snapshot entry 0 maps to the primary wl_output that libtd-wayland already
 * installed; extra heads are handed to td_wl_server_sync_outputs(), which lays
 * them out left-to-right and returns how many globals it created/destroyed. */
static void hotplug_apply(struct scanout_state *st,
                          const td_drm_output_snapshot *next,
                          uint32_t next_count) {
  td_drm_hotplug_event ev[TD_HOTPLUG_MAX * 2];
  /* The first poll only seeds the snapshot: everything would look "added". */
  uint32_t evn =
      st->hot_seen ? td_drm_diff(st->hot_snap, st->hot_count, next, next_count,
                                 ev, TD_HOTPLUG_MAX * 2)
                   : 0;
  td_wl_output_desc desc[TD_HOTPLUG_MAX];
  memset(desc, 0, sizeof(desc));
  for (uint32_t j = 0; j < next_count && j < TD_HOTPLUG_MAX; j++) {
    snprintf(desc[j].name, sizeof(desc[j].name), "%s", next[j].name);
    desc[j].width = (int32_t)next[j].width;
    desc[j].height = (int32_t)next[j].height;
    desc[j].refresh_mhz = next[j].vrefresh * 1000u;
  }
  int applied = td_wl_server_sync_outputs(st->srv, desc, next_count);
  if (applied < 0) {
    fprintf(stderr, "td-compositor: hotplug sync failed (%d)\n", applied);
    return;
  }
  for (uint32_t k = 0; k < evn && k < TD_HOTPLUG_MAX * 2; k++) {
    const char *kind = ev[k].kind == TD_DRM_HOTPLUG_ADDED     ? "added"
                       : ev[k].kind == TD_DRM_HOTPLUG_REMOVED ? "removed"
                                                              : "changed";
    printf("hotplug: %s %s %ux%u@%u\n", kind, ev[k].out.name, ev[k].out.width,
           ev[k].out.height, ev[k].out.vrefresh);
  }
  memcpy(st->hot_snap, next, (size_t)next_count * sizeof(next[0]));
  st->hot_count = next_count;
  if (!st->hot_seen) {
    st->hot_seen = 1;
    printf("hotplug: initial %u output(s), %llu advertised\n", next_count,
           (unsigned long long)td_wl_server_output_count(st->srv));
  } else if (applied > 0) {
    printf("hotplug: applied %d change(s), %llu advertised\n", applied,
           (unsigned long long)td_wl_server_output_count(st->srv));
  }
  if (evn > 0 || applied > 0) {
    fflush(stdout);
  }
}

/* One poll: enumerate the card behind the scanout target and apply changes. */
static void hotplug_poll(struct scanout_state *st) {
  td_drm_output_snapshot snap[TD_HOTPLUG_MAX];
  uint32_t n = 0;
  int fd = td_scanout_target_fd(st->target);
  if (fd < 0) {
    fprintf(stderr, "hotplug: no DRM fd from scanout target\n");
    return;
  }
  int rc = td_drm_poll(fd, snap, TD_HOTPLUG_MAX, &n);
  if (rc != TD_OK) {
    fprintf(stderr, "hotplug: connector poll failed (%d)\n", rc);
    return;
  }
  hotplug_apply(st, snap, n);
}

/* `--serve`: host a real Wayland server (no display required) until SIGINT or
 * SIGTERM.  This is the mode that accepts real clients; the bring-up probes are
 * skipped.  With `scanout` the composited scene is page-flipped onto a real KMS
 * output.  Returns the process exit code. */
static uint64_t now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull;
}

/* Inject one pointer move + click and an A key press/release into the focused
 * window (the top-most one).  Used by the QEMU gate's --inject-input to prove a
 * real client receives input through wl_seat. */
/* Rebuild the WM's view of the scene: window i (0 = bottom) gets id i + 1 so
 * the top-most window is always the highest id, which keeps hit-testing and
 * "raise then drag the top window" consistent with the server stack. */
static void wm_sync(td_wm_input *wm, td_wl_server *srv) {
  uint64_t n = td_wl_server_window_count(srv);
  (void)td_wm_input_reset(wm);
  for (uint64_t i = 0; i < n; i++) {
    td_wl_window_info wi;
    if (td_wl_server_window_info(srv, i, &wi) == TD_OK && wi.mapped) {
      (void)td_wm_input_add(wm, i + 1, wi.x, wi.y, wi.width, wi.height);
    }
  }
}

/* One full drag through the WM: press (title bar = move, Alt+edge = resize),
 * two motions, release.  Applies the new geometry to the top window.  Returns
 * the number of applied geometry changes. */
static int wm_drag(td_wl_server *srv, td_wm_input *wm, uint32_t *time_ms,
                   int resize) {
  uint64_t n = td_wl_server_window_count(srv);
  td_wl_window_info wi;
  if (n == 0 || td_wl_server_window_info(srv, n - 1, &wi) != TD_OK) {
    return 0;
  }
  int32_t px = resize ? wi.x + wi.width - 4 : wi.x + 16;
  int32_t py = resize ? wi.y + wi.height - 4 : wi.y + 8;
  wm_sync(wm, srv);
  int raised = 0;
  uint64_t hit = td_wm_input_press(wm, px, py, resize, &raised);
  if (hit == 0) {
    return 0;
  }
  (void)td_wl_server_window_raise(srv, n - 1);
  printf("wm: press window %llu at %d,%d -> %s (raised=%d)\n",
         (unsigned long long)hit, px, py,
         td_wm_input_grab_kind_of(wm) == TD_WM_INPUT_MOVE ? "move" : "resize",
         raised);
  int changes = 0;
  for (int step = 1; step <= 2; step++) {
    td_wm_input_window g;
    int32_t mx = px + step * 45;
    int32_t my = py + step * 25;
    if (td_wm_input_motion(wm, mx, my, &g) != 1) {
      continue;
    }
    if (td_wm_input_grab_kind_of(wm) == TD_WM_INPUT_MOVE) {
      if (td_wl_server_window_move(srv, n - 1, g.x, g.y) == TD_OK) {
        printf("wm: move window %llu -> %d,%d\n", (unsigned long long)g.id,
               g.x, g.y);
        changes++;
      }
    } else {
      int32_t cw = 0, ch = 0;
      uint32_t serial = 0;
      if (td_wl_server_window_request_size(srv, n - 1, g.w, g.h) == TD_OK &&
          td_wl_server_last_window_configure(srv, &cw, &ch, &serial) == TD_OK) {
        printf("wm: resize window %llu -> %dx%d (configure serial=%u)\n",
               (unsigned long long)g.id, cw, ch, serial);
        changes++;
      }
    }
    *time_ms += 2;
  }
  td_wm_input_grab ended = td_wm_input_release(wm);
  printf("wm: release (%s) changes=%d\n",
         ended == TD_WM_INPUT_MOVE ? "move" : "resize", changes);
  fflush(stdout);
  return changes;
}

/* M6 lock-screen bring-up: type the configured test password into whatever
 * layer currently owns the keyboard (the lock surface). */
static void inject_lock_keys(td_wl_server *srv, uint32_t *time_ms) {
  static const uint32_t keys[3] = {20, 32, 28}; /* t, d, Enter */
  int sent = 0;
  for (size_t i = 0; i < 3; i++) {
    sent += td_wl_server_seat_key(srv, (*time_ms)++, keys[i], 1);
    sent += td_wl_server_seat_key(srv, (*time_ms)++, keys[i], 0);
  }
  printf("inject-lock: sent=%d\n", sent);
  fflush(stdout);
}

static void inject_input_once(td_wl_server *srv, uint32_t *time_ms,
                              int close_tab) {
  uint64_t n = td_wl_server_window_count(srv);
  td_wl_window_info wi;
  if (n == 0 || td_wl_server_window_info(srv, n - 1, &wi) != TD_OK) {
    return;
  }
  double x = (double)wi.x + (double)wi.width / 2.0;
  double y = (double)wi.y + (double)wi.height / 2.0;
  int motion = td_wl_server_seat_pointer_motion(srv, (*time_ms)++, x, y);
  int press = td_wl_server_seat_pointer_button(
      srv, (*time_ms)++, 0x110, 1 /* pressed */);
  int release = td_wl_server_seat_pointer_button(
      srv, (*time_ms)++, 0x110, 0 /* released */);
  int key_press = td_wl_server_seat_key(srv, (*time_ms)++, 30,
                                        1 /* pressed */);
  int key_release = td_wl_server_seat_key(srv, (*time_ms)++, 30,
                                          0 /* released */);
  int ctrl_close = 0;
  if (close_tab) {
    /* Ctrl+W on the last tab must close the visible window; observing the
     * window count drop proves the focused client processed the key. */
    (void)td_wl_server_seat_key(srv, (*time_ms)++, 29, 1);
    ctrl_close = td_wl_server_seat_key(srv, (*time_ms)++, 17, 1);
    (void)td_wl_server_seat_key(srv, (*time_ms)++, 17, 0);
    (void)td_wl_server_seat_key(srv, (*time_ms)++, 29, 0);
  }
  printf("inject: motion=%d button=%d/%d key=%d/%d ctrl_w=%d\n", motion,
         press, release, key_press, key_release, ctrl_close);
  fflush(stdout);
}

/* --- real input: /dev/input evdev devices -> wl_seat (--evdev) ---
 *
 * The device bytes are decoded by libtd-input's pure td_evdev_parse(); this
 * glue only routes KEY/REL/ABS records to the same seat entry points the QEMU
 * injector uses, so a real virtio-keyboard/virtio-tablet and the scripted gate
 * exercise one code path.  Absolute axes (tablets/touchscreens) are scaled with
 * td_evdev_axis_to_screen(); relative motion accumulates and is clamped to the
 * scanout size. */
struct evdev_state {
  td_wl_server *srv;
  int fds[TD_EVDEV_MAX_DEVICES];
  size_t count;
  int32_t width;
  int32_t height;
  double px;
  double py;
  int32_t abs_x;
  int32_t abs_y;
  uint32_t depressed;
  uint32_t locked;
  uint32_t time;
  uint64_t keys;
  uint64_t motions;
  uint64_t buttons;
  int announced_key;
  int announced_button;
  int announced_motion;
};

static void evdev_motion(struct evdev_state *es, double x, double y) {
  if (x < 0) {
    x = 0;
  }
  if (y < 0) {
    y = 0;
  }
  if (es->width > 0 && x > es->width - 1) {
    x = es->width - 1;
  }
  if (es->height > 0 && y > es->height - 1) {
    y = es->height - 1;
  }
  es->px = x;
  es->py = y;
  (void)td_wl_server_seat_pointer_motion(es->srv, es->time++, x, y);
  es->motions++;
  if (!es->announced_motion) {
    printf("input: evdev motion x=%d y=%d\n", (int)x, (int)y);
    fflush(stdout);
    es->announced_motion = 1;
  }
}

static void evdev_read(td_loop *loop, int fd, uint32_t events, void *user) {
  (void)loop;
  (void)events;
  struct evdev_state *es = user;
  uint8_t buf[24 * 32];
  ssize_t len = read(fd, buf, sizeof(buf));
  if (len <= 0) {
    return;
  }
  td_input_event ev[32];
  int n = td_evdev_parse(buf, (size_t)len, ev, 32);
  for (int i = 0; i < n; i++) {
    int kind = td_evdev_classify(ev[i].type);
    if (kind == TD_INPUT_KEY) {
      uint16_t code = ev[i].code;
      if (td_evdev_is_button(code)) {
        (void)td_wl_server_seat_pointer_button(es->srv, es->time++,
                                               (uint32_t)code,
                                               ev[i].value ? 1u : 0u);
        es->buttons++;
        if (!es->announced_button) {
          printf("input: evdev button=%u state=%d\n", (unsigned)code,
                 ev[i].value ? 1 : 0);
          fflush(stdout);
          es->announced_button = 1;
        }
        continue;
      }
      uint32_t bit = td_evdev_modifier_bit(code);
      if (bit == 2u) { /* Caps Lock toggles the locked mask on press */
        if (ev[i].value) {
          es->locked ^= 2u;
        }
        (void)td_wl_server_seat_modifiers(es->srv, es->depressed, 0, es->locked,
                                          0);
      } else if (bit != 0) {
        if (ev[i].value) {
          es->depressed |= bit;
        } else {
          es->depressed &= ~bit;
        }
        (void)td_wl_server_seat_modifiers(es->srv, es->depressed, 0, es->locked,
                                          0);
      }
      (void)td_wl_server_seat_key(es->srv, es->time++, (uint32_t)code,
                                  ev[i].value ? 1u : 0u);
      es->keys++;
      if (!es->announced_key) {
        printf("input: evdev key code=%u state=%d\n", (unsigned)code,
               ev[i].value ? 1 : 0);
        fflush(stdout);
        es->announced_key = 1;
      }
    } else if (kind == TD_INPUT_REL) {
      if (ev[i].code == 0) { /* REL_X */
        evdev_motion(es, es->px + ev[i].value * 6, es->py);
      } else if (ev[i].code == 1) { /* REL_Y */
        evdev_motion(es, es->px, es->py + ev[i].value * 6);
      }
    } else if (kind == TD_INPUT_ABS) {
      if (ev[i].code == 0) { /* ABS_X */
        es->abs_x = ev[i].value;
      } else if (ev[i].code == 1) { /* ABS_Y */
        es->abs_y = ev[i].value;
      } else {
        continue; /* pressure/tilt are not pointer position */
      }
      evdev_motion(es, td_evdev_axis_to_screen(es->abs_x, es->width),
                   td_evdev_axis_to_screen(es->abs_y, es->height));
    }
  }
}

/* Open every event node under /dev/input and attach it to the loop.  Returns
 * the number of devices opened (0 is not an error: a headless VM legitimately
 * has none, and the compositor then just has no local seat input). */
static size_t evdev_start(td_loop *loop, struct evdev_state *es,
                          td_wl_server *srv, int32_t width, int32_t height) {
  memset(es, 0, sizeof(*es));
  es->srv = srv;
  es->width = width;
  es->height = height;
  es->px = width > 0 ? width / 2.0 : 0;
  es->py = height > 0 ? height / 2.0 : 0;
  es->time = 1;
  char paths[TD_EVDEV_MAX_DEVICES][TD_EVDEV_PATH_MAX];
  size_t found = td_evdev_scan("/dev/input", paths, TD_EVDEV_MAX_DEVICES);
  for (size_t i = 0; i < found && es->count < TD_EVDEV_MAX_DEVICES; i++) {
    int fd = td_evdev_open(paths[i]);
    if (fd < 0) {
      continue;
    }
    if (td_loop_add(loop, fd, EPOLLIN, evdev_read, es) != TD_OK) {
      close(fd);
      continue;
    }
    es->fds[es->count++] = fd;
  }
  printf("input: evdev %zu/%zu device(s) opened on /dev/input\n", es->count,
         found);
  fflush(stdout);
  return es->count;
}

#define TD_CLIP_DIR "/run/tmos/clipboard"
#define TD_CLIP_HIST TD_CLIP_DIR "/history"
#define TD_CLIP_CMD TD_CLIP_DIR "/cmd"

static void clip_publish(td_clipboard *cb) {
  if (cb == NULL) return;
  FILE *f = fopen(TD_CLIP_HIST, "w");
  if (f == NULL) return;
  size_t n = td_clipboard_history_count(cb);
  for (size_t i = 0; i < n && i < 16; i++) {
    char mime[64], text[512];
    size_t sz = 0;
    if (td_clipboard_history_at(cb, i, mime, sizeof(mime), text,
                                sizeof(text), &sz) == TD_OK &&
        strcmp(mime, "text/plain") == 0) {
      for (char *p = text; *p != '\0'; p++) {
        if (*p == '\n' || *p == '\r') *p = ' ';
      }
      fprintf(f, "%zu\t%s\n", i, text);
    }
  }
  fclose(f);
}

static void clip_command(td_clipboard *cb) {
  if (cb == NULL) return;
  FILE *f = fopen(TD_CLIP_CMD, "r");
  if (f == NULL) return;
  char line[64] = "";
  if (fgets(line, sizeof(line), f) == NULL) {
    fclose(f);
    unlink(TD_CLIP_CMD);
    return;
  }
  fclose(f);
  unlink(TD_CLIP_CMD);
  size_t n = strcspn(line, "\r\n");
  line[n] = '\0';
  if (strncmp(line, "select ", 7) == 0) {
    size_t idx = (size_t)strtoul(line + 7, NULL, 10);
    int rc = td_clipboard_history_select(cb, idx);
    printf("clipboard: select %zu result=%s\n", idx, rc == TD_OK ? "ok" : "error");
    fflush(stdout);
    clip_publish(cb);
  }
}

#define TD_WS_DIR "/run/tmos/workspace"

static int g_ws_active;

static int client_tick_due(uint64_t *next) {
  if (now_ms() < *next) return 0;
  *next = now_ms() + 500;
  return 1;
}

static void ws_command(td_wl_server *srv) {
  FILE *f = fopen(TD_WS_DIR "/cmd", "r");
  if (f == NULL) return;
  char line[32] = "";
  fgets(line, sizeof(line), f);
  fclose(f);
  unlink(TD_WS_DIR "/cmd");
  size_t n = strcspn(line, "\r\n");
  line[n] = '\0';
  if (strcmp(line, "next") == 0) {
    g_ws_active = (g_ws_active + 1) % 4;
  } else if (strcmp(line, "prev") == 0) {
    g_ws_active = (g_ws_active + 3) % 4;
  } else if (strncmp(line, "select ", 7) == 0) {
    int v = atoi(line + 7);
    if (v < 0 || v >= 4) return;
    g_ws_active = v;
  } else {
    return;
  }
  (void)td_wl_server_set_active_workspace(srv, (uint32_t)g_ws_active);
  mkdir(TD_WS_DIR, 0755);
  FILE *st = fopen(TD_WS_DIR "/state", "w");
  if (st != NULL) {
    fprintf(st, "active=%d\ncount=4\nvisible=%llu\n", g_ws_active,
            (unsigned long long)td_wl_server_visible_window_count(srv));
    fclose(st);
  }
  printf("workspace: active=%d visible=%llu\n", g_ws_active,
         (unsigned long long)td_wl_server_visible_window_count(srv));
  fflush(stdout);
}

static int serve(const char *socket_name, int want_scanout,
                 const char *scanout_card, int want_inject,
                 int want_inject_lock, int want_inject_super_l,
                 int want_evdev, int want_auto) {
  td_loop *loop = td_loop_new();
  if (loop == NULL) {
    fprintf(stderr, "td-compositor: cannot allocate event loop\n");
    return 1;
  }
  td_wl_server *srv = td_wl_server_create();
  if (srv == NULL) {
    fprintf(stderr, "td-compositor: cannot create wl_display\n");
    td_loop_free(loop);
    return 1;
  }
  td_wm_input *wm = td_wm_input_create();
  if (wm == NULL) {
    fprintf(stderr, "td-compositor: cannot allocate WM state\n");
    td_wl_server_destroy(srv);
    td_loop_free(loop);
    return 1;
  }
  if (install_globals(srv) != 0) {
    td_wm_input_destroy(wm);
    td_wl_server_destroy(srv);
    td_loop_free(loop);
    return 1;
  }
  int rc = td_wl_server_add_socket(srv, socket_name);
  if (rc != TD_OK) {
    fprintf(stderr,
            "td-compositor: cannot listen on %s (%d); is WAYLAND_DISPLAY "
            "already in use?\n",
            socket_name, rc);
    td_wl_server_destroy(srv);
    td_loop_free(loop);
    return 1;
  }
  rc = td_wl_server_attach(srv, loop);
  if (rc != TD_OK) {
    fprintf(stderr, "td-compositor: cannot attach server to loop (%d)\n", rc);
    td_wl_server_destroy(srv);
    td_loop_free(loop);
    return 1;
  }

  struct scanout_state scanout;
  memset(&scanout, 0, sizeof(scanout));
  scanout.srv = srv;
  if (want_scanout || want_auto) {
    scanout.target = open_scanout(scanout_card);
    if (scanout.target == NULL) {
      if (want_auto) {
        /* A desktop session must still come up on a machine with no drivable
         * output (or when another display server holds DRM master): fall back
         * to the headless server instead of failing the whole session. */
        printf("auto: no drivable DRM output, serving headless\n");
        fflush(stdout);
      } else {
        td_wl_server_destroy(srv);
        td_loop_free(loop);
        return 3;
      }
    }
  }
  if (scanout.target != NULL) {
    scanout.width = (int32_t)td_scanout_target_width(scanout.target);
    scanout.height = (int32_t)td_scanout_target_height(scanout.target);
    uint32_t hz = td_scanout_target_vrefresh(scanout.target);
    printf("scanout: %dx%d on %s (%u Hz, %u ns refresh)\n", scanout.width,
           scanout.height, td_scanout_target_output(scanout.target), hz,
           td_scanout_target_refresh_ns(scanout.target));
    printf("outputs: %llu output(s)\n",
           (unsigned long long)td_wl_server_output_count(srv));
    /* Advertise the real KMS mode to clients (wl_output + xdg-output). */
    if (td_wl_server_set_output_geometry(srv, scanout.width, scanout.height,
                                         (hz > 0 ? hz : 60) * 1000u) == TD_OK) {
      printf("output: advertising %dx%d@%uHz\n", scanout.width, scanout.height,
             hz > 0 ? hz : 60);
    }
    fflush(stdout);
    /* Commits after this point get real page-flip timestamps. */
    td_wl_server_presentation_use_scanout(srv);
    uint64_t refresh_ns = td_scanout_target_refresh_ns(scanout.target);
    if (refresh_ns == 0) {
      refresh_ns = 16666667;
    }
    scanout.frame = td_frame_clock_create(refresh_ns);
    if (scanout.frame != NULL) {
      struct timespec fts;
      clock_gettime(CLOCK_MONOTONIC, &fts);
      uint64_t fnow =
          (uint64_t)fts.tv_sec * 1000000000ull + (uint64_t)fts.tv_nsec;
      (void)td_frame_clock_start(scanout.frame, fnow);
      printf("frame: clock %llu ns (vblank-paced)\n",
             (unsigned long long)refresh_ns);
    }
    uint64_t tick_ms = refresh_ns / 1000000ull;
    if (tick_ms == 0) {
      tick_ms = 1;
    }
    if (td_loop_add_timer(loop, 0, tick_ms, scanout_tick, &scanout) != TD_OK) {
      fprintf(stderr, "td-compositor: cannot add scanout timer\n");
      td_scanout_target_close(scanout.target);
      td_wl_server_destroy(srv);
      td_loop_free(loop);
      return 1;
    }
  }

  /* Real seat input from /dev/input (virtio-keyboard/-tablet in the VM).  In
   * auto mode a machine without devices simply has no local input. */
  struct evdev_state evdev;
  memset(&evdev, 0, sizeof(evdev));
  if (want_evdev) {
    int32_t ew = scanout.target != NULL ? scanout.width : 1920;
    int32_t eh = scanout.target != NULL ? scanout.height : 1080;
    (void)evdev_start(loop, &evdev, srv, ew, eh);
  }

  td_clipboard *clip = td_wl_server_clipboard(srv);
  mkdir(TD_CLIP_DIR, 0755);
  if (clip != NULL) {
    FILE *hf = fopen(TD_CLIP_HIST, "r");
    if (hf != NULL) {
      char hline[512];
      while (fgets(hline, sizeof(hline), hf) != NULL) {
        char *tab = strchr(hline, '\t');
        if (tab == NULL) continue;
        char *txt = tab + 1;
        size_t tl = strcspn(txt, "\r\n");
        txt[tl] = '\0';
        (void)td_clipboard_set(clip, 0, "text/plain", txt, tl);
      }
      fclose(hf);
    }
    if (g_seed_clipboard != NULL) {
      (void)td_clipboard_set(clip, 0, "text/plain", g_seed_clipboard,
                             strlen(g_seed_clipboard));
    }
    clip_publish(clip);
  }
  uint64_t clip_next = now_ms() + 500;

  signal(SIGINT, on_stop_signal);
  signal(SIGTERM, on_stop_signal);

  uint32_t inject_time = 1;
  int inject_round = 0;
  int inject_left = want_inject ? 6 : 0;
  int lock_round = 0;
  uint64_t lock_next = now_ms() + 2000;
  int inject_rounds_done = 0;
  int inject_closed = 0;
  uint64_t inject_next = now_ms() + 1200;
  char last_title[128] = "";

  printf("td-compositor %s serving on WAYLAND_DISPLAY=%s\n",
         TD_MODULE_VERSION, socket_name);
  fflush(stdout);

  while (!g_stop) {
    if (td_loop_run_once(loop, 100) < 0) {
      break;
    }
    /* Report a client arriving/leaving and the scene size once per transition,
     * so a manual run is legible without flooding the log every frame. */
    static uint64_t last_clients = 0;
    static uint64_t last_windows = 0;
    static uint64_t last_layers = 0;
    static uint64_t last_layer_mapped = 0;
    static int32_t last_work_top = -1;
    uint64_t clients = td_wl_server_client_count(srv);
    uint64_t windows = td_wl_server_window_count(srv);
    if (clients != last_clients || windows != last_windows) {
      printf("td-compositor: %llu client(s) connected, %llu window(s), "
             "%llu commit(s)\n",
             (unsigned long long)clients, (unsigned long long)windows,
             (unsigned long long)td_wl_server_commit_count(srv));
      fflush(stdout);
      last_clients = clients;
      last_windows = windows;
    }
    uint64_t layers = td_wl_server_layer_surface_count(srv);
    uint64_t layer_mapped = td_wl_server_layer_mapped_count(srv);
    uint64_t layer_visible = td_wl_server_layer_visible_count(srv);
    if (layers != last_layers || layer_mapped != last_layer_mapped) {
      int32_t et = 0, eb = 0, el = 0, er = 0;
      (void)td_wl_server_layer_exclusive(srv, &et, &eb, &el, &er);
      printf("layer: %llu surface(s), visible=%llu, exclusive top=%d "
             "bottom=%d left=%d right=%d\n",
             (unsigned long long)layers, (unsigned long long)layer_visible, et,
             eb, el, er);
      (void)td_wl_server_set_work_area(srv, et, el, er, eb);
      if (et != last_work_top) {
        printf("work area: top=%d left=%d right=%d bottom=%d\n", et, el, er,
               eb);
        last_work_top = et;
      }
      fflush(stdout);
      last_layers = layers;
      last_layer_mapped = layer_mapped;
    }
    if (windows > 0) {
      td_wl_window_info wi;
      if (td_wl_server_window_info(srv, windows - 1, &wi) == TD_OK &&
          strcmp(wi.title, last_title) != 0) {
        printf("td-compositor: window title \"%s\"\n", wi.title);
        fflush(stdout);
        snprintf(last_title, sizeof(last_title), "%s", wi.title);
      }
    }
    /* Keep the WM's work area on the output minus the panel's exclusive band.
     * The panel maps after the first frames, so re-apply on every change. */
    {
      static int32_t sig[6] = {-1, -1, -1, -1, -1, -1};
      int32_t et = 0, eb = 0, el = 0, er = 0, ow = 0, oh = 0;
      td_wl_output_desc od;
      if (td_wl_server_output_info(srv, 0, &od) == TD_OK) {
        ow = od.width;
        oh = od.height;
      }
      td_wl_server_layer_exclusive(srv, &et, &eb, &el, &er);
      if (ow > 0 && oh > 0 &&
          td_wm_input_set_work_area(wm, el, et, ow - el - er,
                                    oh - et - eb) == TD_OK &&
          (sig[0] != ow || sig[1] != oh || sig[2] != et || sig[3] != eb ||
           sig[4] != el || sig[5] != er)) {
        sig[0] = ow;
        sig[1] = oh;
        sig[2] = et;
        sig[3] = eb;
        sig[4] = el;
        sig[5] = er;
        printf("wm: work area %dx%d at %d,%d (title=24 resize_edge=8)\n",
               ow - el - er, oh - et - eb, el, et);
        fflush(stdout);
      }
    }
    if (want_inject_lock && lock_round < 3 && now_ms() >= lock_next) {
      if (want_inject_super_l && lock_round == 0) {
        /* Open the lock screen the way the user does: Mod4 + L. */
        (void)td_wl_server_seat_modifiers(srv, 64, 0, 0, 0);
        (void)td_wl_server_seat_key(srv, inject_time++, 38, 1);
        (void)td_wl_server_seat_key(srv, inject_time++, 38, 0);
        (void)td_wl_server_seat_modifiers(srv, 0, 0, 0, 0);
        printf("inject-lock: super+l sent\n");
        fflush(stdout);
      }
      inject_lock_keys(srv, &inject_time);
      lock_round++;
      lock_next = now_ms() + 1500;
    }
    if (client_tick_due(&clip_next)) {
      if (clip != NULL) clip_command(clip);
      ws_command(srv);
    }
    if (scanout.target != NULL && now_ms() >= scanout.hot_next_ms) {
      scanout.hot_next_ms = now_ms() + 1000;
      hotplug_poll(&scanout);
    }
    if (inject_left > 0 && windows > 0 && now_ms() >= inject_next) {
      if (inject_round == 1) {
        int moved = wm_drag(srv, wm, &inject_time, 0);
        printf("wm: move round applied=%d\n", moved);
      } else if (inject_round == 2) {
        int resized = wm_drag(srv, wm, &inject_time, 1);
        printf("wm: resize round applied=%d\n", resized);
      }
      inject_input_once(srv, &inject_time, inject_left == 1);
      inject_left--;
      inject_round++;
      inject_next = now_ms() + 700;
      if (inject_left == 0) {
        inject_rounds_done = 1;
        printf("inject: all rounds done (last one Ctrl+W)\n");
        fflush(stdout);
      }
    }
    if (inject_rounds_done && !inject_closed && windows == 0) {
      inject_closed = 1;
      printf("inject: window gone after Ctrl+W (client processed the key)\n");
      fflush(stdout);
    }
  }

  printf("td-compositor: shutting down\n");
  if (want_evdev) {
    printf("input: evdev totals keys=%llu motions=%llu buttons=%llu\n",
           (unsigned long long)evdev.keys,
           (unsigned long long)evdev.motions,
           (unsigned long long)evdev.buttons);
  }
  if (scanout.lat_count > 0) {
    printf("latency: samples=%llu avg=%llu.%02llu ms max=%llu.%02llu ms\n",
           (unsigned long long)scanout.lat_count,
           (unsigned long long)((scanout.lat_sum_us / scanout.lat_count) / 1000ull),
           (unsigned long long)(((scanout.lat_sum_us / scanout.lat_count) % 1000ull) / 10ull),
           (unsigned long long)(scanout.lat_max_us / 1000ull),
           (unsigned long long)((scanout.lat_max_us % 1000ull) / 10ull));
  }
  if (scanout.frame != NULL) {
    printf("frame: presented=%llu skipped=%llu interval=%llu ns\n",
           (unsigned long long)td_frame_clock_presented(scanout.frame),
           (unsigned long long)td_frame_clock_skipped(scanout.frame),
           (unsigned long long)td_frame_clock_interval(scanout.frame));
    td_frame_clock_destroy(scanout.frame);
    scanout.frame = NULL;
  }
  if (scanout.target != NULL) {
    printf("scanout: %llu page flip(s)\n",
           (unsigned long long)td_scanout_target_flip_count(scanout.target));
    td_scanout_target_close(scanout.target);
  }
  td_wm_input_destroy(wm);
  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  return 0;
}

static int probe_input(void) {
  char paths[TD_EVDEV_MAX_DEVICES][TD_EVDEV_PATH_MAX];
  size_t n = td_evdev_scan("/dev/input", paths, TD_EVDEV_MAX_DEVICES);
  int openable = 0;
  for (size_t i = 0; i < n; i++) {
    int fd = td_evdev_open(paths[i]);
    if (fd >= 0) {
      openable++;
      close(fd);
    }
  }
  printf("input: %zu device(s), %d openable\n", n, openable);
  return 0;
}

static int probe_drm(void) {
  int found = 0;
  for (int i = 0; i < 10; i++) {
    char path[64];
    snprintf(path, sizeof(path), "/dev/dri/card%d", i);
    int fd = td_drm_open_card(path);
    if (fd < 0) {
      continue;
    }
    found++;
    td_drm_resources res;
    if (td_drm_enumerate(fd, &res) != 0) {
      printf("drm: %s enumerate failed\n", path);
      close(fd);
      continue;
    }
    td_drm_output out;
    td_drm_mode mode;
    if (td_drm_choose_output(&res, &out, &mode) == 0) {
      printf("drm: %s output %s %ux%u@%u -> modeset+pageflip path available\n",
             path, out.name, out.width, out.height, out.vrefresh);
      (void)mode;
    } else {
      printf("drm: %s %u crtc(s), no drivable connected output (scanout not "
             "attempted)\n",
             path, res.count_crtcs);
    }
    td_drm_resources_free(&res);
    close(fd);
  }
  if (found == 0) {
    printf("drm: no /dev/dri/card* present\n");
  }
  return 0;
}

/* Fill a mapped XRGB8888 dumb buffer with a two-axis gradient test scene. */
static void fill_gradient(void *map, uint32_t pitch, uint32_t w, uint32_t h,
                          uint8_t tint) {
  uint8_t *base = map;
  for (uint32_t y = 0; y < h; y++) {
    uint32_t *row = (uint32_t *)(base + (size_t)y * pitch);
    uint8_t g = (h > 1) ? (uint8_t)(y * 255u / (h - 1)) : 0;
    for (uint32_t x = 0; x < w; x++) {
      uint8_t r = (w > 1) ? (uint8_t)(x * 255u / (w - 1)) : 0;
      row[x] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | tint;
    }
  }
}

/* Submit a page-flip and wait for its vblank. */
static int flip_and_wait(int drm_fd, uint32_t crtc_id, uint32_t fb_id) {
  td_flip_state st;
  td_flip_state_init(&st, crtc_id);
  if (td_kms_page_flip(drm_fd, crtc_id, fb_id, TD_KMS_FLIP_EVENT, 1) != 0 ||
      td_flip_state_begin(&st, 1) != 0) {
    printf("scanout: page-flip submit failed\n");
    return -1;
  }
  uint64_t ud = 0;
  if (td_kms_wait_flip(drm_fd, 1000, &ud) != 0) {
    printf("scanout: page-flip wait timed out\n");
    return -1;
  }
  printf("scanout: page-flip completed (user_data=%llu)\n",
         (unsigned long long)ud);
  return 0;
}

/* Native KMS scanout: two dumb buffers, SETCRTC on the first, page-flip to the
 * second.  This is the fallback for drivers that cannot import a Vulkan
 * dma_buf (e.g. virtio-gpu under Mesa llvmpipe). */
static int scanout_dumb(int drm_fd, const td_drm_output *out,
                        const td_drm_mode *mode) {
  td_kms_dumb d[2];
  void *map[2] = {NULL, NULL};
  td_kms_fb fb[2];
  memset(d, 0, sizeof(d));
  memset(fb, 0, sizeof(fb));
  int rc = -1;
  for (int i = 0; i < 2; i++) {
    if (td_kms_dumb_create(drm_fd, out->width, out->height, 32, &d[i]) != 0) {
      printf("scanout: CREATE_DUMB failed\n");
      goto done;
    }
    uint64_t off = 0;
    if (td_kms_dumb_map(drm_fd, &d[i], &off) != 0) {
      printf("scanout: MAP_DUMB failed\n");
      goto done;
    }
    map[i] = mmap(NULL, d[i].size, PROT_READ | PROT_WRITE, MAP_SHARED, drm_fd,
                  (off_t)off);
    if (map[i] == MAP_FAILED) {
      map[i] = NULL;
      printf("scanout: mmap of dumb buffer failed\n");
      goto done;
    }
    fill_gradient(map[i], d[i].pitch, out->width, out->height,
                  i == 0 ? 0x40 : 0xc0);
    fb[i].width = out->width;
    fb[i].height = out->height;
    fb[i].format = TD_KMS_FORMAT_XRGB8888;
    fb[i].plane_count = 1;
    fb[i].handles[0] = d[i].handle;
    fb[i].pitches[0] = d[i].pitch;
    fb[i].offsets[0] = 0;
    fb[i].modifiers[0] = 0; /* linear */
    if (td_kms_addfb2(drm_fd, &fb[i]) != 0) {
      printf("scanout: ADDFB2 (dumb) failed\n");
      goto done;
    }
  }
  printf("scanout: dumb fb=%u for %s %ux%u@%u; setting mode\n", fb[0].fb_id,
         out->name, out->width, out->height, out->vrefresh);
  if (td_kms_set_crtc(drm_fd, out->crtc_id, fb[0].fb_id, out->connector_id,
                      mode) != 0) {
    printf("scanout: SETCRTC failed\n");
    goto done;
  }
  rc = flip_and_wait(drm_fd, out->crtc_id, fb[1].fb_id);

done:
  for (int i = 0; i < 2; i++) {
    if (map[i] != NULL) {
      munmap(map[i], d[i].size);
    }
    if (d[i].handle != 0) {
      td_kms_dumb_destroy(drm_fd, d[i].handle);
    }
    if (fb[i].fb_id != 0) {
      td_kms_rmfb(drm_fd, fb[i].fb_id);
    }
  }
  return rc;
}

static int try_scanout(void) {
  const char *const *cands = td_render_icd_candidates();

  /* find a card with a drivable connected output */
  int drm_fd = -1;
  td_drm_resources res;
  td_drm_output out;
  td_drm_mode mode;
  for (int i = 0; i < 10 && drm_fd < 0; i++) {
    char path[64];
    snprintf(path, sizeof(path), "/dev/dri/card%d", i);
    int fd = td_drm_open_card(path);
    if (fd < 0) {
      continue;
    }
    td_drm_resources r;
    if (td_drm_enumerate(fd, &r) != 0) {
      close(fd);
      continue;
    }
    if (td_drm_choose_output(&r, &out, &mode) == 0) {
      drm_fd = fd;
      res = r;
      break;
    }
    td_drm_resources_free(&r);
    close(fd);
  }
  if (drm_fd < 0) {
    printf("scanout: no drivable connected output; modeset/pageflip not "
           "attempted\n");
    return 0;
  }

  /* open a Vulkan device that supports dmabuf export */
  td_vk_icd vk;
  int have_vk = 0;
  td_vk_instance inst = NULL;
  td_vk_physdev phys = NULL;
  td_vk_device dev = NULL;
  td_vk_queue q = NULL;
  uint32_t fam = 0;
  for (size_t i = 0; cands[i] != NULL && !have_vk; i++) {
    if (td_vk_load(cands[i], &vk) != 0) {
      continue;
    }
    if (td_vk_create_instance(&vk, "td-compositor", &inst) != 0) {
      td_vk_unload(&vk);
      continue;
    }
    uint32_t n = 0;
    if (td_vk_enumerate_physdevs(&vk, inst, &phys, 1, &n) != 0 || n == 0) {
      td_vk_destroy_instance(&vk, inst);
      td_vk_unload(&vk);
      continue;
    }
    if (td_vk_create_device(&vk, inst, phys, td_vk_scanout_device_extensions(),
                            4, &dev, &q, &fam) != 0) {
      td_vk_destroy_instance(&vk, inst);
      td_vk_unload(&vk);
      continue;
    }
    have_vk = 1;
  }
  int scanned = 0;
  if (!have_vk) {
    printf("scanout: no Vulkan device with dmabuf export; trying dumb buffer\n");
  } else {
    const uint64_t mods[1] = {TD_DRM_FORMAT_MOD_LINEAR};
    td_vk_scanout_image img;
    if (td_vk_create_scanout_image(&vk, inst, phys, dev, out.width, out.height,
                                   TD_VK_FORMAT_B8G8R8A8_UNORM, mods, 1,
                                   &img) != 0) {
      printf("scanout: Vulkan scanout image creation failed\n");
    } else {
      uint32_t handle = 0;
      if (td_kms_prime_fd_to_handle(drm_fd, img.dmabuf_fd, &handle) != 0) {
        printf("scanout: PRIME import into DRM failed (%s)\n",
               strerror(errno));
      } else {
        td_scanout_buffer buf;
        td_kms_fb fb;
        td_vk_scanout_to_buffer(&img, &buf);
        if (td_scanout_buffer_to_fb(&buf, handle, &fb) != 0) {
          printf("scanout: framebuffer build failed\n");
        } else if (td_kms_addfb2(drm_fd, &fb) != 0) {
          printf("scanout: ADDFB2 failed\n");
        } else {
          printf("scanout: fb=%u for %s %ux%u@%u; setting mode\n", fb.fb_id,
                 out.name, out.width, out.height, out.vrefresh);
          if (td_kms_set_crtc(drm_fd, out.crtc_id, fb.fb_id, out.connector_id,
                              &mode) != 0) {
            printf("scanout: SETCRTC failed (no display driven)\n");
          } else if (flip_and_wait(drm_fd, out.crtc_id, fb.fb_id) == 0) {
            scanned = 1;
          }
        }
      }
      td_vk_destroy_scanout_image(&vk, dev, &img);
    }
    td_vk_destroy_device(&vk, dev);
    td_vk_destroy_instance(&vk, inst);
    td_vk_unload(&vk);
  }

  if (!scanned) {
    printf("scanout: native KMS dumb-buffer path\n");
    scanout_dumb(drm_fd, &out, &mode);
  }

  td_drm_resources_free(&res);
  close(drm_fd);
  return 0;
}

static int probe_vulkan(void) {
  const char *const *cands = td_render_icd_candidates();
  for (size_t i = 0; cands[i] != NULL; i++) {
    td_vk_icd vk;
    if (td_vk_load(cands[i], &vk) != 0) {
      continue;
    }
    td_vk_instance inst = NULL;
    if (td_vk_create_instance(&vk, "td-compositor", &inst) == 0) {
      td_vk_physdev devs[4];
      uint32_t n = 0;
      td_vk_enumerate_physdevs(&vk, inst, devs, 4, &n);
      printf("vulkan: %s instance OK, %u physical device(s)\n", cands[i], n);
      if (n > 0) {
        td_vk_device dev = NULL;
        td_vk_queue q = NULL;
        uint32_t family = 0;
        if (td_vk_create_device(&vk, inst, devs[0], NULL, 0, &dev, &q,
                                &family) == 0) {
          printf("  device OK (graphics family %u)\n", family);
          td_vk_destroy_device(&vk, dev);
        }
      }
      td_vk_destroy_instance(&vk, inst);
    }
    td_vk_unload(&vk);
  }
  return 0;
}

/* `--render-demo`: compose one desktop frame with the libtd-widget stack on a
 * headless Vulkan device — two decorated windows, a top panel, the cursor and
 * the alt-tab switcher popup — then self-check a few pixels.  This proves
 * td-compositor actually drives the widget renderer end to end (it links
 * libtd-widget + libtd-render).  Skipped (exit 0) when no ICD is available. */
static int render_demo(void) {
  td_vkcomp *vk = NULL;
  int rc = td_vkcomp_create(&vk);
  if (rc != TD_OK || vk == NULL) {
    printf("render-demo: no Vulkan compositor device (%d); skipped\n", rc);
    return 0;
  }
  printf("render-demo: device '%s' software=%d\n", td_vkcomp_device_name(vk),
         td_vkcomp_is_software(vk));

  const int32_t W = 320;
  const int32_t H = 200;
  const int32_t CW = 58; /* window content size */
  const int32_t CH = 50;
  uint32_t *px = malloc((size_t)CW * CH * sizeof(*px));
  uint32_t *cp = malloc(12 * 12 * sizeof(*cp));
  if (px == NULL || cp == NULL) {
    free(px);
    free(cp);
    td_vkcomp_destroy(vk);
    return 1;
  }
  for (int i = 0; i < CW * CH; i++) {
    px[i] = 0xFFFF0000u;
  }
  td_texture *tr = td_texture_create_shm(CW, CH, px, CW * 4, 0);
  for (int i = 0; i < CW * CH; i++) {
    px[i] = 0xFF0000FFu;
  }
  td_texture *tb = td_texture_create_shm(CW, CH, px, CW * 4, 0);
  for (int i = 0; i < 12 * 12; i++) {
    cp[i] = 0xFFFFFFFFu;
  }
  td_texture *tc = td_texture_create_shm(12, 12, cp, 12 * 4, 0);
  free(px);
  free(cp);

  td_scene *sc = td_scene_create();
  td_scene_node *a = td_scene_add(sc, TD_LAYER_NORMAL);
  td_scene_node *b = td_scene_add(sc, TD_LAYER_NORMAL);
  if (sc == NULL || a == NULL || b == NULL || tr == NULL || tb == NULL ||
      tc == NULL) {
    printf("render-demo: setup failed\n");
    td_scene_destroy(sc);
    td_texture_destroy(tr);
    td_texture_destroy(tb);
    td_texture_destroy(tc);
    td_vkcomp_destroy(vk);
    return 1;
  }
  td_scene_node_set_geometry(a, 20, 40, 60, 80);
  td_scene_node_set_texture(a, tr);
  td_scene_node_set_geometry(b, 140, 40, 60, 80);
  td_scene_node_set_texture(b, tb);

  td_wm *wm = td_wm_create();
  td_cursor *cur = td_cursor_create();
  if (wm == NULL || cur == NULL) {
    printf("render-demo: setup failed\n");
    td_wm_destroy(wm);
    td_cursor_destroy(cur);
    td_scene_destroy(sc);
    td_texture_destroy(tr);
    td_texture_destroy(tb);
    td_texture_destroy(tc);
    td_vkcomp_destroy(vk);
    return 1;
  }
  td_wm_set_work_area(wm, 0, 0, W, H);
  td_wm_set_gap(wm, 8);
  td_wm_set_reserve(wm, TD_WM_EDGE_TOP, 20);
  td_wm_manage(wm, a);
  td_wm_manage(wm, b);
  td_wm_focus(wm, a);

  td_decor_style st = td_decor_default_style();
  td_decor_colors col = td_decor_default_colors();

  td_cursor_set_texture(cur, tc, 0, 0);
  td_cursor_set_position(cur, 200, 150);

  td_widget_panel panel;
  memset(&panel, 0, sizeof(panel));
  panel.has_color = 1;
  panel.color[0] = 0x1E;
  panel.color[1] = 0x1E;
  panel.color[2] = 0x28;
  panel.color[3] = 0xFF;
  panel.rect = (td_rect){0, 0, W, 20};
  panel.band = TD_PANEL_TOP;

  td_vkcomp_frame *f = NULL;
  rc = td_desktop_render_panels(sc, wm, &st, &col, cur, &panel, 1, vk, W, H,
                                &f);
  int ok = 1;
  if (rc != TD_OK || f == NULL) {
    printf("render-demo: desktop render failed (%d)\n", rc);
    ok = 0;
  } else {
    int32_t fw = 0, fh = 0;
    td_vkcomp_frame_size(f, &fw, &fh);
    uint32_t p_panel = td_vkcomp_frame_pixel(f, 5, 5);
    uint32_t p_red = td_vkcomp_frame_pixel(f, 30, 80);
    uint32_t p_blue = td_vkcomp_frame_pixel(f, 150, 80);
    uint32_t p_cur = td_vkcomp_frame_pixel(f, 205, 155);
    printf(
        "render-demo: desktop %dx%d panel=%08X red=%08X blue=%08X cursor=%08X\n",
        fw, fh, p_panel, p_red, p_blue, p_cur);
    ok = fw == W && fh == H && p_panel == 0x1E1E28FFu &&
         p_red == 0xFF0000FFu && p_blue == 0x0000FFFFu &&
         p_cur == 0xFFFFFFFFu;
    td_vkcomp_frame_free(f);
  }

  td_switcher_style swst = td_switcher_default_style();
  td_switcher *sw = td_switcher_create(wm);
  if (sw == NULL || td_switcher_begin(sw) != TD_OK) {
    printf("render-demo: switcher setup failed\n");
    ok = 0;
  } else {
    td_vkcomp_frame *sf = NULL;
    int src = td_switcher_render(sw, &swst, vk, W, H, &sf);
    if (src != TD_OK || sf == NULL) {
      printf("render-demo: switcher render failed (%d)\n", src);
      ok = 0;
    } else {
      td_rect pr;
      td_switcher_panel_rect(&swst, td_switcher_count(sw), W, H, &pr);
      uint32_t p_sw = td_vkcomp_frame_pixel(sf, pr.x, pr.y);
      printf("render-demo: switcher panel=%08X at (%d,%d)\n", p_sw, pr.x, pr.y);
      td_vkcomp_frame_free(sf);
    }
  }

  td_switcher_destroy(sw);
  td_cursor_destroy(cur);
  td_wm_destroy(wm);
  td_scene_destroy(sc);
  td_texture_destroy(tr);
  td_texture_destroy(tb);
  td_texture_destroy(tc);
  td_vkcomp_destroy(vk);
  printf("render-demo: %s\n", ok ? "OK" : "FAIL");
  return ok ? 0 : 1;
}

int main(int argc, char **argv) {
  if (argc > 1 && strcmp(argv[1], "--version") == 0) {
    printf("%s %s\n", TD_MODULE_NAME, TD_MODULE_VERSION);
    return 0;
  }
  if (argc > 1 && strcmp(argv[1], "--stub") == 0) {
    (void)td_core_module_info();
    (void)td_render_module_info();
    (void)td_input_module_info();
    (void)td_wayland_module_info();
    (void)td_widget_module_info();
    printf("%s: stub\n", TD_MODULE_NAME);
    return 0;
  }

  /* `--serve [--socket NAME]`: host the Wayland server.  Socket name defaults
   * to $WAYLAND_DISPLAY, else "wayland-td". */
  const char *serve_socket = NULL;
  int want_serve = 0;
  int want_render_demo = 0;
  int want_scanout = 0;
  int want_inject = 0;
  int want_inject_lock = 0;
  int want_inject_super_l = 0;
  int want_evdev = 0;
  int want_auto = 0;
  const char *scanout_card = NULL;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--serve") == 0) {
      want_serve = 1;
    } else if (strcmp(argv[i], "--render-demo") == 0) {
      want_render_demo = 1;
    } else if (strcmp(argv[i], "--socket") == 0 && i + 1 < argc) {
      serve_socket = argv[++i];
    } else if (strcmp(argv[i], "--scanout") == 0) {
      want_scanout = 1;
    } else if (strcmp(argv[i], "--seed-clipboard") == 0 && i + 1 < argc) {
      g_seed_clipboard = argv[++i];
    } else if (strcmp(argv[i], "--evdev") == 0) {
      want_evdev = 1;
    } else if (strcmp(argv[i], "--auto") == 0) {
      /* Desktop mode: use a drivable output and /dev/input when present, and
       * still serve when neither is (headless VM, another DRM master). */
      want_auto = 1;
      want_evdev = 1;
    } else if (strcmp(argv[i], "--inject-input") == 0) {
      want_inject = 1;
    } else if (strcmp(argv[i], "--inject-lock") == 0) {
      want_inject_lock = 1;
    } else if (strcmp(argv[i], "--inject-super-l") == 0) {
      want_inject_super_l = 1;
    } else if (strcmp(argv[i], "--card") == 0 && i + 1 < argc) {
      scanout_card = argv[++i];
    } else if (strcmp(argv[i], "--help") == 0) {
      printf("usage: %s [--version|--stub|--render-demo|--serve [--socket "
             "NAME] [--scanout [--card PATH]] [--evdev] [--auto] "
             "[--inject-input] [--inject-lock] [--inject-super-l]]\n",
             TD_MODULE_NAME);
      return 0;
    } else {
      fprintf(stderr, "%s: unknown argument '%s'\n", TD_MODULE_NAME, argv[i]);
      return 2;
    }
  }
  if (want_render_demo) {
    return render_demo();
  }
  if (want_serve) {
    if (serve_socket == NULL) {
      serve_socket = getenv("WAYLAND_DISPLAY");
    }
    if (serve_socket == NULL || serve_socket[0] == '\0') {
      serve_socket = "wayland-td";
    }
    return serve(serve_socket, want_scanout, scanout_card, want_inject,
                 want_inject_lock, want_inject_super_l, want_evdev, want_auto);
  }

  /* link every declared dependency (proves the dep chain links) */
  (void)td_core_module_info();
  (void)td_render_module_info();
  (void)td_input_module_info();
  (void)td_wayland_module_info();
  (void)td_widget_module_info();

  printf("%s %s bring-up\n", TD_MODULE_NAME, TD_MODULE_VERSION);

  td_seat seat;
  td_seat_init(&seat, 0, "seat0");
  if (td_seat_acquire(&seat) == 0) {
    printf("seat: %s (%s)\n", td_seat_state_name(seat.state), seat.seat);
  }

  probe_drm();
  probe_vulkan();
  probe_input();
  try_scanout();

  td_seat_release(&seat);
  printf("bring-up complete\n");
  return 0;
}
