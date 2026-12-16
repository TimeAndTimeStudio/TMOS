/* td-wl-internal.h — private state shared by the libtd-wayland server files.
 *
 * Public consumers only see the opaque `td_wl_server` in td-wayland.h.  The
 * protocol implementation (td-wl-core.c) needs the real fields, so the struct
 * lives here.
 */
#ifndef TD_WL_INTERNAL_H
#define TD_WL_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

#include <wayland-server.h>

#include "td-loop.h"
#include "td-wayland.h"

/* The single virtual output's fixed geometry / identity.  Shared by the
 * wl_output global (td-wl-input.c) and the xdg-output global
 * (td-wl-xdg-output.c) so the two views never drift apart. */
#define TD_WL_OUTPUT_WIDTH 1920
#define TD_WL_OUTPUT_HEIGHT 1080
#define TD_WL_OUTPUT_NAME "TD-1"
#define TD_WL_OUTPUT_DESCRIPTION "TD Virtual output TD-1"

struct td_wl_pool;

/* One Wayland output (virtual monitor).  `wl_output` globals are created from
 * these; xdg-output reads the same geometry. */
struct td_wl_output {
  struct td_wl_server *srv;
  uint32_t id;
  char name[64];
  char description[128];
  int32_t x, y, width, height;
  uint32_t refresh_mhz;
  int synced; /* created by td_wl_server_sync_outputs (extra head) */
  struct wl_global *global;
  struct wl_list link; /* td_wl_server.outputs */
};

/* A mapped toplevel placed on the output (the compositing scene).  Kept in
 * srv->windows bottom..top; the tail is the top-most (focused) window. */
struct td_wl_window {
  struct td_wl_server *srv;
  struct td_wl_surface *surface; /* NULL once the wl_surface is gone */
  int32_t x;
  int32_t y;
  int32_t width;  /* last committed buffer size */
  int32_t height;
  int mapped;
  int buffer_kind; /* TD_WL_BUFFER_* of the last commit, or 0 */
  uint32_t buffer_format;
  /* Last committed buffer, retained so the compositor can sample its pixels
   * after the client's wl_buffer.release.  NULL when none, or when the last
   * commit was a detach. */
  struct td_wl_buffer *buffer;
  char app_id[64];
  char title[128];
  int workspace; /* virtual desktop index (0..TD_WL_MAX_WORKSPACES-1) */
  struct wl_list link; /* td_wl_server.windows (bottom..top) */
};

enum td_wl_buffer_kind {
  TD_WL_BUFFER_SHM = 1,
  TD_WL_BUFFER_DMABUF = 2,
  TD_WL_BUFFER_SOLID = 3, /* wp_single_pixel_buffer_v1 (1x1 RGBA) */
};

#define TD_WL_MAX_PLANES 4

struct td_wl_plane {
  int fd; /* owned fd (dma-buf), -1 when unset */
  uint32_t offset;
  uint32_t stride;
  uint64_t modifier;
  int is_dma_buf; /* 1 when DMA_BUF_IOCTL_SYNC confirms a real dma-buf */
};

struct td_wl_buffer {
  int refs;                     /* resource + any surface holding it pending */
  struct wl_resource *resource; /* NULL once the client destroyed it */
  enum td_wl_buffer_kind kind;
  int32_t width;
  int32_t height;
  uint32_t format; /* WL_SHM_FORMAT_* (shm) or DRM fourcc (dmabuf) */
  int32_t stride;  /* shm bytes/row; dmabuf mirrors plane[0].stride */
  /* shm */
  struct td_wl_pool *pool;
  int32_t offset;
  /* dmabuf */
  uint32_t flags; /* ZWP_LINUX_BUFFER_PARAMS_V1_FLAGS_* */
  int n_planes;
  struct td_wl_plane planes[TD_WL_MAX_PLANES];
  /* single-pixel buffer: pre-multiplied RGBA, each 0..UINT32_MAX */
  uint32_t solid_rgba[4];
};

struct td_wl_pool {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  void *data;
  size_t size;
  int refs; /* 1 for the pool object + 1 per live buffer */
};

