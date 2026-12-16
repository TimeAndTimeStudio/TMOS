/* td-wayland.h — public header for libtd-wayland (phase M2).
 *
 * `libtd-wayland` wraps a bare libwayland-server: it owns the `wl_display`
 * and, crucially, binds the display's event loop into a libtd-core epoll loop
 * so the compositor has a single reactor (M2 task 1).  Higher-level protocol
 * objects (wl_compositor, xdg-shell, shm, ...) are layered on top in later
 * slices.
 */
#ifndef TD_WAYLAND_H
#define TD_WAYLAND_H

#include <stdint.h>

#include "td-loop.h"
#include "td-module.h"

#define TD_WAYLAND_ABI_VERSION 1u

TD_MODULE_DECLARE(td_wayland_module_info);

/* Returns 0 when this module's libtd-core dependency satisfies its ABI guard. */
int td_wayland_selftest(void);

/* Opaque: callers that do not include wayland-server.h only see pointers. */
struct wl_display;
struct wl_client;

typedef struct td_wl_server td_wl_server;

/* Create a wl_display with its own event loop.  NULL on allocation failure. */
td_wl_server *td_wl_server_create(void);

/* Tear down the display (releasing every client) and unlink its sockets. */
void td_wl_server_destroy(td_wl_server *srv);

/* Create the AF_UNIX listening socket `$XDG_RUNTIME_DIR/<name>` plus its lock
 * file, so a libwayland client can `wl_display_connect(name)`.  Returns TD_OK,
 * TD_ERR_INVALID for bad args, TD_ERR_BUSY when the name is already locked, or
 * TD_ERR_IO on other failures. */
int td_wl_server_add_socket(td_wl_server *srv, const char *name);

/* Bind the display's event loop into a libtd-core loop.  When Wayland traffic
 * arrives the loop dispatches it and flushes pending replies to clients.
 * Returns TD_OK, TD_ERR_INVALID for bad args, or TD_ERR_BUSY if already
 * attached. */
int td_wl_server_attach(td_wl_server *srv, td_loop *loop);

/* Unbind from the libtd-core loop.  Safe to call when not attached. */
void td_wl_server_detach(td_wl_server *srv);

/* Number of currently connected clients. */
uint64_t td_wl_server_client_count(const td_wl_server *srv);

/* Dispatch ready events once (non-blocking) and flush pending replies.  This is
 * what the libtd-core loop callback runs; it is also callable directly. */
int td_wl_server_dispatch(td_wl_server *srv);

/* Flush buffered events to every client. */
int td_wl_server_flush(td_wl_server *srv);

/* Underlying wl_display (NULL when srv is NULL or destroyed). */
struct wl_display *td_wl_server_display(td_wl_server *srv);

/* --- core protocol globals --- */

/* Install the core `wl_compositor` (with `wl_surface`/`wl_region`) and `wl_shm`
 * (with `wl_shm_pool`/`wl_buffer`) globals.  Call once after create and before
 * clients bind.  Returns TD_OK, TD_ERR_INVALID for a bad server, TD_ERR_BUSY if
 * already installed, or TD_ERR_NOMEM. */
int td_wl_server_install_core(td_wl_server *srv);

/* Description of the last shm buffer committed to a surface. */
typedef struct {
  int32_t width;
  int32_t height;
  int32_t stride;
  uint32_t format; /* WL_SHM_FORMAT_* */
} td_wl_commit_info;

/* Total wl_surface.commit requests observed. */
uint64_t td_wl_server_commit_count(const td_wl_server *srv);
/* wl_buffer.release events sent to clients (a buffer was handed back). */
uint64_t td_wl_server_release_count(const td_wl_server *srv);

/* Total wl_shm buffers created by clients. */
uint64_t td_wl_server_buffer_count(const td_wl_server *srv);

/* Fill `out` with the last committed shm buffer's geometry.  Returns TD_OK,
 * TD_ERR_INVALID for bad args, or TD_ERR_NOTFOUND if nothing was committed. */
int td_wl_server_last_commit(const td_wl_server *srv, td_wl_commit_info *out);

/* --- input globals (wl_seat / wl_output) --- */

/* Install the `wl_seat` global (advertising keyboard + pointer) and the
 * `wl_output` global (one mode).  `install_input` does both; the individual
 * calls allow tests to install one at a time.  Return TD_OK, TD_ERR_INVALID for
 * a bad server, TD_ERR_BUSY if already installed, or TD_ERR_NOMEM. */
int td_wl_server_install_seat(td_wl_server *srv);
int td_wl_server_install_output(td_wl_server *srv);

/* Set the advertised output geometry/refresh (wl_output mode +
 * zxdg_output_v1 logical_size).  Call it before clients bind (e.g. after the
 * compositor opens the real KMS mode).  Defaults 1920x1080@60.  Returns TD_OK
 * or TD_ERR_INVALID for a bad server/size. */
int td_wl_server_set_output_geometry(td_wl_server *srv, int32_t width,
                                     int32_t height, uint32_t refresh_mhz);

/* Reserve a work-area inset (e.g. a top panel's exclusive zone).  New toplevels
 * are placed inside it; negative values are rejected.  Fill any out pointer via
 * td_wl_server_work_area(). */
int td_wl_server_set_work_area(td_wl_server *srv, int32_t top, int32_t left,
                               int32_t right, int32_t bottom);
void td_wl_server_work_area(const td_wl_server *srv, int32_t *top, int32_t *left,
                            int32_t *right, int32_t *bottom);

/* Live input objects across all clients (for tests / compositor bookkeeping). */
uint64_t td_wl_server_keyboard_count(const td_wl_server *srv);
uint64_t td_wl_server_pointer_count(const td_wl_server *srv);