struct td_wl_surface {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  struct td_wl_buffer *pending;
  struct wl_resource *pending_frame;
  struct td_wl_xdg_surface *xdg;    /* xdg-shell role, or NULL */
  struct td_wl_layer_surface *layer; /* layer-shell role, or NULL */
  struct td_wl_viewport *viewport;  /* wp_viewport, or NULL */
  struct td_wl_fractional_scale *fractional_scale; /* wp_fractional_scale_v1 */
  struct td_wl_window *window;      /* mapped toplevel scene entry, or NULL */
  struct wl_list presentation_feedbacks; /* td_wl_presentation_feedback.link */
  struct td_wl_subsurface *subsurface;   /* wl_subsurface role, or NULL */
  struct wl_list subsurfaces;            /* children: td_wl_subsurface.parent_link */
};

/* wl_subsurface: a wl_surface placed relative to a parent wl_surface.  This
 * slice records the placement state (position/z-order/sync) so the scene model
 * can expose it; child pixels are not yet composited into the parent. */
struct td_wl_subsurface {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  struct td_wl_surface *surface; /* child; NULL once the wl_surface is gone */
  struct td_wl_surface *parent;  /* NULL once the parent is gone */
  int32_t x;
  int32_t y;
  int sync; /* 1 = synchronized (initial), 0 = desynchronized */
  struct wl_list parent_link; /* td_wl_surface.subsurfaces */
  struct wl_list link;        /* td_wl_server.subsurfaces */
};

/* Detach/destroy any wl_subsurface role owned by `surf` (as a child), and
 * detach any children it still parents (idempotent). */
void td_wl_subsurface_strip(struct td_wl_surface *surf);

/* --- wl_data_device_manager (clipboard / selection, core protocol) --- */
#define TD_WL_MAX_MIME 16
#define TD_WL_MIME_LEN 128

/* A wl_data_source offered by a client (the selection / drag source). */
struct td_wl_data_source {
  struct td_wl_server *srv;
  struct wl_resource *resource; /* NULL once the client destroyed it */
  char mimes[TD_WL_MAX_MIME][TD_WL_MIME_LEN];
  int n_mimes;
  uint32_t actions; /* wl_data_device_manager.dnd_action mask */
  struct wl_list link; /* td_wl_server.data_sources */
};

/* A wl_data_offer the server created on a device to represent a selection. */
struct td_wl_data_offer {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  struct td_wl_data_source *source;  /* NULL once the source is gone */
  struct td_wl_data_device *device;  /* owner; NULL once the device is gone */
  char accepted[TD_WL_MIME_LEN];
  int has_accepted;
  int is_drag; /* 1 for a drag-and-drop offer, 0 for a selection offer */
  struct wl_list link; /* td_wl_server.data_offers */
};

/* A pending clipboard tee: the source writes into the pipe read end, a
 * td_loop fd-watch drains it into the destination fd and the store, then
 * finalizes at EOF.  Kept off the synchronous path so the event loop never
 * blocks on a slow/buggy source. */
struct td_wl_capture {
  struct td_wl_server *srv;
  int read_fd;  /* pipe read end (non-blocking, loop-watched), -1 when closed */
  int dest_fd;  /* destination wl_data_offer fd, -1 when closed */
  int primary;  /* 1 for the primary selection, else 0 */
  char mime[TD_WL_MIME_LEN];
  unsigned char *data; /* accumulated bytes (up to TD_CLIPBOARD_MAX_DATA) */
  size_t len;
  size_t cap;
  int overflow;        /* 1 once the selection exceeds the cap */
  struct wl_list link; /* td_wl_server.captures */
};

/* Start an async tee for one receive: `read_fd` is the pipe read end the source
 * writes into, `dest_fd` the destination fd.  On TD_OK ownership of both fds
 * transfers to the server (finalized at EOF); on error neither is closed and the
 * caller falls back to a synchronous forward.  Requires srv->loop/srv->clipboard. */
int td_wl_capture_begin(struct td_wl_server *srv, int read_fd, int dest_fd,
                        int primary, const char *mime);
/* Finalize and free every pending capture (on detach/destroy). */
void td_wl_captures_flush(struct td_wl_server *srv);

/* A wl_data_device bound by a client (one per wl_seat a client binds). */
struct td_wl_data_device {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  struct wl_resource *seat; /* borrowed wl_seat resource (may be NULL) */
  struct wl_list link; /* td_wl_server.data_devices */
};

/* One drag-and-drop session started by wl_data_device.start_drag.  The server
 * owns the session: it picks the data device under the pointer, creates an
 * offer there, and drives enter/motion/drop as the pointer moves. */
struct td_wl_drag {
  struct td_wl_server *srv;
  struct td_wl_data_source *source;  /* NULL once the source is gone */
  struct wl_resource *origin;        /* borrowed wl_surface (drag origin) */
  struct wl_resource *icon;          /* borrowed wl_surface (drag icon), or NULL */
  struct td_wl_window *target;       /* window under the pointer, or NULL */
  struct td_wl_data_device *target_device; /* device receiving DnD events */
  struct td_wl_data_offer *offer;    /* offer created at the target */
  int active;
  int dropping;                      /* drop sent, waiting for finish */
  double x, y;                       /* last drag position (output space) */
  char accepted[TD_WL_MIME_LEN];     /* mime accepted at the target */
  uint32_t action;                   /* negotiated wl_data_device_manager action */
};

/* Feed a pointer position to the active drag (enter/leave/motion). */
void td_wl_dnd_motion(struct td_wl_server *srv, uint32_t time, double x,
                      double y);
/* Feed a pointer button; a release ends the drag with drop or cancel.
 * Returns 1 when a drag session consumed the event. */
int td_wl_dnd_button(struct td_wl_server *srv, uint32_t time, uint32_t button,
                     uint32_t state);
/* Notify the drag that one of its offers was destroyed. */
void td_wl_dnd_offer_destroyed(struct td_wl_server *srv,
                               struct td_wl_data_offer *off);
/* Cancel a drag whose origin/icon surface is being destroyed (before the
 * wl_resource is freed). */
void td_wl_dnd_strip_surface(struct td_wl_server *srv, struct wl_resource *res);

/* zwp_primary_selection_source_v1 offered by a client (middle-click paste). */
struct td_wl_primary_source {
  struct td_wl_server *srv;
  struct wl_resource *resource; /* NULL once the client destroyed it */
  char mimes[TD_WL_MAX_MIME][TD_WL_MIME_LEN];
  int n_mimes;
  struct wl_list link; /* td_wl_server.primary_sources */
};

/* zwp_primary_selection_offer_v1 the server created on a device. */
struct td_wl_primary_offer {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  struct td_wl_primary_source *source; /* NULL once the source is gone */
  struct td_wl_primary_device *device; /* owner; NULL once the device is gone */
  struct wl_list link; /* td_wl_server.primary_offers */
};

/* zwp_primary_selection_device_v1 bound by a client. */
struct td_wl_primary_device {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  struct wl_resource *seat; /* borrowed wl_seat resource (may be NULL) */
  struct wl_list link; /* td_wl_server.primary_devices */
};

/* --- xdg-activation (xdg_activation_v1) --- */
#define TD_WL_TOKEN_LEN 64

/* xdg_activation_token_v1 being assembled by a client. */
struct td_wl_activation_token {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  uint32_t serial;
  char app_id[64];
  int committed;
  struct wl_list link; /* td_wl_server.activation_tokens */
};

/* A committed token string the server will accept once in `activate`. */
struct td_wl_issued_token {
  struct td_wl_server *srv;
  char token[TD_WL_TOKEN_LEN];
  char app_id[64];
  struct wl_list link; /* td_wl_server.issued_tokens */
};

/* xdg_activation_v1 object bound by a client. */
struct td_wl_activation {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  struct wl_list link; /* td_wl_server.activations */
};

/* --- pointer-constraints / relative-pointer --- */

/* zwp_locked_pointer_v1 bound to one wl_pointer. */
struct td_wl_locked_pointer {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  struct wl_resource *surface; /* borrowed; NULL once the wl_surface dies */
  uint32_t lifetime;
  int active;
  struct wl_list link; /* td_wl_server.pc_locks */
};

/* zwp_confined_pointer_v1 bound to one wl_pointer. */
struct td_wl_confined_pointer {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  struct wl_resource *surface; /* borrowed */
  uint32_t lifetime;
  int active;
  struct wl_list link; /* td_wl_server.pc_confines */
};

/* zwp_relative_pointer_v1 created from one wl_pointer. */
struct td_wl_relative_pointer {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  struct wl_resource *pointer; /* borrowed */
  struct wl_list link; /* td_wl_server.rel_pointers */
};

/* wp_fractional_scale_v1 attached to one wl_surface. */
struct td_wl_fractional_scale {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  struct td_wl_surface *surface; /* NULL once unlinked */
};