/* Input injection: the compositor's libtd-input glue calls these to forward
 * device events to clients.  `state` is WL_KEYBOARD_KEY_STATE_*.  They return
 * the number of objects the event was sent to (>= 0), or a TD_ERR_* code.
 * Until xdg-shell maps surfaces there is no focus routing, so events are
 * broadcast to every keyboard/pointer of the seat. */
int td_wl_server_seat_key(td_wl_server *srv, uint32_t time, uint32_t key,
                          uint32_t state);

/* Send wl_keyboard.modifiers to the same client seat_key() would reach (grab
 * owner, layer keyboard owner, focused window, or everyone with no windows).
 * Lets accelerators like Super+L work in fixtures and the QEMU injector. */
int td_wl_server_seat_modifiers(td_wl_server *srv, uint32_t depressed,
                                uint32_t latched, uint32_t locked,
                                uint32_t group);
int td_wl_server_seat_pointer_motion(td_wl_server *srv, uint32_t time,
                                     double x, double y);

/* Counters of dispatched keyboard-key / pointer events, and the last key seen
 * (key code + WL_KEYBOARD_KEY_STATE_*) or pointer position. */
uint64_t td_wl_server_key_count(const td_wl_server *srv);
uint64_t td_wl_server_pointer_event_count(const td_wl_server *srv);

/* CLOCK_MONOTONIC timestamp (ns) of the last seat input (key/pointer), or 0.
 * Used by the compositor to measure input-to-present latency. */
uint64_t td_wl_server_last_input_time_ns(const td_wl_server *srv);
/* Pure: microseconds between a present/vblank and the input that caused it.
 * Returns 0 for invalid arguments or a present timestamp older than the input. */
uint64_t td_wl_input_latency_us(uint64_t present_ns, uint64_t input_ns);
int td_wl_server_last_input(const td_wl_server *srv, uint32_t *key,
                            uint32_t *state, double *x, double *y);

/* --- xdg-shell (xdg_wm_base -> xdg_surface -> xdg_toplevel/xdg_popup) --- */

/* Install the `xdg_wm_base` global (advertised at v6).  Returns TD_OK,
 * TD_ERR_INVALID for a bad server, TD_ERR_BUSY if already installed, or
 * TD_ERR_NOMEM. */
int td_wl_server_install_xdg(td_wl_server *srv);

/* Observable xdg-shell activity. */
uint64_t td_wl_server_xdg_configure_count(const td_wl_server *srv);
uint64_t td_wl_server_xdg_ack_count(const td_wl_server *srv);
uint64_t td_wl_server_xdg_toplevel_count(const td_wl_server *srv);
uint64_t td_wl_server_xdg_popup_count(const td_wl_server *srv);
uint64_t td_wl_server_xdg_pong_count(const td_wl_server *srv);

/* Send `xdg_wm_base.ping` to every bound wm_base (liveness check).  Returns the
 * number of clients pinged (>= 0) or a TD_ERR_* code. */
int td_wl_server_xdg_ping(td_wl_server *srv);

/* --- linux-dmabuf (zwp_linux_dmabuf_v1) --- */

#define TD_WL_DMABUF_MAX_PLANES 4

typedef struct {
  uint32_t offset;
  uint32_t stride;
  uint64_t modifier;
  int is_dma_buf; /* verified via DMA_BUF_IOCTL_SYNC */
} td_wl_dmabuf_plane;

/* Geometry of the last dmabuf buffer committed to a surface. */
typedef struct {
  int32_t width;
  int32_t height;
  uint32_t drm_format; /* DRM fourcc */
  uint32_t flags;      /* ZWP_LINUX_BUFFER_PARAMS_V1_FLAGS_* */
  int plane_count;
  td_wl_dmabuf_plane planes[TD_WL_DMABUF_MAX_PLANES];
} td_wl_dmabuf_info;

/* Install the `zwp_linux_dmabuf_v1` global (advertised at v3, formats ARGB8888
 * and XRGB8888, modifier LINEAR).  Returns TD_OK, TD_ERR_INVALID for a bad
 * server, TD_ERR_BUSY if already installed, or TD_ERR_NOMEM. */
int td_wl_server_install_dmabuf(td_wl_server *srv);

/* Total dmabuf wl_buffers created, and buffers that failed validation. */
uint64_t td_wl_server_dmabuf_buffer_count(const td_wl_server *srv);
uint64_t td_wl_server_dmabuf_failed_count(const td_wl_server *srv);

/* Fill `out` with the last committed dmabuf buffer's geometry.  Returns TD_OK,
 * TD_ERR_INVALID for bad args, or TD_ERR_NOTFOUND if no dmabuf was committed. */
int td_wl_server_last_dmabuf(const td_wl_server *srv, td_wl_dmabuf_info *out);

/* --- multiple outputs (M3 multi-monitor/hotplug) --- */

typedef struct {
  uint32_t id;
  char name[64];
  int32_t x, y, width, height;
  uint32_t refresh_mhz;
} td_wl_output_desc;

/* Add another wl_output global at logical position (x, y).  Returns its id in
 * *id_out (may be NULL).  TD_OK / TD_ERR_INVALID / TD_ERR_NOMEM. */
int td_wl_server_add_output(td_wl_server *srv, const char *name, int32_t x,
                            int32_t y, int32_t width, int32_t height,
                            uint32_t refresh_mhz, uint32_t *id_out);
/* Remove an output: destroys its wl_output global (clients get global_remove).
 * The primary output can be removed too.  TD_OK / TD_ERR_NOTFOUND. */
int td_wl_server_remove_output(td_wl_server *srv, uint32_t id);