/* wp_viewport crop/scale state attached to a wl_surface. */
struct td_wl_viewport {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  struct td_wl_surface *surface; /* NULL once unlinked */
  wl_fixed_t src_x;
  wl_fixed_t src_y;
  wl_fixed_t src_w;
  wl_fixed_t src_h;
  int32_t dst_w;
  int32_t dst_h;
};

/* One pending wp_presentation_feedback object, fired by the next commit. */
struct td_wl_presentation_feedback {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  struct td_wl_surface *surface; /* NULL once unlinked */
  struct wl_list link;           /* td_wl_surface.presentation_feedbacks */
  struct wl_list pending_link;   /* td_wl_server.presentation_pending */
  int queued;                    /* waiting for the next real page flip */
  int done;
};

/* xdg-shell role state attached to a wl_surface. */
struct td_wl_toplevel_decoration;

struct td_wl_xdg_surface {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  struct td_wl_surface *surface;   /* back-pointer; NULL once wl_surface dies */
  struct wl_resource *toplevel;    /* xdg_toplevel resource, or NULL */
  struct wl_resource *popup;       /* xdg_popup resource, or NULL */
  struct td_wl_toplevel_decoration *decoration; /* or NULL */
  int constructed;                 /* a toplevel or popup role was created */
  int configured;                  /* initial configure has been sent */
  int acked;                       /* client acked a configure */
  uint32_t last_serial;            /* serial of the last configure */
  char app_id[64];
  char title[128];
};

/* zxdg_toplevel_decoration_v1 bound to one xdg_toplevel. */
struct td_wl_toplevel_decoration {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  struct td_wl_xdg_surface *xdg; /* NULL once orphaned */
  struct wl_list link;           /* td_wl_server.decorations */
};

/* wlr-layer-shell role state attached to a wl_surface (zwlr_layer_surface_v1).
 * The layer/anchor/zone/margin/interactivity are double-buffered by the
 * protocol; we apply the pending values at wl_surface.commit. */
struct td_wl_layer_surface {
  struct td_wl_server *srv;
  struct wl_resource *resource;   /* zwlr_layer_surface_v1, or NULL */
  struct td_wl_surface *surface;  /* back-pointer; NULL once wl_surface dies */
  uint32_t layer;                 /* ZWLR_LAYER_SHELL_V1_LAYER_* */
  uint32_t anchor;                /* ZWLR_LAYER_SURFACE_V1_ANCHOR_* */
  int32_t exclusive_zone;
  int32_t margin_top, margin_right, margin_bottom, margin_left;
  uint32_t keyboard_interactivity;
  uint32_t width, height;         /* requested size (0 = compositor decides) */
  char namespace[64];
  int configured;                 /* initial configure has been sent */
  int acked;                      /* client acked a configure */
  int mapped;                     /* a buffer has been committed */
  uint32_t last_serial;
  /* composited geometry (output-local), set on the first buffer commit */
  int32_t x, y;
  int32_t w, h;
  /* Retained last committed buffer (for compositing the panel/wallpaper). */
  struct td_wl_buffer *buffer;
  int32_t buffer_w, buffer_h;
  struct wl_list link; /* td_wl_server.layer_surfaces */
};

struct td_wl_wm_base {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  struct wl_list link;
};

/* zxdg_output_v1 bound to one wl_output. */
struct td_wl_xdg_output {
  struct td_wl_server *srv;
  struct wl_resource *resource;
  struct wl_resource *output; /* borrowed wl_output resource */
  struct wl_list link;        /* td_wl_server.xdg_outputs */
};

/* Called by the core wl_surface.commit handler before the pending buffer is
 * consumed.  `had_buffer` is non-zero when a buffer is attached.  Returns 0, or
 * -1 after posting a protocol error. */
int td_wl_xdg_on_commit(struct td_wl_surface *surf, int had_buffer);

/* Detach/destroy any xdg role owned by a wl_surface (idempotent). */
void td_wl_xdg_strip_role(struct td_wl_surface *surf);

/* presentation-time hooks: fire pending feedback on the next commit / discard
 * them when the surface is destroyed. */
void td_wl_presentation_on_commit(struct td_wl_surface *surf, int had_buffer);
void td_wl_presentation_on_destroy(struct td_wl_surface *surf);

/* Destroy/unlink the wp_viewport owned by a wl_surface (idempotent). */
void td_wl_viewport_strip(struct td_wl_surface *surf);

/* Destroy/unlink the wp_fractional_scale_v1 owned by a wl_surface
 * (idempotent). */
void td_wl_fractional_scale_strip(struct td_wl_surface *surf);

/* Record a committed single-pixel (solid) buffer's colour on the server. */
void td_wl_solid_remember(struct td_wl_server *srv,
                          const struct td_wl_buffer *buf);

/* Map/update a toplevel window from a committed buffer, then raise + focus it.
 * No-op for non-toplevel surfaces (popups, role-less). */
void td_wl_window_on_commit(struct td_wl_surface *surf,
                            const struct td_wl_buffer *buf);

/* Unlink a window when its wl_surface is destroyed (idempotent). */
void td_wl_window_on_surface_destroy(struct td_wl_surface *surf);

/* Focus `win` (NULL clears focus), sending keyboard enter/leave as needed. */
void td_wl_focus_window(struct td_wl_server *srv, struct td_wl_window *win);
/* Send xdg_toplevel.configure(w,h) + xdg_surface.configure for a toplevel.
 * Used by the interactive WM; returns TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND. */
int td_wl_xdg_request_size(struct td_wl_xdg_surface *xdg, int32_t w,
                           int32_t h);

/* The top-most window containing the output-space point (x, y), or NULL. */
struct td_wl_window *td_wl_window_at_point(struct td_wl_server *srv, double x,
                                           double y);

/* Move `win` to the top of the stacking order. */
void td_wl_window_raise(struct td_wl_window *win);
int td_wl_window_visible(const struct td_wl_window *win);

/* Drop a reference to a buffer, freeing it (and closing dmabuf fds) when the
 * last reference is gone.  Safe on NULL. */
void td_wl_buffer_unref(struct td_wl_buffer *buf);

/* Take a reference to `buf` (for the compositor retaining the last committed
 * buffer).  Safe on NULL. */
void td_wl_buffer_ref(struct td_wl_buffer *buf);

/* Publish `buf` (ownership transferred) as a wl_buffer resource on `client`.
 * Returns the resource, or NULL on allocation failure (caller frees `buf`).
 * `id` may be 0 to have libwayland allocate a server-side id (for the
 * linux-dmabuf `created` event). */
struct wl_resource *td_wl_buffer_publish(struct wl_client *client, int version,
                                         uint32_t id, struct td_wl_buffer *buf);

/* Record a committed dmabuf buffer's geometry/planes on the server. */
void td_wl_dmabuf_remember(struct td_wl_server *srv,
                           const struct td_wl_buffer *buf);

/* Input device objects owned by a client.  Once at least one toplevel is
 * mapped, input is focus-routed (keyboard to the focused window's client,
 * pointer to the client whose window is under the cursor); with no mapped
 * windows it falls back to broadcasting to every object. */
struct td_wl_keyboard {
  struct wl_resource *resource;
  struct td_wl_seat *seat;
  int focused; /* keyboard.enter sent and not yet left */
  struct wl_list link;
};

struct td_wl_pointer {
  struct wl_resource *resource;
  struct td_wl_seat *seat;
  struct td_wl_surface *entered; /* surface of the last pointer.enter, or NULL */
  struct wl_resource *entered_layer; /* layer surface of the last enter, or NULL */
  struct wl_list link;
};

struct td_wl_seat {
  struct td_wl_server *srv;
  struct wl_list keyboards; /* td_wl_keyboard.link */
  struct wl_list pointers;  /* td_wl_pointer.link */
};

struct td_wl_server {
  struct wl_display *display;
  struct wl_event_loop *wl_loop;
  int wl_fd;     /* libwayland's epoll fd */
  td_loop *loop; /* attached libtd-core loop, or NULL */

  int core_installed;
  struct wl_global *compositor_global;
  struct wl_global *shm_global;

  /* Observable commit state (set on wl_surface.commit with a buffer). */
  uint64_t commits;
  uint64_t buffers_created;
  uint64_t releases;
  int have_commit;
  int32_t last_width;
  int32_t last_height;
  int32_t last_stride;
  uint32_t last_format;

  /* --- input (wl_seat / wl_output) --- */
  int seat_installed;
  struct wl_global *seat_global;
  struct td_wl_seat seat;
  uint32_t seat_caps;

  int output_installed;
  struct wl_global *output_global; /* primary output's global (compat) */
  struct wl_list outputs;         /* td_wl_output.link */
  uint32_t next_output_id;

  int keymap_fd;       /* shared XKB_V1 keymap fd, sent to every keyboard */
  size_t keymap_size;