uint64_t td_wl_server_output_count(const td_wl_server *srv);
/* Fill `out` with output `index` in creation order.  TD_OK / TD_ERR_NOTFOUND. */
int td_wl_server_output_info(const td_wl_server *srv, uint64_t index,
                             td_wl_output_desc *out);
/* Reconcile the extra heads advertised by connector polling.  `entries[0]`
 * always describes the primary output that libtd-wayland already installed, so
 * it is never created/removed here; entries 1..count-1 are created, replaced
 * or removed and laid out left-to-right after their predecessors.  A head is
 * kept only when name, size, refresh and position are all unchanged, so the
 * call is idempotent.  Returns the number of wl_outputs created + destroyed
 * (0 when nothing changed) or a negative TD_ERR_* value. */
int td_wl_server_sync_outputs(td_wl_server *srv,
                              const td_wl_output_desc *entries,
                              uint32_t count);

/* Which output covers the logical point (x, y): its id, or 0. */
uint32_t td_wl_server_output_at(const td_wl_server *srv, int32_t x, int32_t y);

/* --- presentation-time (wp_presentation) --- */

/* Fallback refresh period (60 Hz) used when no real scanout clock is bound. */
#define TD_WL_PRESENTATION_REFRESH_NS 16666667u

typedef struct {
  uint64_t tv_sec;     /* CLOCK_MONOTONIC seconds */
  uint32_t tv_nsec;    /* 0..999999999 */
  uint32_t refresh_ns; /* refresh period */
  uint64_t seq;        /* presentation sequence number */
  uint32_t flags;      /* WP_PRESENTATION_FEEDBACK_KIND_* */
} td_wl_presentation_info;

/* Install the `wp_presentation` global (advertised at v1).  Returns TD_OK,
 * TD_ERR_INVALID for a bad server, TD_ERR_BUSY if already installed, or
 * TD_ERR_NOMEM. */
int td_wl_server_install_presentation(td_wl_server *srv);

uint64_t td_wl_server_presentation_feedback_count(const td_wl_server *srv);
uint64_t td_wl_server_presentation_presented_count(const td_wl_server *srv);
uint64_t td_wl_server_presentation_discarded_count(const td_wl_server *srv);

/* Fill `out` with the last presented frame's timing.  Returns TD_OK,
 * TD_ERR_INVALID for bad args, or TD_ERR_NOTFOUND if nothing was presented. */
int td_wl_server_last_presentation(const td_wl_server *srv,
                                   td_wl_presentation_info *out);

/* Bind presentation feedback to the real KMS page-flip clock.  After this call
 * a feedback attached before a commit with a buffer is deferred and fires from
 * td_wl_server_presentation_page_flipped() with the kernel vblank timestamp
 * instead of the synthetic 60 Hz clock.  Commits without a buffer still send
 * `discarded` immediately. */
void td_wl_server_presentation_use_scanout(td_wl_server *srv);

/* Report one completed page flip: send `presented` (CLOCK_MONOTONIC tv_nsec,
 * refresh_ns, seq, VSYNC) to every feedback waiting since the last commit and
 * return how many were sent.  TD_ERR_INVALID for a bad server. */
int td_wl_server_presentation_page_flipped(td_wl_server *srv, uint64_t tv_nsec,
                                           uint32_t refresh_ns, uint64_t seq);

/* Page flips reported through the presentation path. */
uint64_t td_wl_server_presentation_vblank_count(const td_wl_server *srv);

/* --- xdg-decoration (zxdg_decoration_manager_v1) --- */

/* Install the decoration manager (advertised at v1).  The compositor always
 * chooses client-side decorations.  Returns TD_OK / TD_ERR_INVALID /
 * TD_ERR_BUSY / TD_ERR_NOMEM. */
int td_wl_server_install_decoration(td_wl_server *srv);

uint64_t td_wl_server_decoration_count(const td_wl_server *srv);
uint64_t td_wl_server_decoration_configure_count(const td_wl_server *srv);
/* Last mode sent in a configure (1 = client_side, 2 = server_side, 0 = none). */
uint32_t td_wl_server_last_decoration_mode(const td_wl_server *srv);

/* --- viewporter (wp_viewporter) --- */

typedef struct {
  int32_t source_x;      /* wl_fixed_t units; -256 (= -1.0) means unset */
  int32_t source_y;
  int32_t source_width;
  int32_t source_height;
  int32_t dest_width;    /* -1 means unset */
  int32_t dest_height;
} td_wl_viewport_info;

/* Install the viewporter global (advertised at v1).  Returns TD_OK /
 * TD_ERR_INVALID / TD_ERR_BUSY / TD_ERR_NOMEM. */
int td_wl_server_install_viewporter(td_wl_server *srv);

uint64_t td_wl_server_viewport_count(const td_wl_server *srv);

/* Fill `out` with the last crop/scale state set by a client.  Returns TD_OK,
 * TD_ERR_INVALID for bad args, or TD_ERR_NOTFOUND if none was set. */
int td_wl_server_last_viewport(const td_wl_server *srv, td_wl_viewport_info *out);

/* --- fractional-scale-v1 (wp_fractional_scale_manager_v1) --- */

/* Install the fractional-scale manager (advertised at v1).  Clients get a
 * wp_fractional_scale_v1 per surface and are sent `preferred_scale`.  We only
 * emulate one scale (120 = 1.0).  Returns TD_OK / TD_ERR_INVALID /
 * TD_ERR_BUSY / TD_ERR_NOMEM. */
int td_wl_server_install_fractional_scale(td_wl_server *srv);

uint64_t td_wl_server_fractional_scale_count(const td_wl_server *srv);
/* Last preferred scale sent (numerator over 120), or 0 if none. */
uint32_t td_wl_server_last_fractional_scale(const td_wl_server *srv);