  uint64_t key_events;     /* wl_keyboard.key events dispatched */
  uint64_t last_input_ns;  /* CLOCK_MONOTONIC time of the last injected input */
  uint64_t pointer_events; /* wl_pointer events dispatched */
  uint32_t last_key;
  uint32_t last_key_state;
  wl_fixed_t last_ptr_x;
  wl_fixed_t last_ptr_y;

  /* --- xdg-shell --- */
  int xdg_installed;
  struct wl_global *xdg_wm_base_global;
  struct wl_list xdg_wm_bases; /* td_wl_wm_base.link */
  uint64_t xdg_configures;
  uint64_t xdg_acks;
  uint64_t xdg_toplevels;
  uint64_t xdg_popups;
  uint64_t xdg_pings;
  uint64_t xdg_pongs;

  /* --- linux-dmabuf --- */
  int dmabuf_installed;
  struct wl_global *dmabuf_global;
  uint64_t dmabuf_buffers;
  uint64_t dmabuf_failed;
  int have_dmabuf;
  td_wl_dmabuf_info last_dmabuf;

  /* --- presentation-time --- */
  int presentation_installed;
  struct wl_global *presentation_global;
  uint64_t presentation_requests;
  uint64_t presentation_presented;
  uint64_t presentation_discarded;
  uint64_t presentation_seq;
  uint32_t presentation_refresh_ns;
  int have_presentation;
  td_wl_presentation_info last_presentation;
  /* 1 when a KMS scanout path reports real vblank timestamps; feedbacks are
   * then deferred until td_wl_server_presentation_page_flipped(). */
  int presentation_scanout;
  struct wl_list presentation_pending; /* td_wl_presentation_feedback.pending_link */
  uint64_t presentation_vblanks;

  /* --- xdg-decoration --- */
  int decoration_installed;
  struct wl_global *decoration_global;
  struct wl_list decorations; /* td_wl_toplevel_decoration.link */
  uint64_t decoration_requests;
  uint64_t decoration_configures;
  uint32_t last_decoration_mode;

  /* --- viewporter --- */
  int viewporter_installed;
  struct wl_global *viewporter_global;
  uint64_t viewports_created;
  uint64_t viewport_set_source;
  uint64_t viewport_set_destination;
  int have_viewport;
  td_wl_viewport_info last_viewport;

  /* --- fractional-scale-v1 --- */
  int fractional_scale_installed;
  struct wl_global *fractional_scale_global;
  uint64_t fractional_scale_objects;
  uint32_t last_fractional_scale; /* preferred scale (1/120 units), 0 = none */

  /* --- single-pixel-buffer-v1 --- */
  int single_pixel_installed;
  struct wl_global *single_pixel_global;
  uint64_t single_pixel_buffers;
  int have_solid;
  td_wl_solid_buffer_info last_solid;

  /* --- cursor-shape-v1 --- */
  int cursor_shape_installed;
  struct wl_global *cursor_shape_global;
  uint64_t cursor_shape_devices;
  uint64_t cursor_shape_sets;
  uint32_t last_cursor_shape; /* 0 = none */

  /* --- windows / focus routing (compositing scene) --- */
  struct wl_list windows; /* td_wl_window.link, bottom..top */
  uint64_t windows_mapped;
  uint32_t active_workspace; /* only windows on this index are drawn/focused */
  struct td_wl_window *focused; /* keyboard focus, or NULL */
  uint64_t focus_changes;
  /* Server-initiated toplevel resizes (interactive WM): every
   * td_wl_server_window_request_size() bumps this and records the geometry. */
  uint64_t win_configures;
  int32_t last_win_conf_w;
  int32_t last_win_conf_h;
  uint32_t last_win_conf_serial;
  uint64_t pointer_enters;
  uint64_t pointer_leaves;
  uint64_t buttons;
  /* --- keyboard grab (M3) --- */
  struct wl_resource *kbd_grab_surface; /* borrowed wl_surface, or NULL */
  uint32_t kbd_grab_serial;
  int kbd_grab_active;
  uint64_t kbd_grab_keys;
  uint64_t kbd_grab_ends;
  /* --- pointer grab (M3: drag/move keeps events on one client) --- */
  struct wl_resource *ptr_grab_surface; /* borrowed wl_surface, or NULL */
  uint32_t ptr_grab_serial;
  int ptr_grab_active;
  uint64_t ptr_grab_motions;
  uint64_t ptr_grab_buttons;
  uint64_t ptr_grab_ends;
  int32_t output_width;
  int32_t output_height;
  /* Work area inset (reserved by panels), applied to new window placement. */
  int32_t work_top, work_left, work_right, work_bottom;
  uint32_t output_refresh_mhz; /* wl_output mode refresh (mHz), 60000 default */