/* --- single-pixel-buffer-v1 (wp_single_pixel_buffer_manager_v1) --- */

typedef struct {
  uint32_t r; /* 0..UINT32_MAX, pre-multiplied */
  uint32_t g;
  uint32_t b;
  uint32_t a;
  int32_t width; /* always 1 */
  int32_t height;
} td_wl_solid_buffer_info;

/* Install the single-pixel-buffer manager (advertised at v1).  Returns TD_OK /
 * TD_ERR_INVALID / TD_ERR_BUSY / TD_ERR_NOMEM. */
int td_wl_server_install_single_pixel_buffer(td_wl_server *srv);

uint64_t td_wl_server_single_pixel_buffer_count(const td_wl_server *srv);

/* Fill `out` with the last created single-pixel buffer's colour.  Returns
 * TD_OK, TD_ERR_INVALID for bad args, or TD_ERR_NOTFOUND if none was created. */
int td_wl_server_last_single_pixel_buffer(const td_wl_server *srv,
                                          td_wl_solid_buffer_info *out);

/* --- cursor-shape-v1 (wp_cursor_shape_manager_v1) --- */

/* Install the cursor-shape manager (advertised at v1).  Clients get a
 * wp_cursor_shape_device_v1 for a wl_pointer and call `set_shape`.  We only
 * record the requested shape (there is no rendered cursor yet).  Returns
 * TD_OK / TD_ERR_INVALID / TD_ERR_BUSY / TD_ERR_NOMEM. */
int td_wl_server_install_cursor_shape(td_wl_server *srv);

uint64_t td_wl_server_cursor_shape_device_count(const td_wl_server *srv);
uint64_t td_wl_server_cursor_shape_count(const td_wl_server *srv);
/* Last shape set (WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_*), or 0 if none. */
uint32_t td_wl_server_last_cursor_shape(const td_wl_server *srv);

/* --- windows / focus routing (multi-window scene) --- */

/* A mapped toplevel placed on the output.  `x`/`y` are its position, `width`/
 * `height` the last committed buffer size.  `buffer_kind` is the internal
 * buffer kind (0 when none), `format` its wl_shm/DRM format.  `focused` marks
 * the keyboard-focused window. */
typedef struct {
  int32_t x;
  int32_t y;
  int32_t width;
  int32_t height;
  int mapped;
  int focused;
  int buffer_kind;
  uint32_t format;
  int workspace; /* virtual desktop this window belongs to */
  int visible;   /* 1 when workspace == the server's active workspace */
  char app_id[64];
  char title[128];
} td_wl_window_info;

#define TD_WL_MAX_WORKSPACES 8

/* Index of the active virtual workspace (default 0). */
uint32_t td_wl_server_active_workspace(const td_wl_server *srv);
/* Switch the active workspace.  Windows on other workspaces stop being
 * composited and hit-tested; if the focused window moves off-screen the
 * top-most window on the new workspace is focused instead.
 * TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND (index out of range). */
int td_wl_server_set_active_workspace(td_wl_server *srv, uint32_t index);
/* Read/replace the workspace of one window.  TD_OK / TD_ERR_INVALID /
 * TD_ERR_NOTFOUND. */
int td_wl_server_window_workspace(const td_wl_server *srv, uint64_t index,
                                  uint32_t *out);
int td_wl_server_window_set_workspace(td_wl_server *srv, uint64_t index,
                                      uint32_t workspace);
/* Number of windows that are drawn on the active workspace. */
uint64_t td_wl_server_visible_window_count(const td_wl_server *srv);

/* Number of mapped windows. */
uint64_t td_wl_server_window_count(const td_wl_server *srv);

/* Fill `out` with the window at `index` (0 = bottom-most, count-1 = top-most).
 * Returns TD_OK, TD_ERR_INVALID for bad args, or TD_ERR_NOTFOUND if out of
 * range. */
int td_wl_server_window_info(const td_wl_server *srv, uint64_t index,
                             td_wl_window_info *out);

/* Fill `out` with the top-most window containing the output-space point
 * (x, y).  Returns TD_OK, TD_ERR_INVALID for bad args, or TD_ERR_NOTFOUND. */
int td_wl_server_window_at(const td_wl_server *srv, int32_t x, int32_t y,
                           td_wl_window_info *out);

/* Opaque Wayland object handle (a wl_surface resource). */
struct wl_resource;

/* Return the wl_surface resource of the window at `index` (borrowed; NULL once
 * the client destroys it).  TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND. */
int td_wl_server_window_surface_resource(const td_wl_server *srv,
                                         uint64_t index,
                                         struct wl_resource **out);

/* --- interactive WM (M3): mutate the scene from pointer/keyboard policy --- */

/* Place the window at `index` (0 = bottom) at output-space (x, y).  The client
 * keeps its buffer size; this is the compositor-side move of a drag.
 * TD_OK / TD_ERR_NOTFOUND. */
int td_wl_server_window_move(td_wl_server *srv, uint64_t index, int32_t x,
                             int32_t y);
/* Raise the window to the top of the stack and focus it (click-to-focus /
 * task switching).  TD_OK / TD_ERR_NOTFOUND. */
int td_wl_server_window_raise(td_wl_server *srv, uint64_t index);
/* Ask an xdg_toplevel to resize: sends xdg_toplevel.configure(width, height)
 * plus xdg_surface.configure.  The window size changes when the client commits
 * a buffer of that size.  TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND. */
int td_wl_server_window_request_size(td_wl_server *srv, uint64_t index,
                                     int32_t width, int32_t height);
uint64_t td_wl_server_window_configure_count(const td_wl_server *srv);
/* Last requested size/serial.  TD_OK, or TD_ERR_NOTFOUND before the first. */
int td_wl_server_last_window_configure(const td_wl_server *srv, int32_t *w,
                                       int32_t *h, uint32_t *serial);

/* --- keyboard grab (M3: route keys to a modal client) --- */

/* Route key events to `surface`'s client instead of the focused window until
 * td_wl_server_keyboard_ungrab() with the same serial.  `surface` must be a
 * live wl_surface; a new grab replaces the previous one.  Returns TD_OK,
 * TD_ERR_INVALID (bad args), or TD_ERR_NOTFOUND (surface not a window). */
int td_wl_server_keyboard_grab(td_wl_server *srv, struct wl_resource *surface,
                               uint32_t serial);
/* End the grab.  A stale serial returns TD_ERR_INVALID and leaves the grab
 * active; TD_OK clears it. */
int td_wl_server_keyboard_ungrab(td_wl_server *srv, uint32_t serial);

int td_wl_server_keyboard_grab_active(const td_wl_server *srv);
uint32_t td_wl_server_keyboard_grab_serial(const td_wl_server *srv);
/* Keys delivered while a grab was active, and grabs ended explicitly. */
uint64_t td_wl_server_keyboard_grab_key_count(const td_wl_server *srv);
uint64_t td_wl_server_keyboard_grab_end_count(const td_wl_server *srv);

/* --- pointer grab (M3: drag/move) --- */

/* Route pointer motion/buttons to `surface`'s client (local coordinates) until
 * td_wl_server_pointer_ungrab() with the same serial.  No pointer enter/leave,
 * click-to-focus or raise happens while the grab is active.  Returns TD_OK,
 * TD_ERR_INVALID (bad args), or TD_ERR_NOTFOUND (surface is not a window). */
int td_wl_server_pointer_grab(td_wl_server *srv, struct wl_resource *surface,
                              uint32_t serial);
/* Stale serial -> TD_ERR_INVALID and the grab stays; TD_OK clears it. */
int td_wl_server_pointer_ungrab(td_wl_server *srv, uint32_t serial);

int td_wl_server_pointer_grab_active(const td_wl_server *srv);
uint32_t td_wl_server_pointer_grab_serial(const td_wl_server *srv);
uint64_t td_wl_server_pointer_grab_motion_count(const td_wl_server *srv);
uint64_t td_wl_server_pointer_grab_button_count(const td_wl_server *srv);
uint64_t td_wl_server_pointer_grab_end_count(const td_wl_server *srv);

/* Inject a pointer button event.  When windows are mapped it is routed to the
 * window under the last pointer position, and a press raises + focuses it
 * (click-to-focus).  Returns the number of clients the event was sent to, or
 * TD_ERR_INVALID. */
int td_wl_server_seat_pointer_button(td_wl_server *srv, uint32_t time,
                                     uint32_t button, uint32_t state);

uint64_t td_wl_server_pointer_enter_count(const td_wl_server *srv);
uint64_t td_wl_server_pointer_leave_count(const td_wl_server *srv);
uint64_t td_wl_server_focus_change_count(const td_wl_server *srv);

/* --- GPU compositing (libtd-render / td-vkcomp) --- */

/* Composite the current window scene into a width x height BGRA8 frame on the
 * GPU (Vulkan transfer compositor; see libtd-render's td-vkcomp.h).  Windows are
 * drawn bottom->top using their last committed buffer.  The result is retained
 * on the server and readable via td_wl_server_composited_pixel().  Returns
 * TD_OK, TD_ERR_INVALID for bad args, or TD_ERR_NOTFOUND when no usable ICD is
 * present (callers should treat that as "no GPU compositing available"). */
int td_wl_server_composite(td_wl_server *srv, int32_t width, int32_t height);

/* Pixel of the last composite as 0xRRGGBBAA (0 when never composited or the
 * point is outside the frame). */
uint32_t td_wl_server_composited_pixel(const td_wl_server *srv, int32_t x,
                                       int32_t y);

/* Number of successful composites, and the CLOCK_MONOTONIC timestamp (ns) of the
 * last one (0 before the first). */
uint64_t td_wl_server_composite_count(const td_wl_server *srv);
uint64_t td_wl_server_composite_time_ns(const td_wl_server *srv);

/* Human-readable name of the compositing device ("" when unavailable). */
const char *td_wl_server_composite_device(const td_wl_server *srv);

/* 1 when the compositing device is a software rasteriser. */
int td_wl_server_composite_is_software(const td_wl_server *srv);

/* --- composited cursor (M3) --- */

/* Draw a solid cursor square of `size` px at (x, y) on top of the window scene
 * in the next composites.  `rgba` is 0xRRGGBBAA (alpha is composited as an
 * opaque fill for now).  Returns TD_OK / TD_ERR_INVALID. */
int td_wl_server_set_cursor(td_wl_server *srv, int32_t x, int32_t y,
                            int32_t size, uint32_t rgba);
/* Stop drawing the cursor (state is kept). */
void td_wl_server_hide_cursor(td_wl_server *srv);
/* Current cursor state.  Any out pointer may be NULL.  Returns 1 when visible. */
int td_wl_server_cursor_info(const td_wl_server *srv, int32_t *x, int32_t *y,
                             int32_t *size, uint32_t *rgba);

/* Tightly-packed BGRA8 pixels (top-down, bytes B,G,R,A) of the last composite,
 * for scanout.  Returns NULL when nothing was composited.  `width`/`height`
 * (may be NULL) receive the frame size and `stride` (may be NULL) the row
 * bytes (= width * 4).  The buffer stays owned by the server and is valid until
 * the next composite or destroy. */