  /* --- GPU compositing (libtd-render / td-vkcomp) --- */
  void *vkcomp;          /* lazily created td_vkcomp, or NULL */
  int vkcomp_tried;      /* 1 once creation has been attempted */
  int vkcomp_ready;      /* 1 when vkcomp is usable */
  void *frame;           /* last td_vkcomp_frame, or NULL */
  uint64_t composites;   /* successful composite operations */
  uint64_t composite_time_ns; /* CLOCK_MONOTONIC ns of the last composite */
  /* --- composited software cursor (M3) --- */
  int cursor_visible;
  int32_t cursor_x;
  int32_t cursor_y;
  int32_t cursor_size;
  uint32_t cursor_rgba; /* 0xRRGGBBAA */
  /* Built-in cursor sprite chosen by wp_cursor_shape (16x16 mask; 1 = draw). */
  uint8_t cursor_mask[16 * 16];
  int cursor_sprite_ready;
  uint32_t cursor_sprite_shape;
  /* Coarse rectangle list for the composite (few layers; llvmpipe-safe). */
  struct {
    int32_t x, y, w, h;
  } cursor_rects[8];
  int cursor_nrects;

  /* --- wl_subcompositor / wl_subsurface --- */
  int subcompositor_installed;
  struct wl_global *subcompositor_global;
  struct wl_list subsurfaces; /* td_wl_subsurface.link */
  uint64_t subsurfaces_created;
  uint64_t subsurface_positions;
  uint64_t subsurface_places;
  uint64_t subsurface_sync_sets;
  int have_subsurface;
  int32_t last_subsurface_x;
  int32_t last_subsurface_y;
  int last_subsurface_sync;

  /* --- wl_data_device_manager (clipboard / selection) --- */
  int data_device_installed;
  struct wl_global *data_device_global;
  struct wl_list data_sources; /* td_wl_data_source.link */
  struct wl_list data_devices; /* td_wl_data_device.link */
  struct wl_list data_offers;  /* td_wl_data_offer.link */
  struct td_wl_data_source *selection_source; /* current selection, or NULL */
  uint64_t data_sources_created;
  uint64_t data_devices_created;
  uint64_t data_offers_created;
  uint64_t data_set_selections;
  uint64_t data_start_drags;
  uint64_t data_receives;
  int have_selection;
  char selection_mime[TD_WL_MIME_LEN];
  /* --- drag-and-drop session (wl_data_device.start_drag) --- */
  struct td_wl_drag drag;
  uint64_t dnd_enters;
  uint64_t dnd_motions;
  uint64_t dnd_leaves;
  uint64_t dnd_drops;
  uint64_t dnd_finished;
  uint64_t dnd_cancels;
  uint64_t dnd_actions;
  /* Server-owned clipboard store, filled by the receive-path tee
   * (data_offer_receive / primary_offer_receive). */
  td_clipboard *clipboard;
  struct wl_list captures; /* td_wl_capture.link (pending async tees) */

  /* --- xdg-output (zxdg_output_manager_v1) --- */
  int xdg_output_installed;
  struct wl_global *xdg_output_global;
  struct wl_list xdg_outputs; /* td_wl_xdg_output.link */
  uint64_t xdg_outputs_created;
  uint64_t xdg_output_done;
  int have_xdg_output;
  int32_t last_xdg_logical_x;
  int32_t last_xdg_logical_y;
  int32_t last_xdg_logical_w;
  int32_t last_xdg_logical_h;
  char last_xdg_output_name[64];
  char last_xdg_output_description[128];

  /* --- zwp_primary_selection_device_manager_v1 (middle-click paste) --- */
  int primary_selection_installed;
  struct wl_global *primary_selection_global;
  struct wl_list primary_sources; /* td_wl_primary_source.link */
  struct wl_list primary_devices; /* td_wl_primary_device.link */
  struct wl_list primary_offers;  /* td_wl_primary_offer.link */
  struct td_wl_primary_source *primary_source; /* current, or NULL */
  uint64_t primary_sources_created;
  uint64_t primary_devices_created;
  uint64_t primary_offers_created;
  uint64_t primary_set_selections;
  uint64_t primary_receives;
  int have_primary_selection;
  char primary_selection_mime[TD_WL_MIME_LEN];