const uint8_t *td_wl_server_composited_pixels(const td_wl_server *srv,
                                              int32_t *width, int32_t *height,
                                              size_t *stride);

/* --- wl_subcompositor / wl_subsurface (core protocol) --- */

typedef struct {
  int32_t x;
  int32_t y;
  int sync;       /* 1 = synchronized, 0 = desynchronized */
  int has_parent; /* 1 when the recorded subsurface still has a parent */
} td_wl_subsurface_info;

/* Install the core `wl_subcompositor` global (v1).  Returns TD_OK,
 * TD_ERR_INVALID for a bad server, TD_ERR_BUSY if already installed, or
 * TD_ERR_NOMEM. */
int td_wl_server_install_subcompositor(td_wl_server *srv);

/* Live wl_subsurface objects, and counts of set_position/place requests. */
uint64_t td_wl_server_subsurface_count(const td_wl_server *srv);
uint64_t td_wl_server_subsurface_position_count(const td_wl_server *srv);
uint64_t td_wl_server_subsurface_place_count(const td_wl_server *srv);

/* Fill `out` with the last subsurface placement state.  Returns TD_OK,
 * TD_ERR_INVALID for bad args, or TD_ERR_NOTFOUND if none was set. */
int td_wl_server_last_subsurface(const td_wl_server *srv,
                                 td_wl_subsurface_info *out);

/* --- wl_data_device_manager (clipboard / selection, core protocol) --- */

typedef struct {
  int has_selection;
  char mime[128]; /* first mime type of the current selection */
} td_wl_selection_info;

/* Install the core `wl_data_device_manager` global (v3).  Returns TD_OK,
 * TD_ERR_INVALID for a bad server, TD_ERR_BUSY if already installed, or
 * TD_ERR_NOMEM. */
int td_wl_server_install_data_device(td_wl_server *srv);

/* Live wl_data_source / wl_data_device / wl_data_offer objects. */
uint64_t td_wl_server_data_source_count(const td_wl_server *srv);
uint64_t td_wl_server_data_device_count(const td_wl_server *srv);
uint64_t td_wl_server_data_offer_count(const td_wl_server *srv);

/* Counts of wl_data_offer.receive forwards and wl_data_device.set_selection
 * requests. */
uint64_t td_wl_server_data_receive_count(const td_wl_server *srv);
uint64_t td_wl_server_set_selection_count(const td_wl_server *srv);

/* Fill `out` with the current selection.  Returns TD_OK, TD_ERR_INVALID for bad
 * args, or TD_ERR_NOTFOUND if there is no selection. */
int td_wl_server_selection(const td_wl_server *srv, td_wl_selection_info *out);

/* --- drag-and-drop (wl_data_device.start_drag) --- */

typedef struct {
  int active;
  int dropping;           /* drop sent, waiting for the target's finish */
  int has_target;         /* a window + data device is the current target */
  int32_t x, y;           /* last drag position, output space */
  char app_id[64];        /* target window app id, empty when none */
  char mime[128];         /* mime accepted at the target, empty when none */
  uint32_t action;        /* negotiated wl_data_device_manager action */
} td_wl_drag_info;

/* Counts of start_drag requests and of DnD enter/motion/leave/drop events. */
uint64_t td_wl_server_drag_start_count(const td_wl_server *srv);
uint64_t td_wl_server_drag_enter_count(const td_wl_server *srv);
uint64_t td_wl_server_drag_motion_count(const td_wl_server *srv);
uint64_t td_wl_server_drag_leave_count(const td_wl_server *srv);
uint64_t td_wl_server_drag_drop_count(const td_wl_server *srv);
uint64_t td_wl_server_drag_finished_count(const td_wl_server *srv);
uint64_t td_wl_server_drag_cancel_count(const td_wl_server *srv);
uint64_t td_wl_server_drag_action_count(const td_wl_server *srv);

/* Fill `out` with the current/last drag session.  Returns TD_OK,
 * TD_ERR_INVALID for bad args, or TD_ERR_NOTFOUND if no drag ever started. */
int td_wl_server_drag_info(const td_wl_server *srv, td_wl_drag_info *out);

/* --- xdg-output (zxdg_output_manager_v1) --- */

typedef struct {
  int32_t logical_x;
  int32_t logical_y;
  int32_t width;
  int32_t height;
  char name[64];
  char description[128];
} td_wl_output_info;

/* Install the xdg-output manager (advertised at v3).  There is one virtual
 * output; every zxdg_output_v1 reports its logical geometry + identity.
 * Returns TD_OK / TD_ERR_INVALID / TD_ERR_BUSY / TD_ERR_NOMEM. */
int td_wl_server_install_xdg_output(td_wl_server *srv);

/* Live zxdg_output_v1 objects, and how many were created in total. */
uint64_t td_wl_server_xdg_output_count(const td_wl_server *srv);
uint64_t td_wl_server_xdg_output_created_count(const td_wl_server *srv);

/* Fill `out` with the last logical geometry/identity sent.  Returns TD_OK,
 * TD_ERR_INVALID for bad args, or TD_ERR_NOTFOUND if none was created. */
int td_wl_server_last_xdg_output(const td_wl_server *srv,
                                 td_wl_output_info *out);

/* --- zwp_primary_selection_device_manager_v1 (middle-click paste) --- */

/* Install the primary-selection manager (advertised at v1).  Mirrors the core
 * data-device selection path.  Returns TD_OK / TD_ERR_INVALID / TD_ERR_BUSY /
 * TD_ERR_NOMEM. */
int td_wl_server_install_primary_selection(td_wl_server *srv);

/* Live zwp_primary_selection_{source,device,offer}_v1 objects. */
uint64_t td_wl_server_primary_source_count(const td_wl_server *srv);
uint64_t td_wl_server_primary_device_count(const td_wl_server *srv);
uint64_t td_wl_server_primary_offer_count(const td_wl_server *srv);

/* Counts of offer.receive forwards and device.set_selection requests. */
uint64_t td_wl_server_primary_receive_count(const td_wl_server *srv);
uint64_t td_wl_server_primary_set_selection_count(const td_wl_server *srv);

/* Fill `out` with the current primary selection.  Returns TD_OK, TD_ERR_INVALID
 * for bad args, or TD_ERR_NOTFOUND if there is none. */
int td_wl_server_primary_selection(const td_wl_server *srv,
                                   td_wl_selection_info *out);

/* --- server-owned clipboard store (clipboard persistence + history) --- */
/*
 * The protocol path above forwards wl_data_offer.receive to the source client,
 * so the data disappears when that client exits.  This store is where a
 * compositor keeps its own copy: the regular and primary selections each hold
 * up to TD_CLIPBOARD_MAX_MIME (mime, bytes) entries, and regular text
 * selections are remembered in a small newest-first history for a clipboard UI.
 */

#define TD_CLIPBOARD_MAX_MIME 8
#define TD_CLIPBOARD_MIME_MAX 128
#define TD_CLIPBOARD_MAX_DATA (1024u * 1024u)
#define TD_CLIPBOARD_HISTORY_MAX 8
#define TD_CLIPBOARD_PREVIEW_MAX 64

typedef struct td_clipboard td_clipboard;

td_clipboard *td_clipboard_create(void);
void td_clipboard_destroy(td_clipboard *cb);

/* Store (copying) `data` for `mime` in the regular selection (primary == 0) or
 * the primary selection (primary != 0).  Replaces an existing entry with the
 * same mime.  A regular text/plain* entry is also pushed to the history
 * (newest first, consecutive duplicates collapsed).
 * TD_OK / TD_ERR_INVALID / TD_ERR_NOMEM (entry table or allocation full). */
int td_clipboard_set(td_clipboard *cb, int primary, const char *mime,
                     const void *data, size_t len);

/* Copy the stored bytes for `mime` into `out` (NUL-terminated when it fits).
 * Returns TD_OK, TD_ERR_INVALID for bad args, TD_ERR_NOTFOUND when the mime is
 * not present, or TD_ERR_IO when `cap` is too small.  *out_len (may be NULL)
 * receives the full byte length. */
int td_clipboard_get(const td_clipboard *cb, int primary, const char *mime,
                     void *out, size_t cap, size_t *out_len);

/* Drop every mime entry of one selection.  TD_OK / TD_ERR_INVALID. */
int td_clipboard_clear(td_clipboard *cb, int primary);

/* Number of mime entries in one selection. */
size_t td_clipboard_mime_count(const td_clipboard *cb, int primary);

/* Copy the mime type at `index` into `out`.  TD_OK / TD_ERR_INVALID /
 * TD_ERR_NOTFOUND. */
int td_clipboard_mime_at(const td_clipboard *cb, int primary, size_t index,
                         char *out, size_t cap);

/* Newest-first text history (regular selection only). */
size_t td_clipboard_history_count(const td_clipboard *cb);
int td_clipboard_history_at(const td_clipboard *cb, size_t index, char *mime,
                            size_t mcap, char *preview, size_t pcap,
                            size_t *size);

/* Put history entry `index` back into the regular selection (does not add a
 * duplicate history entry).  TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND. */
int td_clipboard_history_select(td_clipboard *cb, size_t index);

/* Capture a selection from a pipe: read `fd` until EOF (or the TD_CLIPBOARD_MAX_DATA
 * cap) and store the bytes for `mime`.  This is the compositor's tee point — it
 * creates a pipe, hands the write end to wl_data_source.send, then captures the
 * read end here so the data survives the source client.  Does not close `fd`.
 * TD_OK / TD_ERR_INVALID (bad args or oversize) / TD_ERR_NOMEM / TD_ERR_IO. */
int td_clipboard_capture(td_clipboard *cb, int primary, const char *mime,
                         int fd);

/* Like td_clipboard_capture, but also writes every captured byte to `out_fd`
 * (the destination's wl_data_offer fd) as it reads, so the client still gets
 * the selection while the server keeps its copy.  Pass `out_fd` < 0 to capture
 * only.  Same return codes as td_clipboard_capture, plus TD_ERR_IO on a write
 * failure.  Does not close either fd. */
int td_clipboard_capture_to(td_clipboard *cb, int primary, const char *mime,
                            int fd, int out_fd);

/* The compositor's clipboard store (filled from wl_data_offer.receive).  NULL
 * when `srv` is NULL. */
td_clipboard *td_wl_server_clipboard(td_wl_server *srv);
/* Read the store's bytes for `mime` in the regular (primary == 0) or primary
 * selection.  Same return codes as td_clipboard_get. */
int td_wl_server_clipboard_get(const td_wl_server *srv, int primary,
                               const char *mime, void *out, size_t cap,
                               size_t *out_len);
/* Number of stored mime entries in one selection (0 when none). */
size_t td_wl_server_clipboard_mime_count(const td_wl_server *srv,
                                         int primary);

/* --- xdg-activation (xdg_activation_v1) --- */

typedef struct {
  char token[64];
  char app_id[64];
} td_wl_activation_info;

/* Install the xdg-activation manager (advertised at v1).  Lets a client with
 * user interaction lend focus to another surface via a token.  Returns TD_OK /
 * TD_ERR_INVALID / TD_ERR_BUSY / TD_ERR_NOMEM. */