  /* --- xdg-activation (xdg_activation_v1) --- */
  int activation_installed;
  struct wl_global *activation_global;
  struct wl_list activation_tokens; /* td_wl_activation_token.link */
  struct wl_list issued_tokens;     /* td_wl_issued_token.link */
  struct wl_list activations;       /* td_wl_activation.link */
  uint64_t activation_tokens_created;
  uint64_t activation_tokens_done;
  uint64_t activation_requests;
  uint64_t activation_token_seq;
  int have_activation;
  char last_activation_token[TD_WL_TOKEN_LEN];
  char last_activation_app_id[64];

  /* --- pointer-constraints (zwp_pointer_constraints_v1) --- */
  int pc_installed;
  struct wl_global *pc_global;
  struct wl_list pc_locks;     /* td_wl_locked_pointer.link */
  struct wl_list pc_confines;  /* td_wl_confined_pointer.link */
  uint64_t pc_locks_created;
  uint64_t pc_confines_created;
  uint64_t pc_locked_events;
  uint64_t pc_unlocked_events;
  uint64_t pc_confined_events;
  uint64_t pc_unconfined_events;

  /* --- relative-pointer (zwp_relative_pointer_manager_v1) --- */
  int rp_installed;
  struct wl_global *rp_global;
  struct wl_list rel_pointers; /* td_wl_relative_pointer.link */
  uint64_t rel_pointers_created;
  uint64_t rel_motion_sent;
  wl_fixed_t last_rel_dx;
  wl_fixed_t last_rel_dy;

  /* --- wlr-layer-shell (zwlr_layer_shell_v1) --- */
  int layer_shell_installed;
  struct wl_global *layer_shell_global;
  struct wl_list layer_surfaces; /* td_wl_layer_surface.link */
  uint64_t layer_surfaces_created;
  uint64_t layer_configures;
  uint64_t layer_acks;
  uint64_t layer_mapped;
  uint64_t layer_closed;
  int have_layer;
  td_wl_layer_info last_layer;
};

/* A pointer lock is active on the seat (motion must be suppressed). */
int td_wl_server_pointer_locked(const td_wl_server *srv);

/* A pointer confine is active on the seat (motion must be clamped). */
int td_wl_server_pointer_confined(const td_wl_server *srv);

/* Clear an active keyboard grab owned by a wl_surface that is being destroyed. */
void td_wl_keyboard_grab_strip_surface(struct td_wl_server *srv,
                                       struct wl_resource *res);

/* Select the built-in cursor sprite for a wp_cursor_shape_v1 shape value
 * (unknown shapes fall back to the arrow). */
void td_wl_cursor_sprite_set_shape(struct td_wl_server *srv, uint32_t shape);

/* Clear an active pointer grab owned by a wl_surface being destroyed. */
void td_wl_pointer_grab_strip_surface(struct td_wl_server *srv,
                                      struct wl_resource *res);

/* Send relative_motion(dx, dy) to every relative pointer on the seat. */
void td_wl_server_emit_relative_motion(td_wl_server *srv, uint32_t time,
                                       wl_fixed_t dx, wl_fixed_t dy);

/* Deactivate + orphan any pointer constraint on `surf`, sending
 * unlocked/unconfined while the constraint resource is still alive. */
void td_wl_pointer_constraints_strip(struct td_wl_surface *surf);

/* Top-most mapped layer surface containing the point, or NULL. */
struct td_wl_layer_surface *td_wl_layer_surface_at(struct td_wl_server *srv,
                                                   int32_t x, int32_t y);

/* Mapped TOP/OVERLAY layer that asked for keyboard interactivity (overlay
 * first), or NULL.  Keys are routed to its client ahead of the focused window. */
struct td_wl_layer_surface *td_wl_layer_keyboard_owner(struct td_wl_server *srv);

/* layer-shell hooks: on a wl_surface.commit, send the initial configure (once)
 * and map/update the layer surface's geometry when a buffer is committed.
 * Returns 0, or non-zero after posting a protocol error. */
int td_wl_layer_on_commit(struct td_wl_surface *surf, int had_buffer);

/* Detach/destroy any layer-shell role owned by a wl_surface (idempotent). */
void td_wl_layer_strip(struct td_wl_surface *surf);

#endif /* TD_WL_INTERNAL_H */