int td_wl_server_install_activation(td_wl_server *srv);

/* Live xdg_activation_token_v1 objects being assembled. */
uint64_t td_wl_server_activation_token_count(const td_wl_server *srv);

/* Counts of tokens that got a `done`, and of `activate` requests seen. */
uint64_t td_wl_server_activation_token_done_count(const td_wl_server *srv);
uint64_t td_wl_server_activation_request_count(const td_wl_server *srv);

/* Fill `out` with the last activation token/app_id observed.  Returns TD_OK,
 * TD_ERR_INVALID for bad args, or TD_ERR_NOTFOUND if none was seen. */
int td_wl_server_last_activation(const td_wl_server *srv,
                                 td_wl_activation_info *out);

/* --- pointer-constraints (zwp_pointer_constraints_v1) --- */

/* Install the pointer-constraints manager (advertised at v1).  lock/confine
 * take effect immediately (locked/confined sent on creation).  Returns TD_OK /
 * TD_ERR_INVALID / TD_ERR_BUSY / TD_ERR_NOMEM. */
int td_wl_server_install_pointer_constraints(td_wl_server *srv);

uint64_t td_wl_server_pointer_lock_count(const td_wl_server *srv);
uint64_t td_wl_server_pointer_lock_active_count(const td_wl_server *srv);
uint64_t td_wl_server_pointer_confine_count(const td_wl_server *srv);
uint64_t td_wl_server_pointer_confine_active_count(const td_wl_server *srv);
uint64_t td_wl_server_locked_pointer_event_count(const td_wl_server *srv);
uint64_t td_wl_server_unlocked_pointer_event_count(const td_wl_server *srv);
uint64_t td_wl_server_confined_pointer_event_count(const td_wl_server *srv);
uint64_t td_wl_server_unconfined_pointer_event_count(const td_wl_server *srv);

/* --- relative-pointer (zwp_relative_pointer_manager_v1) --- */

/* Install the relative-pointer manager (advertised at v1).  Returns TD_OK /
 * TD_ERR_INVALID / TD_ERR_BUSY / TD_ERR_NOMEM. */
int td_wl_server_install_relative_pointer(td_wl_server *srv);

uint64_t td_wl_server_relative_pointer_count(const td_wl_server *srv);
uint64_t td_wl_server_relative_motion_count(const td_wl_server *srv);

/* Fill dx/dy with the last relative_motion vector sent.  Returns TD_OK,
 * TD_ERR_INVALID for bad args, or TD_ERR_NOTFOUND if none was sent. */
int td_wl_server_last_relative_motion(const td_wl_server *srv, int32_t *dx,
                                      int32_t *dy);

/* --- wlr-layer-shell (zwlr_layer_shell_v1) --- */

typedef struct {
  uint32_t layer;      /* ZWLR_LAYER_SHELL_V1_LAYER_* */
  uint32_t anchor;     /* ZWLR_LAYER_SURFACE_V1_ANCHOR_* bitfield */
  int32_t exclusive_zone;
  int32_t margin_top;
  int32_t margin_right;
  int32_t margin_bottom;
  int32_t margin_left;
  uint32_t keyboard_interactivity; /* ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_* */
  uint32_t width;      /* requested size (0 = compositor assigns) */
  uint32_t height;
  int configured;      /* initial configure sent */
  int acked;           /* a configure was acked */
  int mapped;          /* a buffer has been committed */
  int32_t x;           /* composited geometry in output space */
  int32_t y;
  int32_t w;
  int32_t h;
  char namespace[64];
} td_wl_layer_info;

/* Install the `zwlr_layer_shell_v1` global (advertised at v4).  Lets the shell
 * place panels/wallpapers/overlays on named layers.  A layer surface is sent a
 * configure on its first commit; geometry is resolved from anchor + margins.
 * Returns TD_OK / TD_ERR_INVALID / TD_ERR_BUSY / TD_ERR_NOMEM. */
int td_wl_server_install_layer_shell(td_wl_server *srv);

/* Live layer surfaces, and counts of created/configure/ack/map/close. */
uint64_t td_wl_server_layer_surface_count(const td_wl_server *srv);
uint64_t td_wl_server_layer_surface_created_count(const td_wl_server *srv);
uint64_t td_wl_server_layer_configure_count(const td_wl_server *srv);
uint64_t td_wl_server_layer_ack_count(const td_wl_server *srv);
uint64_t td_wl_server_layer_mapped_count(const td_wl_server *srv);
/* Live layer surfaces that currently have a committed buffer (mapped). */
uint64_t td_wl_server_layer_visible_count(const td_wl_server *srv);
uint64_t td_wl_server_layer_closed_count(const td_wl_server *srv);

/* Fill `out` with the last layer surface's state.  Returns TD_OK,
 * TD_ERR_INVALID for bad args, or TD_ERR_NOTFOUND if none was created. */
int td_wl_server_last_layer(const td_wl_server *srv, td_wl_layer_info *out);

/* Sum of exclusive zones per anchored edge over mapped layer surfaces.  Any out
 * pointer may be NULL.  TD_OK / TD_ERR_INVALID. */
int td_wl_server_layer_exclusive(const td_wl_server *srv, int32_t *top,
                                 int32_t *bottom, int32_t *left, int32_t *right);

/* Top-most layer surface containing the output-space point (x, y), across the
 * overlay/top/bottom/background layers (overlay first).  Returns TD_OK,
 * TD_ERR_INVALID, or TD_ERR_NOTFOUND. */
int td_wl_server_layer_at(const td_wl_server *srv, int32_t x, int32_t y,
                          td_wl_layer_info *out);

#endif /* TD_WAYLAND_H */
