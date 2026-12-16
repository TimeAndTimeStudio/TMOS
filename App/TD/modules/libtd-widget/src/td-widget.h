/* td-widget.h — public header for libtd-widget (phase M3: scene graph).
 *
 * `libtd-widget` owns the scene graph the compositor renders: an ordered set of
 * nodes grouped into layers, plus damage tracking so a frame only redraws what
 * changed.  Texture upload / drawing on top of libtd-render arrives in later
 * slices; this header models the graph and its bookkeeping.
 */
#ifndef TD_WIDGET_H
#define TD_WIDGET_H

#include <stdint.h>

#include "td-module.h"

#define TD_WIDGET_ABI_VERSION 1u

TD_MODULE_DECLARE(td_widget_module_info);

/* Returns 0 when this module's libtd-core dependency satisfies its ABI guard. */
int td_widget_selftest(void);

/* ---------------------------------------------------------------- scene */

/* Render layers, painted in this order (BACKGROUND first, LOCK last/top). */
typedef enum {
  TD_LAYER_BACKGROUND = 0,
  TD_LAYER_BOTTOM,
  TD_LAYER_NORMAL,
  TD_LAYER_TOP,
  TD_LAYER_OVERLAY,
  TD_LAYER_LOCK,
  TD_LAYER_COUNT
} td_widget_layer;

/* A damage rectangle in output-space pixels. */
typedef struct {
  int32_t x;
  int32_t y;
  int32_t w;
  int32_t h;
} td_rect;

typedef struct td_scene td_scene;
typedef struct td_scene_node td_scene_node;
typedef struct td_texture td_texture;

/* A snapshot of one node's state. */
typedef struct {
  uint64_t id;
  td_widget_layer layer;
  int32_t x;
  int32_t y;
  int32_t w;
  int32_t h;
  int visible;
  int opaque;
  const td_texture *texture; /* NULL = none (use color instead) */
  int has_color;             /* non-zero when color is set */
  uint8_t color[4];          /* straight-alpha RGBA, 0..255 */
} td_scene_node_info;

/* Create/destroy a scene (destroy frees every node). */
td_scene *td_scene_create(void);
void td_scene_destroy(td_scene *s);

/* Number of nodes in the scene. */
uint64_t td_scene_node_count(const td_scene *s);

/* Add a node on `layer` (on top of that layer).  NULL on bad args / OOM. */
td_scene_node *td_scene_add(td_scene *s, td_widget_layer layer);

/* Remove `n` (its rect is marked damaged).  NULL-safe. */
void td_scene_remove(td_scene *s, td_scene_node *n);

/* Mutators.  Each marks the affected area damaged.  Return TD_OK or
 * TD_ERR_INVALID for bad args / bad layer. */
int td_scene_node_set_geometry(td_scene_node *n, int32_t x, int32_t y, int32_t w,
                               int32_t h);
int td_scene_node_set_layer(td_scene_node *n, td_widget_layer layer);
int td_scene_node_set_visible(td_scene_node *n, int visible);
int td_scene_node_set_opaque(td_scene_node *n, int opaque);
/* Attach/detach a texture (`t` may be NULL to clear).  Damages the node. */
int td_scene_node_set_texture(td_scene_node *n, const td_texture *t);
/* Set a flat fill colour (straight-alpha RGBA) and mark the node as coloured.
 * Damages the node. */
int td_scene_node_set_color(td_scene_node *n, uint8_t r, uint8_t g, uint8_t b,
                            uint8_t a);

/* Move `n` above every other node on its layer / below them. */
int td_scene_node_raise(td_scene_node *n);
int td_scene_node_lower(td_scene_node *n);

/* Copy `n`'s state into `out`.  TD_OK / TD_ERR_INVALID. */
int td_scene_node_get_info(const td_scene_node *n, td_scene_node_info *out);

/* Render order accessor: index 0 is the bottom-most node, count-1 the top. */
const td_scene_node *td_scene_render_node(const td_scene *s, uint64_t index);

/* Top-most *visible* node whose rect contains (x, y), or NULL. */
const td_scene_node *td_scene_node_at(const td_scene *s, int32_t x, int32_t y);

/* ---------------------------------------------------------------- damage */

/* Mark `n`'s current rectangle damaged. NULL-safe. */
void td_scene_damage_node(td_scene_node *n);

/* Mark the whole scene damaged (forces a full redraw on the next take). */
void td_scene_invalidate_all(td_scene *s);

/* Peek at the accumulated damage bounding rect without clearing it.  Returns
 * TD_OK, TD_ERR_INVALID, or TD_ERR_NOTFOUND when nothing is dirty. */
int td_scene_damage(const td_scene *s, td_rect *out);

/* Return (and clear) the accumulated damage bounding rect.  Returns TD_OK,
 * TD_ERR_INVALID, or TD_ERR_NOTFOUND when nothing is dirty ("no needless
 * redraw"). */
int td_scene_take_damage(td_scene *s, td_rect *out);

/* ------------------------------------------------------------ workspace */

/* A fixed set of workspaces, each holding scene nodes.  Exactly one is active;
 * nodes in the active workspace are shown, nodes in the others are hidden.  A
 * workspace set is standalone: unassign a node before removing it from (or
 * destroying) its scene. */
typedef struct td_workspace_set td_workspace_set;

/* Create a set with `count` workspaces (>= 1), the first active.  NULL on bad
 * args / OOM. */
td_workspace_set *td_workspace_set_create(int count);
void td_workspace_set_destroy(td_workspace_set *s);

/* Number of workspaces (0 for NULL), and the active index (-1 for NULL). */
int td_workspace_count(const td_workspace_set *s);
int td_workspace_active(const td_workspace_set *s);

/* Make `index` active: nodes in it become visible, all others hidden (each
 * visibility change is damaged).  Switching to the already-active workspace is
 * a no-op and marks nothing damaged.  TD_OK / TD_ERR_INVALID. */
int td_workspace_switch(td_workspace_set *s, int index);

/* Move `n` into workspace `index` (out of any workspace it was in), applying
 * that workspace's visibility.  TD_OK / TD_ERR_INVALID. */
int td_workspace_assign(td_workspace_set *s, int index, td_scene_node *n);

/* Remove `n` from whatever workspace holds it.  TD_OK / TD_ERR_NOTFOUND. */
int td_workspace_unassign(td_workspace_set *s, td_scene_node *n);

/* Workspace index holding `n`, or -1 if none / bad args. */
int td_workspace_of(const td_workspace_set *s, const td_scene_node *n);

/* Number of nodes in workspace `index` (0 for out-of-range). */
uint64_t td_workspace_node_count(const td_workspace_set *s, int index);

/* ---------------------------------------------------- window management */

/* A window-management policy over scene nodes: maximize/restore, half-screen
 * snap, move/resize clamped to a work area (the output minus panels), minimize,
 * and a most-recently-used focus stack.  A `td_wm` owns no nodes; unmanage a
 * node before removing it from (or destroying) its scene. */
typedef struct td_wm td_wm;

/* Placement states set by maximize/snap. */
typedef enum {
  TD_WM_SNAP_NONE = 0, /* free-floating */
  TD_WM_SNAP_LEFT,     /* left half of the work area */
  TD_WM_SNAP_RIGHT,    /* right half */
  TD_WM_SNAP_TOP,      /* top half */
  TD_WM_SNAP_MAX,      /* full work area (see td_wm_maximize) */
} td_wm_snap;

td_wm *td_wm_create(void);
void td_wm_destroy(td_wm *wm);

/* Work area the WM places windows inside (default 1920x1080 at 0,0). TD_OK /
 * TD_ERR_INVALID. */
int td_wm_set_work_area(td_wm *wm, int32_t x, int32_t y, int32_t w, int32_t h);
int td_wm_work_area(const td_wm *wm, td_rect *out);

/* Outer gap kept between a placed window and the work-area edge (>= 0). */
int td_wm_set_gap(td_wm *wm, int32_t gap);
int td_wm_gap(const td_wm *wm);

/* Work-area edges that can be reserved (e.g. by a panel on that side). */
typedef enum {
  TD_WM_EDGE_TOP = 0,
  TD_WM_EDGE_BOTTOM,
  TD_WM_EDGE_LEFT,
  TD_WM_EDGE_RIGHT,
  TD_WM_EDGE_COUNT,
} td_wm_edge;

/* Reserve `size` pixels on `edge` (>= 0, 0 = nothing reserved), so
 * maximize/snap/tile and the move/resize clamp keep windows clear of a panel.
 * The effective inner area is the work area minus the gap on every side and
 * minus the reserves on the matching sides.  TD_OK / TD_ERR_INVALID. */
int td_wm_set_reserve(td_wm *wm, td_wm_edge edge, int32_t size);
int td_wm_reserve(const td_wm *wm, td_wm_edge edge);

/* Track/untrack `n` as a managed window. manage is idempotent. TD_OK /
 * TD_ERR_INVALID / TD_ERR_NOTFOUND (unmanage of an untracked node). */
int td_wm_manage(td_wm *wm, td_scene_node *n);
int td_wm_unmanage(td_wm *wm, td_scene_node *n);
int td_wm_is_managed(const td_wm *wm, const td_scene_node *n);
uint64_t td_wm_window_count(const td_wm *wm);

/* Move/resize, clamped inside the work area. A manual move/resize clears any
 * snap/maximize state. TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND. */
int td_wm_move(td_wm *wm, td_scene_node *n, int32_t x, int32_t y);
int td_wm_resize(td_wm *wm, td_scene_node *n, int32_t w, int32_t h);

/* Maximize to the inner work area / snap to an edge; restore the remembered
 * geometry (and un-minimize). TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND. */
int td_wm_maximize(td_wm *wm, td_scene_node *n);
int td_wm_snap_to(td_wm *wm, td_scene_node *n, td_wm_snap where);
int td_wm_restore(td_wm *wm, td_scene_node *n);
td_wm_snap td_wm_snap_state(const td_wm *wm, const td_scene_node *n);
int td_wm_is_maximized(const td_wm *wm, const td_scene_node *n);

/* Minimize hides `n` and drops it from the focus stack; restore/focus brings
 * it back. */
int td_wm_minimize(td_wm *wm, td_scene_node *n);
int td_wm_is_minimized(const td_wm *wm, const td_scene_node *n);

/* Focus `n`: raise it above its layer peers and make it most-recently-used.
 * TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND. */
int td_wm_focus(td_wm *wm, td_scene_node *n);

/* Most-recently-focused window (NULL when none). focus_next cycles the MRU
 * stack (alt-tab), raising and returning the new front-most window. */
td_scene_node *td_wm_focused(td_wm *wm);
td_scene_node *td_wm_focus_next(td_wm *wm);

/* Read-only view of the MRU stack (index 0 = most recent, minimized windows
 * excluded) for a non-destructive switcher.  Count is 0 / at() is NULL for NULL
 * or out-of-range. */
uint64_t td_wm_stack_count(const td_wm *wm);
td_scene_node *td_wm_stack_at(const td_wm *wm, uint64_t index);

/* Tile every non-minimized managed window into a row-major grid of `columns`
 * columns inside the inner work area (gap respected); the number of rows is
 * ceil(windows / columns) and the last column/row fill the remaining space.
 * Tiling drops any snap/maximize state.  TD_OK / TD_ERR_INVALID (bad args).
 * Returns the number of windows placed via `placed` when non-NULL. */
int td_wm_tile(td_wm *wm, int columns, int *placed);

/* --------------------------------------------------------- alt-tab view */

/* A model for the alt-tab switcher: it snapshots the WM's MRU stack when a
 * session begins, lets the caller step forward/back through it, and focuses the
 * chosen window on commit.  Owning no nodes, it needs the WM it was created
 * with to still be alive.  Sized to a bounded number of entries. */
typedef struct td_switcher td_switcher;

td_switcher *td_switcher_create(td_wm *wm);
void td_switcher_destroy(td_switcher *s);

/* Begin a session: snapshot the current MRU order.  The initial selection is
 * the previously-focused window (second in MRU) so a single step toggles back,
 * or the only window when there is just one.  TD_OK / TD_ERR_INVALID (no WM) /
 * TD_ERR_NOTFOUND (no windows). */
int td_switcher_begin(td_switcher *s);

/* Step the selection (wraps).  TD_OK / TD_ERR_INVALID (not active). */
int td_switcher_next(td_switcher *s);
int td_switcher_prev(td_switcher *s);

/* Snapshot size and entries (0/NULL when not active). */
int td_switcher_count(const td_switcher *s);
td_scene_node *td_switcher_at(const td_switcher *s, int index);

/* Selection index and the selected window (NULL when not active). */
int td_switcher_selection(const td_switcher *s);
td_scene_node *td_switcher_selected(const td_switcher *s);

int td_switcher_is_active(const td_switcher *s);

/* Focus the selected window and end the session; returns it (NULL when not
 * active).  cancel ends the session without changing focus. */
td_scene_node *td_switcher_commit(td_switcher *s);
void td_switcher_cancel(td_switcher *s);

/* ------------------------------------------------------------ monitors */

/* One monitor in the layout: an id, a rectangle in the global coordinate space
 * (logical pixels), and an integer scale (>= 1). */
typedef struct {
  uint32_t id;
  td_rect geometry;
  uint32_t scale;
} td_monitor_info;

/* A set of connected monitors for the multi-monitor case.  Pure model: the
 * compositor feeds hotplug events in (add/remove) and routes a node or pointer
 * to an output.  Capacity is bounded; adding past it is TD_ERR_NOMEM. */
typedef struct td_monitor_set td_monitor_set;

td_monitor_set *td_monitor_set_create(void);
void td_monitor_set_destroy(td_monitor_set *s);

/* Count (0 for NULL). */
int td_monitor_count(const td_monitor_set *s);

/* Add a monitor, or update it in place when `id` already exists (hotplug
 * re-enumeration).  TD_OK / TD_ERR_INVALID (bad args) / TD_ERR_NOMEM (full). */
int td_monitor_add(td_monitor_set *s, uint32_t id, int32_t x, int32_t y, int32_t w,
                   int32_t h, uint32_t scale);

/* Remove the monitor with `id`.  TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND. */
int td_monitor_remove(td_monitor_set *s, uint32_t id);

/* Fetch by index or id.  TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND. */
int td_monitor_get(const td_monitor_set *s, int index, td_monitor_info *out);
int td_monitor_find(const td_monitor_set *s, uint32_t id, td_monitor_info *out);

/* The monitor whose rectangle contains (x, y) in global space, or
 * TD_ERR_NOTFOUND.  TD_ERR_INVALID on NULL args. */
int td_monitor_at(const td_monitor_set *s, int32_t x, int32_t y,
                  td_monitor_info *out);

/* Global point -> monitor-local point (subtract the monitor origin). */
int td_monitor_to_local(const td_monitor_info *m, int32_t x, int32_t y,
                        int32_t *lx, int32_t *ly);

/* -------------------------------------------------------------- grab */

/* An interactive pointer grab: while active the pointer drives one window
 * (title-bar drag = move, border drag = resize) instead of the window under the
 * cursor.  Placement still goes through the WM (clamping/snap-clearing). */
typedef enum {
  TD_GRAB_NONE = 0,
  TD_GRAB_MOVE,
  TD_GRAB_RESIZE,
} td_grab_kind;

typedef struct td_grab td_grab;

td_grab *td_grab_create(td_wm *wm);
void td_grab_destroy(td_grab *g);

/* Begin a grab on managed window `n` with the press point (x, y).  TD_OK /
 * TD_ERR_INVALID (bad args/kind) / TD_ERR_NOTFOUND (n not managed). */
int td_grab_begin(td_grab *g, td_scene_node *n, td_grab_kind kind, int32_t x,
                  int32_t y);

/* Feed the current pointer position; moves/resizes relative to the press point.
 * TD_OK / TD_ERR_INVALID (not active). */
int td_grab_motion(td_grab *g, int32_t x, int32_t y);

/* End the grab (idempotent in effect).  TD_OK / TD_ERR_INVALID. */
int td_grab_end(td_grab *g);

int td_grab_active(const td_grab *g);
int td_grab_kind_of(const td_grab *g);
td_scene_node *td_grab_node(const td_grab *g);

/* ------------------------------------------- window-scene input policy (M3) */

/* The Wayland compositor scene is a flat window list (position/size/stack), not
 * a td_scene tree, so it uses this policy object instead of td_wm/td_grab:
 * top-most hit testing, click-to-focus/raise, title-bar drag = move and
 * Alt (or bottom-right edge) drag = resize, all clamped to the work area.
 * Pure state; the compositor applies the returned geometry to libtd-wayland. */

typedef struct {
  uint64_t id; /* caller-chosen non-zero id (0 means "desktop") */
  int32_t x, y, w, h;
} td_wm_input_window;

typedef enum {
  TD_WM_INPUT_NONE = 0,
  TD_WM_INPUT_MOVE,
  TD_WM_INPUT_RESIZE,
} td_wm_input_grab;

typedef struct td_wm_input td_wm_input;

td_wm_input *td_wm_input_create(void);
void td_wm_input_destroy(td_wm_input *in);

int td_wm_input_set_work_area(td_wm_input *in, int32_t x, int32_t y, int32_t w,
                              int32_t h);
/* Title-bar height that starts a move grab (default 24). */
int td_wm_input_set_title_height(td_wm_input *in, int32_t h);
/* Bottom-right edge band that starts a resize grab (default 8). */
int td_wm_input_set_resize_edge(td_wm_input *in, int32_t px);
int td_wm_input_set_min_size(td_wm_input *in, int32_t w, int32_t h);

/* Drop every window and any active grab (the compositor re-adds the current
 * scene each iteration). */
int td_wm_input_reset(td_wm_input *in);
/* Append a window on top of the stack.  TD_OK / TD_ERR_INVALID / TD_ERR_BUSY. */
int td_wm_input_add(td_wm_input *in, uint64_t id, int32_t x, int32_t y,
                    int32_t w, int32_t h);
int td_wm_input_update(td_wm_input *in, uint64_t id, int32_t x, int32_t y,
                       int32_t w, int32_t h);
int td_wm_input_remove(td_wm_input *in, uint64_t id);
int td_wm_input_get(const td_wm_input *in, uint64_t id, td_wm_input_window *out);
uint64_t td_wm_input_count(const td_wm_input *in);

/* Pointer press: returns the top-most window id under the point (0 = none) and
 * brings it to the top.  Title bar -> move grab, Alt or bottom-right edge ->
 * resize grab, elsewhere -> focus only.  *raised reports the raise. */
uint64_t td_wm_input_press(td_wm_input *in, int32_t x, int32_t y, int alt,
                           int *raised);

td_wm_input_grab td_wm_input_grab_kind_of(const td_wm_input *in);
uint64_t td_wm_input_grab_window(const td_wm_input *in);

/* Drag motion relative to the press point: writes the grabbed window's new
 * geometry to *out and returns 1 when it changed, 0 when nothing changed, or
 * -1 on bad args.  Moves keep 32 px of the title bar reachable; resizes clamp
 * to the minimum size and the work-area edge. */
int td_wm_input_motion(td_wm_input *in, int32_t x, int32_t y,
                       td_wm_input_window *out);

/* End the drag (idempotent); returns the grab kind that ended. */
td_wm_input_grab td_wm_input_release(td_wm_input *in);

/* ---------------------------------------------------------- keyboard grab */

/* A keyboard grab routes key events to one window (interactive menus, modal
 * dialogs) instead of the focused window.  Keyed by the Wayland serial that
 * created it: a stale end (mismatched serial) does not drop the grab. */
typedef struct td_keygrab td_keygrab;

td_keygrab *td_keygrab_create(void);
void td_keygrab_destroy(td_keygrab *g);

/* Take the keyboard for `n` with the creating `serial`.  TD_OK / TD_ERR_INVALID. */
int td_keygrab_begin(td_keygrab *g, td_scene_node *n, uint32_t serial);

/* Release when `serial` matches the grab's serial.  TD_OK / TD_ERR_INVALID
 * (NULL or stale serial) / TD_ERR_NOTFOUND (no active grab). */
int td_keygrab_end(td_keygrab *g, uint32_t serial);

int td_keygrab_active(const td_keygrab *g);
td_scene_node *td_keygrab_owner(const td_keygrab *g);
uint32_t td_keygrab_serial(const td_keygrab *g);

/* Route a key: the grab owner while active, otherwise `focused`. */
td_scene_node *td_keygrab_route(const td_keygrab *g, td_scene_node *focused);

/* -------------------------------------------------------- transitions */

/* A workspace-switch animation.  Pure clock over an injected time base: the
 * compositor starts it, polls progress, and derives slide offsets / fade alphas.
 * Kinds: fade (cross-fade) or a horizontal slide. */
typedef enum {
  TD_TRANSITION_NONE = 0,
  TD_TRANSITION_FADE,
  TD_TRANSITION_SLIDE_LEFT,  /* incoming enters from the right */
  TD_TRANSITION_SLIDE_RIGHT, /* incoming enters from the left */
} td_transition_kind;

typedef struct td_transition td_transition;

td_transition *td_transition_create(void);
void td_transition_destroy(td_transition *t);

/* Start from `now_ns` for `duration_ns` (0 = instant, stays idle).  TD_OK /
 * TD_ERR_INVALID (bad args/kind). */
int td_transition_start(td_transition *t, td_transition_kind kind,
                        uint64_t now_ns, uint64_t duration_ns);

/* End immediately (kind becomes NONE).  TD_OK / TD_ERR_INVALID. */
int td_transition_stop(td_transition *t);

int td_transition_kind_of(const td_transition *t);
int td_transition_active(const td_transition *t);

/* Progress in permille (0..1000) at `now_ns`.  Returns 1 while animating, 0 when
 * idle/finished; a finished animation clears itself after reporting 1000. */
int td_transition_progress(td_transition *t, uint64_t now_ns,
                           uint32_t *permille);

/* Pure: slide x offsets for the outgoing (exits) and incoming (enters)
 * workspaces at `permille` for a frame `width`.  FADE/NONE -> 0/0. */
void td_transition_slide_offsets(td_transition_kind kind, uint32_t permille,
                                 int32_t width, int32_t *outgoing_x,
                                 int32_t *incoming_x);

/* Pure: cross-fade alphas (0..255) for outgoing/incoming at `permille`. */
void td_transition_fade_alphas(uint32_t permille, uint8_t *outgoing_a,
                               uint8_t *incoming_a);

/* ------------------------------------------------------------- cursor */

/* The pointer cursor: a texture (not owned) drawn at the pointer position
 * offset by a hotspot.  Pure state; the compositor draws it on top of the
 * scene.  A fresh cursor is visible with no texture. */
typedef struct td_cursor td_cursor;

td_cursor *td_cursor_create(void);
void td_cursor_destroy(td_cursor *c);

/* Attach a texture (may be NULL to clear) and set the hotspot drawn at the
 * pointer position.  TD_OK / TD_ERR_INVALID. */
int td_cursor_set_texture(td_cursor *c, const td_texture *t, int32_t hotspot_x,
                          int32_t hotspot_y);
const td_texture *td_cursor_texture(const td_cursor *c);

int td_cursor_set_position(td_cursor *c, int32_t x, int32_t y);
int td_cursor_position(const td_cursor *c, int32_t *x, int32_t *y);

int td_cursor_set_visible(td_cursor *c, int visible);
int td_cursor_is_visible(const td_cursor *c);

/* Destination rectangle in output space: position minus hotspot, sized to the
 * texture.  TD_OK / TD_ERR_INVALID (bad args) / TD_ERR_NOTFOUND (hidden or no
 * texture). */
int td_cursor_rect(const td_cursor *c, td_rect *out);

/* --- cursor shapes and a shape->glyph theme --- */

/* The logical cursor shape (like the wp_cursor_shape_v1 names).  A fresh cursor
 * is TD_CURSOR_DEFAULT. */
typedef enum {
  TD_CURSOR_DEFAULT = 0,
  TD_CURSOR_TEXT,
  TD_CURSOR_POINTER,
  TD_CURSOR_GRAB,
  TD_CURSOR_GRABBING,
  TD_CURSOR_MOVE,
  TD_CURSOR_EW_RESIZE,
  TD_CURSOR_NS_RESIZE,
  TD_CURSOR_NWSE_RESIZE,
  TD_CURSOR_NESW_RESIZE,
  TD_CURSOR_CROSSHAIR,
  TD_CURSOR_WAIT,
  TD_CURSOR_NOT_ALLOWED,
  TD_CURSOR_SHAPE_COUNT,
} td_cursor_shape;

/* Canonical (X cursor) name for a shape, or NULL when unknown. */
const char *td_cursor_shape_name(td_cursor_shape shape);

/* TD_OK when shape names a real shape (0..COUNT-1). */
int td_cursor_shape_valid(td_cursor_shape shape);

/* Set/read the cursor's logical shape.  TD_OK / TD_ERR_INVALID. */
int td_cursor_set_shape(td_cursor *c, td_cursor_shape shape);
td_cursor_shape td_cursor_shape_of(const td_cursor *c);

/* A theme maps each shape to a glyph (a texture + hotspot).  Textures are owned
 * by the caller and must outlive the theme. */
typedef struct td_cursor_theme td_cursor_theme;

td_cursor_theme *td_cursor_theme_create(void);
void td_cursor_theme_destroy(td_cursor_theme *t);

/* Register a glyph for `shape` (texture may be NULL to clear).  TD_OK /
 * TD_ERR_INVALID (bad theme/shape). */
int td_cursor_theme_set(td_cursor_theme *t, td_cursor_shape shape,
                        const td_texture *tex, int32_t hotspot_x,
                        int32_t hotspot_y);

/* Look up a shape's glyph.  TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND (no entry)
 * — `tex`/`hotspot_*` may be NULL to skip a field. */
int td_cursor_theme_lookup(const td_cursor_theme *t, td_cursor_shape shape,
                           const td_texture **tex, int32_t *hotspot_x,
                           int32_t *hotspot_y);

/* Number of shapes with a registered glyph. */
int td_cursor_theme_count(const td_cursor_theme *t);

/* Apply `c`'s current shape's glyph from the theme (texture + hotspot).  TD_OK /
 * TD_ERR_INVALID / TD_ERR_NOTFOUND (no glyph for the shape). */
int td_cursor_apply_theme(td_cursor *c, const td_cursor_theme *t);

/* --- auto-hide (hide-on-typing) --- */

/* Set the inactivity delay after which the cursor hides (0 disables it and
 * clears any timeout hide).  TD_OK / TD_ERR_INVALID. */
int td_cursor_set_hide_delay(td_cursor *c, uint64_t delay_ns);
uint64_t td_cursor_hide_delay(const td_cursor *c);

/* Report activity at `now_ns`: shows the cursor and (re)arms the hide timer.
 * TD_OK / TD_ERR_INVALID. */
int td_cursor_activity(td_cursor *c, uint64_t now_ns);

/* Advance the timer to `now_ns`, hiding the cursor once the armed deadline has
 * passed.  TD_OK / TD_ERR_INVALID. */
int td_cursor_tick(td_cursor *c, uint64_t now_ns);

/* 1 when the cursor is hidden by the timeout (not by set_visible). */
int td_cursor_is_hidden(const td_cursor *c);

/* ---------------------------------------------------------- decoration */

/* Client-side decoration (drawn by TD): a title bar and a border around the
 * client's content.  All geometry is pure — the WM uses it to place content and
 * hit-test the title/buttons/edges. */
typedef struct {
  int32_t border;       /* left/right/bottom frame thickness (>= 0) */
  int32_t title_height; /* title-bar height (0 = undecorated) */
  int32_t button;       /* title-bar button size (0 = no buttons) */
} td_decor_style;

/* Which part of a decorated window a point is over. */
typedef enum {
  TD_DECOR_NONE = 0, /* outside the frame */
  TD_DECOR_CONTENT,  /* the client area */
  TD_DECOR_TITLE,    /* title-bar background (drag) */
  TD_DECOR_BORDER,   /* a frame edge (resize) */
  TD_DECOR_CLOSE,
  TD_DECOR_MAXIMIZE,
  TD_DECOR_MINIMIZE,
} td_decor_part;

/* A conservative default style (1px border, 28px title, 20px buttons). */
td_decor_style td_decor_default_style(void);

/* TD_OK when every field is non-negative and, if buttons are requested, one
 * fits vertically in the title bar.  TD_ERR_INVALID otherwise. */
int td_decor_style_valid(const td_decor_style *st);

/* Outer frame rect -> inner client content rect. */
int td_decor_content_rect(const td_decor_style *st, td_rect frame,
                          td_rect *content);

/* Inner client content rect -> outer frame rect (inverse of content_rect). */
int td_decor_frame_rect(const td_decor_style *st, td_rect content,
                        td_rect *frame);

/* Rect of a title-bar button within `frame`.  TD_OK / TD_ERR_INVALID (not a
 * button) / TD_ERR_NOTFOUND (buttons disabled or the frame is too narrow). */
int td_decor_button_rect(const td_decor_style *st, td_rect frame,
                         td_decor_part which, td_rect *out);

/* Which decoration part contains (x, y) in frame space. */
td_decor_part td_decor_hit(const td_decor_style *st, td_rect frame, int32_t x,
                           int32_t y);

/* --------------------------------------------------------- frame pacing */

/* A frame clock over an injected monotonic time base (all times in ns).  It
 * decides when the compositor should draw: see td_frame_clock_should_draw. A
 * pure model — the caller supplies `now`, so it needs no real vblank. */
typedef struct td_frame_clock td_frame_clock;

/* Nanoseconds per frame for a refresh rate (0 for hz == 0). */
uint64_t td_frame_clock_interval_from_hz(uint32_t hz);

/* Create a clock with a refresh interval in ns (0 -> NULL). */
td_frame_clock *td_frame_clock_create(uint64_t interval_ns);
void td_frame_clock_destroy(td_frame_clock *fc);

int td_frame_clock_set_interval(td_frame_clock *fc, uint64_t interval_ns);
uint64_t td_frame_clock_interval(const td_frame_clock *fc);

/* Begin at `now_ns`: the first deadline is now + interval. */
int td_frame_clock_start(td_frame_clock *fc, uint64_t now_ns);
uint64_t td_frame_clock_deadline(const td_frame_clock *fc);

/* 1 = draw now (deadline reached and something is damaged), 0 = wait.  With no
 * damage this counts the idle frames it skips and advances the deadline past
 * `now`.  TD_ERR_INVALID before start()/on NULL. */
int td_frame_clock_should_draw(td_frame_clock *fc, uint64_t now_ns,
                               int has_damage);

/* Record a presented frame at `now_ns` and schedule the next deadline
 * (now + interval; no catch-up burst after a stall). */
int td_frame_clock_present(td_frame_clock *fc, uint64_t now_ns);

uint64_t td_frame_clock_presented(const td_frame_clock *fc);
uint64_t td_frame_clock_skipped(const td_frame_clock *fc);

/* ------------------------------------------------------- bitmap 5x7 text */
/* Tiny built-in font for shell chrome (clock/status).  Width in pixels of a
 * string at `scale` (glyph 5x7 + 1px gap); 0 for bad args/empty. */
uint64_t td_bitmap_text_width(const char *s, int scale);
/* Draw `s` into a BGRA8 buffer (bytes B,G,R,A) at (x, y); `rgba` is
 * 0xAARRGGBB.  Clips to w x h.
 * TD_OK / TD_ERR_INVALID. */
int td_bitmap_text_draw(uint8_t *bgra, int32_t w, int32_t h, int32_t stride,
                        int32_t x, int32_t y, const char *s, uint32_t rgba,
                        int scale);
/* Format an epoch as HH:MM at a fixed UTC offset (hour12 wraps 12-hour time).
 * TD_OK / TD_ERR_INVALID (cap too small). */
int td_bitmap_clock_hhmm(int64_t epoch_sec, int utc_offset_sec, int hour12,
                         char *out, size_t cap);

/* -------------------------------------------------------------- texture */

/* A CPU-uploaded texture: a copy of wl_shm pixels (format 0=ARGB8888,
 * 1=XRGB8888) that the transfer compositor blits.  `stride` <= 0 packs rows
 * tightly (width * 4).  NULL on bad args / OOM. */
td_texture *td_texture_create_shm(int32_t width, int32_t height,
                                  const void *pixels, int32_t stride,
                                  uint32_t shm_format);
void td_texture_destroy(td_texture *t);

/* Accessors (TD_OK / TD_ERR_INVALID).  The pixel pointer is owned by the
 * texture and valid until destroy. */
int td_texture_size(const td_texture *t, int32_t *width, int32_t *height);
uint32_t td_texture_shm_format(const td_texture *t);
int32_t td_texture_stride(const td_texture *t);
const void *td_texture_pixels(const td_texture *t);

/* ---------------------------------------------------------------- theme */

/* Theme colour tokens from the "apps" spec (plan 4.6.1): flat, square
 * (radius 0), no shadows, animations off.  Colours are canonical 0xRRGGBBAA. */
typedef enum {
  TD_THEME_PANEL = 0,     /* panel background #101010 */
  TD_THEME_MENU,          /* menu/dialog background #171717 */
  TD_THEME_ELEVATED,      /* elevated surface #1a1a1e */
  TD_THEME_HOVER,         /* hover #26262c */
  TD_THEME_HOVER2,        /* hover (alt) #292929 */
  TD_THEME_CC_BG,         /* Control Center background #0e0e11 */
  TD_THEME_CC_SURFACE,    /* Control Center surface #1a1a1e */
  TD_THEME_BORDER,        /* border #2c2c32 */
  TD_THEME_BORDER2,       /* border (alt) #303030 */
  TD_THEME_TEXT,          /* primary text #f1f1f4 */
  TD_THEME_TEXT_STRONG,   /* strong text #eeeeee */
  TD_THEME_MUTED,         /* muted text #9c9ca6 */
  TD_THEME_MUTED2,        /* muted text (alt) #aaaaaa */
  TD_THEME_ERROR,         /* error #ff8b72 */
  TD_THEME_ACCENT,        /* accent #ff8a1e */
  TD_THEME_ACCENT_SELECTION, /* selection #ff7900 */
  TD_THEME_ACCENT_HOVER,  /* accent hover #ff9f3f */
  TD_THEME_ACCENT_ACTIVE, /* accent active #e26e00 */
  TD_THEME_ON_ACCENT,     /* text on accent #000000 */
  TD_THEME_COLOR_COUNT,
} td_theme_color;

typedef struct {
  uint32_t color[TD_THEME_COLOR_COUNT]; /* canonical 0xRRGGBBAA */
  int32_t radius;                       /* 0 = square (spec) */
  int32_t border_width;                 /* 1 px */
  int shadows;                          /* 0 = none (spec) */
  int animations;                       /* 0 = disabled (spec) */
} td_theme;

/* The default "apps" theme (plan 4.6.1). */
td_theme td_theme_default(void);

/* Canonical name for a token ("panel", "accent", ...), or NULL when unknown. */
const char *td_theme_color_name(td_theme_color tok);
int td_theme_color_valid(td_theme_color tok);

/* 1 when the theme is flat: radius 0, no shadows, animations disabled. */
int td_theme_is_flat(const td_theme *t);

/* --- theme-driven control colours (plan 4.6.1 / 4.6.3) --- */

/* A generic control state used by the colour resolver. */
typedef enum {
  TD_UI_NORMAL = 0,
  TD_UI_HOVER,
  TD_UI_PRESSED,
  TD_UI_DISABLED,
  TD_UI_SELECTED, /* toggled on / selected row */
} td_ui_state;

/* The controls the shell draws from the theme. */
typedef enum {
  TD_CONTROL_BUTTON = 0,
  TD_CONTROL_TOGGLE,   /* an on/off switch */
  TD_CONTROL_SLIDER,   /* a slider groove + filled part */
  TD_CONTROL_LIST_ROW, /* a row in a list / menu */
  TD_CONTROL_CC_TILE,  /* Control Center quick-toggle tile */
  TD_CONTROL_CC_SLIDER,/* a slider inside the Control Center */
  TD_CONTROL_POWER_ROW,/* the orange power-action row (4.6.3) */
  TD_CONTROL_PANEL,    /* the top-bar / panel surface */
  TD_CONTROL_COUNT,
} td_control;

typedef struct {
  uint32_t fill;   /* background */
  uint32_t border; /* 1px border */
  uint32_t text;   /* foreground */
} td_ui_colors;

/* Resolve the fill/border/text colours for a control in `state`, drawing from
 * the theme.  Returns TD_OK, or TD_ERR_INVALID on bad args. */
int td_theme_control(const td_theme *t, td_control control, td_ui_state state,
                     td_ui_colors *out);

/* -------------------------------------------------------- control center */

/* Quick toggles in the Control Center (plan 4.6.3). */
typedef enum {
  TD_CC_TOGGLE_WIFI = 0,
  TD_CC_TOGGLE_BLUETOOTH,
  TD_CC_TOGGLE_DARK_MODE,
  TD_CC_TOGGLE_DO_NOT_DISTURB,
  TD_CC_TOGGLE_AIRPLANE,
  TD_CC_TOGGLE_COUNT,
} td_cc_toggle;

/* Sliders in the Control Center (0..100). */
typedef enum {
  TD_CC_SLIDER_VOLUME = 0,
  TD_CC_SLIDER_BRIGHTNESS,
  TD_CC_SLIDER_COUNT,
} td_cc_slider;

/* The two pages: the tiles/sliders and the separate power modal. */
typedef enum {
  TD_CC_PAGE_MAIN = 0,
  TD_CC_PAGE_POWER,
} td_cc_page;

/* Control Center state (Super+A): open/close, the power modal page, quick
 * toggles and the two sliders.  Pure state; M4 uses temporary defaults, M5
 * wires it to the config store. */
typedef struct td_cc td_cc;

td_cc *td_cc_create(void); /* closed, main page, toggles off, volume 50/brightness 70 */
void td_cc_destroy(td_cc *cc);

/* Super+A toggles: open on the main page when closed, close when open. */
int td_cc_toggle_open(td_cc *cc);
int td_cc_open(td_cc *cc);
int td_cc_close(td_cc *cc); /* always leaves the power page */
int td_cc_is_open(const td_cc *cc);
td_cc_page td_cc_page_of(const td_cc *cc);

/* The power modal is a separate page; opening it also opens the CC. */
int td_cc_open_power(td_cc *cc);
int td_cc_close_power(td_cc *cc); /* back to the main page */

/* Quick toggles (on = non-zero) and sliders (value clamped to 0..100). */
int td_cc_set_toggle(td_cc *cc, td_cc_toggle tok, int on);
int td_cc_toggle_state(const td_cc *cc, td_cc_toggle tok);
int td_cc_set_slider(td_cc *cc, td_cc_slider which, int value);
int td_cc_slider_value(const td_cc *cc, td_cc_slider which);

const char *td_cc_toggle_name(td_cc_toggle tok);
const char *td_cc_slider_name(td_cc_slider which);

/* ------------------------------------------------------------ app grid */

/* How the app grid chooses what to show (plan: `/etc/tmos/app-grid.conf`,
 * `mode = allowlist|all`).  Default (no config) is ALL. */
typedef enum {
  TD_APPGRID_MODE_ALL = 0, /* show every installed app */
  TD_APPGRID_MODE_ALLOWLIST,
} td_appgrid_mode;

typedef struct td_appgrid td_appgrid;

td_appgrid *td_appgrid_create(void); /* mode ALL, no entries */
void td_appgrid_destroy(td_appgrid *g);

/* Parse a line-oriented config (`key = value`): `mode = allowlist|all` and a
 * repeatable `allow = <app-id>` (blank lines and `#` comments ignored, unknown
 * keys ignored).  Reparsing replaces the previous state.  TD_OK / TD_ERR_INVALID
 * (malformed line / bad mode / empty allow value). */
int td_appgrid_parse(td_appgrid *g, const char *text, size_t len);

td_appgrid_mode td_appgrid_mode_of(const td_appgrid *g);

/* Number of allowlist entries / the entry at `index` (NULL when out of range). */
uint64_t td_appgrid_allow_count(const td_appgrid *g);
const char *td_appgrid_allow_at(const td_appgrid *g, uint64_t index);

/* 1 when `app_id` should be shown: always in ALL mode; in ALLOWLIST mode only
 * when listed (case-sensitive). */
int td_appgrid_allows(const td_appgrid *g, const char *app_id);

/* ----------------------------------------------------------- shell chrome */

/* Top-bar / Overview state (plan 4.6.2): the top bar is hidden normally and is
 * shown only while Overview is open; there is no Activities button.  Pure
 * state; the shell renders it. */
typedef struct td_shellstate td_shellstate;

td_shellstate *td_shellstate_create(void); /* overview closed */
void td_shellstate_destroy(td_shellstate *s);

/* Super toggles Overview: open when closed, close when open. */
int td_shellstate_toggle_overview(td_shellstate *s);
int td_shellstate_set_overview(td_shellstate *s, int open);
int td_shellstate_overview_open(const td_shellstate *s);

/* The top bar follows Overview: visible only while it is open. */
int td_shellstate_topbar_visible(const td_shellstate *s);

/* Backdrop blur radius while Overview is open (60, plan 4.6.2), else 0. */
int td_shellstate_blur_radius(const td_shellstate *s);

/* Workspace thumbnails in Overview: hidden per spec, so always 0. */
int td_shellstate_thumbnails_visible(const td_shellstate *s);

/* --------------------------------------------------------------- clock */

/* Top-bar clock: 12-hour, Asia/Bangkok (UTC+7, no DST).  No locale, no
 * strftime — deterministic so it is testable. */

/* Write "h:mm AM/PM" (e.g. "1:05 PM") for `hour24`/`minute` into `buf`.
 * Returns the number of characters written (excluding NUL), or TD_ERR_INVALID
 * on bad args / too-small buffer. */
int td_clock_hm12(int hour24, int minute, char *buf, size_t n);

/* Bangkok hour (0..23) and minute (0..59) for a Unix time (UTC seconds). */
int td_clock_bangkok_hm(uint64_t unix_sec, int *hour24, int *minute);

/* "h:mm AM/PM" for a Unix time in Bangkok; same return as td_clock_hm12. */
int td_clock_format_bangkok(uint64_t unix_sec, char *buf, size_t n);

/* Bangkok civil date for a Unix time; `weekday` is 0=Sunday..6=Saturday.
 * TD_OK / TD_ERR_INVALID. */
int td_clock_date_bangkok(uint64_t unix_sec, int *year, int *month, int *day,
                          int *weekday);

/* English month name ("January".."December"), or NULL when out of range. */
const char *td_clock_month_name(int month);

/* ------------------------------------------------------------------ OSD */

/* The on-screen display for volume/brightness changes (plan 4.6): shown
 * briefly after a change, then auto-hidden.  Pure state. */
typedef enum {
  TD_OSD_VOLUME = 0,
  TD_OSD_BRIGHTNESS,
  TD_OSD_KIND_COUNT,
} td_osd_kind;

typedef struct td_osd td_osd;

td_osd *td_osd_create(void); /* hidden; volume 50, brightness 70; 2s delay */
void td_osd_destroy(td_osd *o);

/* Show the OSD for `kind` at `level` (clamped 0..100) starting at `now_ns`. */
int td_osd_show(td_osd *o, td_osd_kind kind, int level, uint64_t now_ns);

/* Adjust `kind`'s current level by `delta` (clamped 0..100), show it, and
 * return the new level (TD_ERR_INVALID when o/kind are bad). */
int td_osd_step(td_osd *o, td_osd_kind kind, int delta, uint64_t now_ns);

/* Hide immediately (e.g. Escape). */
int td_osd_hide(td_osd *o);

int td_osd_visible(const td_osd *o);
td_osd_kind td_osd_kind_of(const td_osd *o);
int td_osd_level(const td_osd *o); /* the displayed level, -1 when no OSD */
int td_osd_level_of(const td_osd *o, td_osd_kind kind); /* stored level, -1 bad */

/* Auto-hide delay (default 2s). */
int td_osd_set_delay(td_osd *o, uint64_t delay_ns);
uint64_t td_osd_delay(const td_osd *o);

/* Advance the clock; hides the OSD once its delay has elapsed. */
int td_osd_tick(td_osd *o, uint64_t now_ns);

const char *td_osd_kind_name(td_osd_kind kind); /* volume|brightness, NULL bad */

/* ------------------------------------------------------------- keymap */

/* Shell key bindings (plan 4.6.2/4.6.3).  Keycodes are evdev codes (as decoded
 * by libtd-input), not XKB keysyms. */

/* Modifier bits as the shell tracks them. */
typedef enum {
  TD_MOD_NONE = 0,
  TD_MOD_SHIFT = 1u << 0,
  TD_MOD_CTRL = 1u << 1,
  TD_MOD_ALT = 1u << 2,
  TD_MOD_SUPER = 1u << 3,
} td_mod;

/* The evdev keycodes the default bindings need (linux/input-event-codes.h). */
enum {
  TD_KEY_P = 25,
  TD_KEY_A = 30,
  TD_KEY_S = 31,
  TD_KEY_L = 38,
  TD_KEY_C = 46,
  TD_KEY_PGUP = 104,
  TD_KEY_PGDN = 109,
  TD_KEY_SUPER = 125, /* KEY_LEFTMETA */
  TD_KEY_PRINT = 210,
};

typedef enum {
  TD_ACTION_NONE = 0,
  TD_ACTION_OVERVIEW_TOGGLE, /* Super tap */
  TD_ACTION_CONTROL_CENTER,  /* Super+A */
  TD_ACTION_LOCK,            /* Super+L */
  TD_ACTION_SCREENSHOT,      /* Print */
  TD_ACTION_LAUNCH_TMC,      /* Super+C */
  TD_ACTION_WORKSPACE_NEXT,  /* Super+PgDn */
  TD_ACTION_WORKSPACE_PREV,  /* Super+PgUp */
} td_action;

typedef struct td_keymap td_keymap;

td_keymap *td_keymap_create(void);  /* empty */
/* The default shortcut set (plan §7 M5): Super+A, Super+C, Super+L, Print,
 * Super+PgUp, Super+PgDn. */
td_keymap *td_keymap_default(void);
void td_keymap_destroy(td_keymap *m);

/* Bind (mods, keycode) -> action; later binds replace earlier ones. */
int td_keymap_add(td_keymap *m, uint32_t mods, uint16_t keycode,
                  td_action action);
/* Exact (mods, keycode) match, else TD_ACTION_NONE. */
td_action td_keymap_lookup(const td_keymap *m, uint32_t mods, uint16_t keycode);
uint64_t td_keymap_count(const td_keymap *m);
const char *td_action_name(td_action a); /* NULL when unknown */

/* Parse an action name (as returned by td_action_name) into an action. */
int td_action_parse(const char *name, td_action *out);
/* Parse a key name ("a".."z", "0".."9", "print", "pgup", "pgdn", "super"/"meta",
 * "space", "tab", "enter", "escape"/"esc") into an evdev keycode. */
int td_key_parse(const char *name, uint16_t *out);
/* Parse a chord spec ("super+a", "ctrl+space", "super+shift+a", "print") into
 * modifier bits + keycode. */
int td_chord_parse(const char *spec, uint32_t *mods, uint16_t *keycode);
/* Parse a shortcut table (`chord = action` per line, `#` comments, blank lines
 * ignored) into `m`, atomically replacing its previous contents.  A malformed
 * line is rejected and leaves `m` untouched. */
int td_keymap_parse(td_keymap *m, const char *text, size_t len);

/* "Super tap" -> Overview: a tap is Super pressed and released with no other
 * key in between.  Any other key cancels it (so Super+A is not a tap). */
typedef struct td_super_tap td_super_tap;

td_super_tap *td_super_tap_create(void);
void td_super_tap_destroy(td_super_tap *t);

int td_super_tap_press(td_super_tap *t, uint64_t now_ns);
int td_super_tap_other(td_super_tap *t);   /* another key while held */
int td_super_tap_release(td_super_tap *t, uint64_t now_ns); /* 1 = tap, 0 = no,
                                                               -1 = bad args */
int td_super_tap_active(const td_super_tap *t);

/* --------------------------------------------------------- screenshot */

/* Screenshot UI (plan 4.6.6): region selection drawn in the "apps" theme
 * (square, orange accent).  Pure state: the selection rect and lifecycle. */
typedef enum {
  TD_SHOT_FULL = 0, /* whole screen */
  TD_SHOT_REGION,   /* user-dragged region */
} td_shot_mode;

typedef struct td_screenshot td_screenshot;

td_screenshot *td_screenshot_create(void);
void td_screenshot_destroy(td_screenshot *s);

/* Begin a capture over a screen_w x screen_h display.  Region mode starts with
 * the whole screen selected. */
int td_screenshot_begin(td_screenshot *s, int32_t screen_w, int32_t screen_h,
                        td_shot_mode mode);
/* Update the region from (x0,y0) to (x1,y1): normalised and clamped to the
 * screen.  Ignored in FULL mode. */
int td_screenshot_drag(td_screenshot *s, int32_t x0, int32_t y0, int32_t x1,
                       int32_t y1);

int td_screenshot_active(const td_screenshot *s);
td_shot_mode td_screenshot_mode(const td_screenshot *s);
int td_screenshot_rect(const td_screenshot *s, td_rect *out); /* TD_OK/-1 */

/* Confirm (capture) and end, or cancel.  Confirm fails (TD_ERR_INVALID) when
 * the selection is empty (zero width or height). */
int td_screenshot_confirm(td_screenshot *s);
int td_screenshot_cancel(td_screenshot *s);

/* Default filename "Screenshot from YYYY-MM-DD HH-MM-SS.png" using Bangkok
 * time.  Returns the length, or TD_ERR_INVALID on bad args / small buffer. */
int td_screenshot_default_name(uint64_t unix_sec, char *buf, size_t n);

/* ------------------------------------------------------------ widgets */

/* Geometry hit test: 1 when (x,y) is inside r (right/bottom exclusive). */
int td_rect_contains(const td_rect *r, int32_t x, int32_t y);

/* --- button --- */

typedef enum {
  TD_BUTTON_NORMAL = 0,
  TD_BUTTON_HOVER,
  TD_BUTTON_PRESSED,
  TD_BUTTON_DISABLED,
} td_button_state;

typedef struct td_button td_button;

td_button *td_button_create(void);
void td_button_destroy(td_button *b);
int td_button_set_rect(td_button *b, int32_t x, int32_t y, int32_t w, int32_t h);
int td_button_rect(const td_button *b, td_rect *out);
int td_button_set_enabled(td_button *b, int enabled);
int td_button_enabled(const td_button *b);
/* Hover is ignored while disabled. */
int td_button_set_hover(td_button *b, int hover);
td_button_state td_button_state_of(const td_button *b);
/* Pointer press: enters PRESSED when inside and enabled. */
int td_button_press(td_button *b, int32_t x, int32_t y);
/* Pointer release: returns 1 when it activates (was PRESSED + released
 * inside), else 0; TD_ERR_INVALID on bad args. */
int td_button_release(td_button *b, int32_t x, int32_t y);

/* --- toggle --- */

typedef struct td_toggle td_toggle;

td_toggle *td_toggle_create(void);
void td_toggle_destroy(td_toggle *t);
int td_toggle_set_rect(td_toggle *t, int32_t x, int32_t y, int32_t w, int32_t h);
int td_toggle_rect(const td_toggle *t, td_rect *out);
int td_toggle_set_on(td_toggle *t, int on);
int td_toggle_on(const td_toggle *t);
int td_toggle_hit(const td_toggle *t, int32_t x, int32_t y);
/* Click at (x,y): flips the state when hit and returns the new state
 * (0/1), or TD_ERR_INVALID on bad args. */
int td_toggle_click(td_toggle *t, int32_t x, int32_t y);

/* --- slider (0..100, square) --- */

#define TD_SLIDER_THUMB_W 12

typedef struct td_slider td_slider;

td_slider *td_slider_create(void);
void td_slider_destroy(td_slider *s);
int td_slider_set_rect(td_slider *s, int32_t x, int32_t y, int32_t w, int32_t h);
int td_slider_rect(const td_slider *s, td_rect *out);
int td_slider_set_value(td_slider *s, int value); /* clamped 0..100 */
int td_slider_value(const td_slider *s);
/* Value 0..100 for an x position along the track (rounded). */
int td_slider_value_at(const td_slider *s, int32_t x);
/* Set the value from an x position; returns the new value. */
int td_slider_set_from_x(td_slider *s, int32_t x);
/* Thumb rectangle for the current value (square thumb). */
int td_slider_thumb_rect(const td_slider *s, td_rect *out);
int td_slider_hit(const td_slider *s, int32_t x, int32_t y);

/* --- list (uniform rows) --- */

typedef struct td_list td_list;

td_list *td_list_create(void);
void td_list_destroy(td_list *l);
int td_list_set_rect(td_list *l, int32_t x, int32_t y, int32_t w, int32_t h);
int td_list_rect(const td_list *l, td_rect *out);
int td_list_set_rows(td_list *l, uint32_t count, int32_t row_h); /* row_h > 0 */
uint32_t td_list_rows(const td_list *l);
int32_t td_list_row_h(const td_list *l);
/* Rows that fit in the rect height (floor). */
int td_list_visible_rows(const td_list *l);
/* Rect for row `i`, clipped to the list; TD_ERR_NOTFOUND when i >= rows or the
 * row is fully scrolled out of view. */
int td_list_row_rect(const td_list *l, uint32_t i, td_rect *out);
/* Row index under (x,y), or -1 (outside the list / past the last row). */
int td_list_hit_row(const td_list *l, int32_t x, int32_t y);

/* --- popup / modal placement --- */

/* The Control Center power modal is 380px wide (plan 4.6.3). */
#define TD_CC_POWER_MODAL_W 380

/* Centre a w x h popup in a parent_w x parent_h area. */
int td_popup_rect(int32_t parent_w, int32_t parent_h, int32_t w, int32_t h,
                  td_rect *out);

/* --- entry (single-line text; UTF-8-aware caret) --- */

typedef struct td_entry td_entry;

td_entry *td_entry_create(void);
void td_entry_destroy(td_entry *e);
int td_entry_set_rect(td_entry *e, int32_t x, int32_t y, int32_t w, int32_t h);
int td_entry_rect(const td_entry *e, td_rect *out);
int td_entry_hit(const td_entry *e, int32_t x, int32_t y);

int td_entry_set_focus(td_entry *e, int focused);
int td_entry_focused(const td_entry *e);

/* Insert UTF-8 bytes at the caret; the caret advances past them. */
int td_entry_insert(td_entry *e, const char *utf8);
/* Delete one code point before / at the caret (UTF-8 aware). */
int td_entry_backspace(td_entry *e);
int td_entry_delete(td_entry *e);
/* Move the caret by `delta` code points (clamped). */
int td_entry_move_caret(td_entry *e, int delta);
int td_entry_set_caret(td_entry *e, int32_t index);
int32_t td_entry_caret(const td_entry *e);

const char *td_entry_text(const td_entry *e); /* owned; "" when empty */
int32_t td_entry_length(const td_entry *e);   /* bytes */
int32_t td_entry_codepoints(const td_entry *e);
int td_entry_clear(td_entry *e);

/* Password entries mask the value (plan 4.6.4: no caret is drawn). */
int td_entry_set_password(td_entry *e, int password);
int td_entry_is_password(const td_entry *e);

/* The text to draw: the value, or one '*' per code point when password.
 * Returns the length, or TD_ERR_INVALID on bad args / too-small buffer. */
int td_entry_display(const td_entry *e, char *buf, size_t n);

/* --- calendar (top-bar month grid; plan 4.6.2) --- */

typedef struct td_calendar td_calendar;

td_calendar *td_calendar_create(void); /* January 1970 */
void td_calendar_destroy(td_calendar *c);

int td_calendar_set_month(td_calendar *c, int year, int month); /* month 1..12 */
/* Set to the Bangkok month containing `unix_sec` (via the clock model). */
int td_calendar_set_from_unix(td_calendar *c, uint64_t unix_sec);
int td_calendar_year(const td_calendar *c);
int td_calendar_month(const td_calendar *c);

int td_calendar_next_month(td_calendar *c); /* wraps December -> January */
int td_calendar_prev_month(td_calendar *c); /* wraps January -> December */

/* Calendar helpers (no state).  `weekday` is 0=Sunday..6=Saturday. */
int td_calendar_days_in_month(int year, int month);
int td_calendar_first_weekday(int year, int month);

/* 6x7 day grid: the day-of-month (1..31) or 0 for a padding cell.  Rows needed
 * is 5 or 6 (leading/trailing blanks). */
int td_calendar_cell(const td_calendar *c, int row, int col);
int td_calendar_rows(const td_calendar *c);

/* --- app-grid layout + search (plan 4.6: app grid + dash) --- */

/* Case-insensitive (ASCII) substring search used by the app-grid search.  An
 * empty needle matches everything; a NULL haystack/needle never matches
 * (except an empty needle).  Returns 1/0. */
int td_str_icontains(const char *haystack, const char *needle);

typedef struct td_grid td_grid;

td_grid *td_grid_create(void);
void td_grid_destroy(td_grid *g);

/* The area the grid is laid out in (e.g. the Overview region). */
int td_grid_set_area(td_grid *g, int32_t x, int32_t y, int32_t w, int32_t h);
/* Square-ish cells: cell size + the gap between them (gap >= 0). */
int td_grid_set_cell(td_grid *g, int32_t cell_w, int32_t cell_h, int32_t gap);
/* Number of cells to place. */
int td_grid_set_count(td_grid *g, uint32_t count);

int32_t td_grid_columns(const td_grid *g); /* cells per row (>= 1 when valid) */
int32_t td_grid_rows(const td_grid *g);
int32_t td_grid_count(const td_grid *g);

/* Rect for cell `i`; the grid is centred in the area.  TD_ERR_NOTFOUND when
 * i >= count. */
int td_grid_cell_rect(const td_grid *g, uint32_t i, td_rect *out);
/* Cell index under (x,y), or -1 (outside the grid / in a gap). */
int td_grid_hit(const td_grid *g, int32_t x, int32_t y);

/* --- screen-anchored overlays (plan 4.6.2 / 4.6.3) --- */

/* Top-right anchored box: below the panel and `margin` from the top/right edge
 * (the Control Center popup).  Clamped so it never leaves the screen. */
int td_layout_top_right(int32_t screen_w, int32_t panel_h, int32_t margin,
                        int32_t w, int32_t h, td_rect *out);

/* Bottom-centre box `margin` from the bottom edge (the OSD). */
int td_layout_bottom_center(int32_t screen_w, int32_t screen_h, int32_t margin,
                            int32_t w, int32_t h, td_rect *out);

/* The power modal (plan 4.6.3): TD_CC_POWER_MODAL_W wide, `rows` action rows of
 * TD_CC_POWER_ROW_H plus TD_CC_POWER_PAD at the top/bottom, centred. */
#define TD_CC_POWER_ROW_H 56
#define TD_CC_POWER_PAD 12
int td_layout_power_modal(int32_t screen_w, int32_t screen_h, int32_t rows,
                          td_rect *out);

/* --- language + UI strings (plan §5: en/th, default en) --- */

typedef enum {
  TD_LANG_EN = 0,
  TD_LANG_TH,
} td_lang;

/* The default UI language (plan §5: en). */
td_lang td_lang_default(void);
/* Canonical code ("en" / "th"), or NULL for an out-of-range language. */
const char *td_lang_code(td_lang lang);
/* Parse a locale/code ("en", "en_US", "en-US", "th", "th-TH", ...) into a
 * language; matches the primary subtag.  Returns TD_OK / TD_ERR_INVALID. */
int td_lang_parse(const char *code, td_lang *out);

/* A compact set of shell UI strings (plan §5: a two-language table, no
 * gettext).  These are the labels the shell/Control Center draw. */
typedef enum {
  TD_STR_OVERVIEW = 0,
  TD_STR_CONTROL_CENTER,
  TD_STR_APPS,
  TD_STR_SEARCH,
  TD_STR_WIFI,
  TD_STR_BLUETOOTH,
  TD_STR_DARK_MODE,
  TD_STR_DO_NOT_DISTURB,
  TD_STR_AIRPLANE,
  TD_STR_VOLUME,
  TD_STR_BRIGHTNESS,
  TD_STR_POWER,
  TD_STR_LOG_OUT,
  TD_STR_RESTART,
  TD_STR_POWER_OFF,
  TD_STR_CANCEL,
  TD_STR_SCREENSHOT,
  TD_STR_COUNT,
} td_string;

/* Look up `id` in `lang`.  Falls back to English, then to the id's English
 * text for an out-of-range id; NULL only for a bad language. */
const char *td_tr(td_lang lang, td_string id);

/* --- app registry + filtered view + launch (plan 4.6: open TM* from the grid) */

typedef struct td_apps td_apps;

td_apps *td_apps_create(void);
void td_apps_destroy(td_apps *a);
int td_apps_clear(td_apps *a);

/* Register an app.  `id` is required (the .desktop id); `name` (label) and
 * `exec` (launch command) may be NULL.  Duplicate ids replace the entry. */
int td_apps_add(td_apps *a, const char *id, const char *name, const char *exec);

uint32_t td_apps_count(const td_apps *a);
const char *td_apps_id_at(const td_apps *a, uint32_t i);
const char *td_apps_name_at(const td_apps *a, uint32_t i);
const char *td_apps_exec_at(const td_apps *a, uint32_t i);
/* Index of `id`, or -1. */
int td_apps_find(const td_apps *a, const char *id);
/* Label for `id` (the id itself when the name is empty), or NULL when absent. */
const char *td_apps_name(const td_apps *a, const char *id);

/* The visible apps: allowed by `allow` (NULL = all) and matching `query`
 * (id + name, ASCII case-insensitive substring; NULL/empty = all), in
 * insertion order.  Writes up to `max` indices into `out_indices` (may be NULL
 * when max is 0) and stores the total match count in `*out_count`. */
int td_apps_filter(const td_apps *a, const td_appgrid *allow, const char *query,
                   uint32_t *out_indices, uint32_t max, uint32_t *out_count);

/* The exec command to launch the app at index i, or NULL when it has none. */
const char *td_apps_launch(const td_apps *a, uint32_t i);

/* Launch an app Exec line through /bin/sh in a detached child (setsid, stdin
 * /dev/null).  NULL/empty exec is rejected; a failing child never kills the
 * shell.  Returns TD_OK once the child was forked, or TD_ERR_INVALID /
 * TD_ERR_IO. */
/* Launched via a detached /bin/sh -c (fire and forget).  The first word is
 * validated as an executable path or PATH lookup first, so a missing binary
 * returns TD_ERR_NOTFOUND instead of a child that exits 127.  Shell syntax in
 * the command keeps the old behaviour (no pre-check). */
int td_apps_spawn(const char *exec);

/* Load every `*.desktop` in `dir` (Type=Application, skipping NoDisplay/Hidden)
 * into `a`.  Returns TD_OK (even when the directory has no apps), or
 * TD_ERR_INVALID / TD_ERR_NOTFOUND when the directory cannot be opened. */
int td_apps_load_dir(td_apps *a, const char *dir);

/* Read a line-oriented app-grid config file into `g`.  TD_OK / TD_ERR_INVALID
 * (malformed) / TD_ERR_NOTFOUND (cannot open) / TD_ERR_NOMEM. */
int td_appgrid_load_file(td_appgrid *g, const char *path);

/* --- authentication for lock/greeter (M6) --- */

/* PAM via dlopen("libpam.so.0"), no hard build dependency.  AUTO tries PAM and
 * only falls back to the configured password when PAM is unavailable (missing
 * library/service); PAM failures are reported as failures.  FALLBACK skips PAM
 * entirely (development/CI/tests). */
typedef enum {
  TD_AUTH_AUTO = 0,
  TD_AUTH_PAM,
  TD_AUTH_FALLBACK,
} td_auth_mode;

typedef enum {
  TD_AUTH_OK = 0,
  TD_AUTH_FAIL,
  TD_AUTH_LOCKED,     /* account locked/expired (pam_acct_mgmt) */
  TD_AUTH_UNAVAILABLE, /* no PAM and no fallback password */
  TD_AUTH_ERROR,
} td_auth_result;

typedef struct td_auth td_auth;

td_auth *td_auth_create(const char *service, td_auth_mode mode);
void td_auth_destroy(td_auth *a);

/* Authenticate user/password.  `fallback_password` (may be NULL/empty) is only
 * consulted when PAM is unavailable and the mode allows it.  The backend used
 * is td_auth_backend(): "pam" / "fallback" / "unavailable". */
td_auth_result td_auth_check(td_auth *a, const char *user, const char *password,
                             const char *fallback_password);
const char *td_auth_backend(const td_auth *a);
const char *td_auth_result_name(td_auth_result r);

/* --- lock screen + login geometry (plan 4.6.4) --- */

/* Geometry from the spec: a 440x82 entry area, a 440x50 submit button, 44px
 * glyphs at 6px letter-spacing (letter-spacing means a 50px advance), a 100px
 * user row with a 110px chip, 38px user names, and no caret. */
#define TD_LOCK_ENTRY_W 440
#define TD_LOCK_ENTRY_H 82
#define TD_LOCK_BUTTON_H 50
#define TD_LOCK_GLYPH_PX 44
#define TD_LOCK_GLYPH_SPACING 6
#define TD_LOCK_USER_ROW_H 100
#define TD_LOCK_USER_CHIP 110
#define TD_LOCK_USERNAME_PX 38
#define TD_LOCK_GAP 12

/* Glyph advance: TD_LOCK_GLYPH_PX + TD_LOCK_GLYPH_SPACING. */
int td_lock_glyph_advance(void);

typedef struct {
  td_rect entry;    /* 440x82 password area */
  td_rect button;   /* 440x50 submit button, TD_LOCK_GAP below the entry */
  td_rect user_row; /* 100px row, TD_LOCK_GAP above the entry */
  td_rect chip;     /* 110px user chip, left-aligned in the row */
} td_lock_boxes;

/* Centred lock/login layout: the user row sits above the entry with the submit
 * button directly below; everything is centred horizontally and the block is
 * centred vertically.  Returns TD_OK / TD_ERR_INVALID and never leaves `out`
 * partially written on error. */
int td_lock_layout(int32_t screen_w, int32_t screen_h, td_lock_boxes *out);

/* Lock state: locked/unlocked plus a masked password entry.  The entered UTF-8
 * text is stored (for auth) but only its glyph count is ever drawn. */
typedef enum {
  TD_LOCK_UNLOCKED = 0,
  TD_LOCK_LOCKED,
} td_lock_phase;
typedef enum {
  TD_LOCK_AUTH_OK = 0,
  TD_LOCK_AUTH_FAIL,
} td_lock_auth;

typedef struct td_lock td_lock;

td_lock *td_lock_create(void); /* unlocked, empty entry */
void td_lock_destroy(td_lock *l);

int td_lock_phase_of(const td_lock *l);  /* TD_LOCK_UNLOCKED when l is NULL */
int td_lock_is_locked(const td_lock *l); /* 1/0 (0 when NULL) */
int td_lock_lock(td_lock *l);            /* -> LOCKED, clears the entry */
int td_lock_unlock(td_lock *l);          /* -> UNLOCKED, clears the entry */

/* Append the UTF-8 encoding of `codepoint` (rejects 0, surrogates, > U+10FFFF,
 * and an over-long entry); TD_OK / TD_ERR_INVALID / TD_ERR_NOMEM. */
int td_lock_type(td_lock *l, uint32_t codepoint);
int td_lock_backspace(td_lock *l); /* drop the last glyph; TD_OK/INVALID */
int td_lock_clear(td_lock *l);     /* TD_OK / TD_ERR_INVALID */

/* Glyphs entered (count of UTF-8 lead bytes); -1 when l is NULL. */
int td_lock_length(const td_lock *l);
/* The raw entered text ("" when l is NULL); never drawn by the UI. */
const char *td_lock_entry(const td_lock *l);

/* Compare the entry with `expected`: unlock on a match, else stay locked and
 * bump the failed-attempt count.  Always clears the entry.  Returns a
 * td_lock_auth value, or TD_ERR_INVALID when l is NULL. */
int td_lock_submit(td_lock *l, const char *expected);
int td_lock_attempts(const td_lock *l); /* -1 when l is NULL */

/* --- greeter user list (plan 4.6.4: 100px row, 110px chip, 38px name) --- */

typedef struct td_greeter td_greeter;

td_greeter *td_greeter_create(void);
void td_greeter_destroy(td_greeter *g);

/* Add a user.  `username` is required; `display_name` and `avatar` may be NULL.
 * A duplicate username replaces the existing entry (keeping its position). */
int td_greeter_add_user(td_greeter *g, const char *username,
                        const char *display_name, const char *avatar);

uint32_t td_greeter_count(const td_greeter *g);
const char *td_greeter_username_at(const td_greeter *g, uint32_t i);
const char *td_greeter_display_at(const td_greeter *g, uint32_t i); /* "" ok */
const char *td_greeter_avatar_at(const td_greeter *g, uint32_t i);  /* "" ok */
/* The label for a row: the display name, or the username when it is empty;
 * NULL when i is out of range. */
const char *td_greeter_label_at(const td_greeter *g, uint32_t i);

/* The selected row index (0-based), or -1 when none. */
int td_greeter_selected(const td_greeter *g);
/* Select row i; TD_OK / TD_ERR_NOTFOUND (i out of range) / TD_ERR_INVALID. */
int td_greeter_select(td_greeter *g, uint32_t i);

/* --- still images (desktop wallpaper; plan 4.6.5) --- */

/* Decoded still image: 0xAARRGGBB pixels, row-major, no padding. */
typedef struct {
  int32_t width;
  int32_t height;
  uint32_t *pixels;
} td_image;

/* Load a binary PPM (P6, maxval 255).  Returns TD_OK, TD_ERR_NOTFOUND when the
 * file is absent, TD_ERR_INVALID for a malformed file, TD_ERR_NOMEM. */
int td_image_load_ppm(const char *path, td_image *out);

/* Free pixels and zero the struct. */
void td_image_free(td_image *img);

/* Nearest-neighbour stretch of `src` into a dw x dh destination (the image is
 * stretched, not letterboxed: wallpapers are composed at the screen aspect). */
int td_image_scale_into(const td_image *src, uint32_t *dst, int32_t dw,
                        int32_t dh);

/* --- wallpaper player (plan 4.6.5) --- */

/* Animated wallpapers run at 30 FPS and decode at most 1280x720; stills are
 * unrestricted. */
#define TD_WALLPAPER_FPS 30
#define TD_WALLPAPER_DECODE_W 1280
#define TD_WALLPAPER_DECODE_H 720

typedef enum {
  TD_WALLPAPER_STILL = 0,
  TD_WALLPAPER_ANIMATED,
} td_wallpaper_kind;

typedef enum {
  TD_WALLPAPER_GDM = 0, /* login screen */
  TD_WALLPAPER_LOCK,    /* lock screen */
  TD_WALLPAPER_DESKTOP, /* session background */
} td_wallpaper_mode;

typedef enum {
  TD_WALLPAPER_DARK = 0,
  TD_WALLPAPER_LIGHT,
} td_wallpaper_scheme;

/* Canonical names ("still"/"animated", "gdm"/"lock"/"desktop",
 * "dark"/"light"); NULL for an out-of-range value. */
const char *td_wallpaper_kind_name(int kind);
const char *td_wallpaper_mode_name(int mode);
const char *td_wallpaper_scheme_name(int scheme);
/* Parse a code (case-insensitive) into the enum; TD_OK / TD_ERR_INVALID. */
int td_wallpaper_kind_parse(const char *code, int *out);
int td_wallpaper_mode_parse(const char *code, int *out);
int td_wallpaper_scheme_parse(const char *code, int *out);

/* 1 when a wallpaper is within the animated decode limit: stills always, an
 * animated one only when width <= TD_WALLPAPER_DECODE_W and height <=
 * TD_WALLPAPER_DECODE_H. */
int td_wallpaper_within_decode_limit(int kind, int32_t width, int32_t height);

typedef struct td_wallpapers td_wallpapers;

td_wallpapers *td_wallpapers_create(void);
void td_wallpapers_destroy(td_wallpapers *ws);

/* Register a wallpaper: `name` and `path` are required; duplicate names replace
 * in place.  An animated entry beyond the decode limit is rejected
 * (TD_ERR_INVALID). */
int td_wallpapers_add(td_wallpapers *ws, const char *name, const char *path,
                      int mode, int scheme, int kind, int32_t width,
                      int32_t height);

uint32_t td_wallpapers_count(const td_wallpapers *ws);
const char *td_wallpapers_name_at(const td_wallpapers *ws, uint32_t i);
const char *td_wallpapers_path_at(const td_wallpapers *ws, uint32_t i);
int td_wallpapers_mode_at(const td_wallpapers *ws, uint32_t i);   /* -1 bad */
int td_wallpapers_scheme_at(const td_wallpapers *ws, uint32_t i);
int td_wallpapers_kind_at(const td_wallpapers *ws, uint32_t i);
int td_wallpapers_width_at(const td_wallpapers *ws, uint32_t i);
int td_wallpapers_height_at(const td_wallpapers *ws, uint32_t i);

/* Choose the wallpaper index for (mode, scheme): the first exact match in
 * insertion order, else the first entry of that mode, else -1. */
int td_wallpapers_pick(const td_wallpapers *ws, int mode, int scheme);

/* Per-monitor override: assign `index` (must be in range) to `monitor`; TD_OK /
 * TD_ERR_INVALID / TD_ERR_NOTFOUND (index out of range).  An assignment of the
 * same monitor replaces the previous one; assigning -1 clears it. */
int td_wallpapers_assign(td_wallpapers *ws, uint32_t monitor, int index);
/* The assigned index for `monitor`, or -1 when none / invalid. */
int td_wallpapers_assigned(const td_wallpapers *ws, uint32_t monitor);
/* What `monitor` should show: its assignment, else td_wallpapers_pick(mode,
 * scheme). */
int td_wallpapers_for_monitor(const td_wallpapers *ws, uint32_t monitor,
                              int mode, int scheme);

/* Parse a wallpaper config file (`/etc/tmos/wallpapers/<name>.json`): either a
 * top-level array of wallpaper objects or an object with a "wallpapers" array.
 * Each object has name/path (required), optional mode/scheme/kind codes and
 * optional width/height integers.  Entries are added as each object completes.
 * Returns TD_OK, or TD_ERR_INVALID (syntax/schema) / TD_ERR_NOMEM. */
int td_wallpapers_parse(td_wallpapers *ws, const char *json, size_t len);

/* Read the wallpaper config file at `path` and parse it with
 * td_wallpapers_parse.  Returns TD_OK / TD_ERR_IO (cannot open/read) /
 * TD_ERR_INVALID (parse error or file too large) / TD_ERR_NOMEM. */
int td_wallpapers_load_file(td_wallpapers *ws, const char *path);

/* --- polkit authentication agent (plan 4.6.6) --- */

#define TD_POLKIT_FIELD_EM 20 /* password field width in em */
#define TD_POLKIT_DOT_PX 10   /* square password dot */
#define TD_POLKIT_DOT_GAP 6   /* gap between square dots */

/* The square-cornered "apps" prompt: radius 0, no caret, no solid scrim. */
typedef struct {
  int32_t radius;   /* 0 */
  int32_t field_em; /* 20 */
  int32_t caret;    /* 0 — no caret */
  int32_t scrim;    /* 0 — no solid scrim behind the dialog */
} td_polkit_style;

td_polkit_style td_polkit_prompt_style(void);

/* Password field width in pixels for a font `em_px` (>= 1): field_em * em_px.
 * Returns 0 for an invalid em. */
int32_t td_polkit_field_width(int32_t em_px);

/* Centred square password dots for a field of `field_w` px: capacity is
 * (field_w + gap) / (dot + gap); the drawn count is min(len, capacity) and
 * `*offset_x` centres them horizontally.  TD_OK / TD_ERR_INVALID. */
int td_polkit_dots(int32_t field_w, int32_t dot_px, int32_t gap_px, uint32_t len,
                   uint32_t *count, int32_t *offset_x);

typedef enum {
  TD_POLKIT_AUTHENTICATE = 0, /* user authenticated */
  TD_POLKIT_CANCEL,           /* user dismissed / cancelled */
} td_polkit_result;

typedef struct td_polkit_agent td_polkit_agent;

td_polkit_agent *td_polkit_agent_create(void);
void td_polkit_agent_destroy(td_polkit_agent *a);

/* Queue an authentication request: `action_id` and `message` required, `cookie`
 * optional.  A duplicate `id` replaces the queued request in place.  TD_OK /
 * TD_ERR_INVALID / TD_ERR_NOMEM. */
int td_polkit_agent_request(td_polkit_agent *a, uint32_t id,
                            const char *action_id, const char *message,
                            const char *cookie);

uint32_t td_polkit_agent_pending(const td_polkit_agent *a);
/* Front-of-queue request id, or -1 when empty. */
int td_polkit_agent_active(const td_polkit_agent *a);
/* Lookups by id (NULL when absent). */
const char *td_polkit_agent_action(const td_polkit_agent *a, uint32_t id);
const char *td_polkit_agent_message(const td_polkit_agent *a, uint32_t id);
const char *td_polkit_agent_cookie(const td_polkit_agent *a, uint32_t id);

/* Answer the front-of-queue request with `result`; returns the answered id, or
 * -1 when nothing is pending / `result` is invalid. */
int td_polkit_agent_answer(td_polkit_agent *a, int result);

/* --- status notifier (tray) model (plan M7: StatusNotifier/AppIndicator, no
 * XEmbed) --- */

/* The label the shell appends to every tray item's context menu.  Closing goes
 * through the app (a graceful client request), never SIGKILL. */
#define TD_TRAY_CLOSE_LABEL "Close app"

typedef enum {
  TD_TRAY_PASSIVE = 0, /* not shown */
  TD_TRAY_ACTIVE,      /* normal indicator */
  TD_TRAY_NEEDS_ATTENTION,
} td_tray_status;

/* Canonical names ("passive"/"active"/"needs-attention"); NULL for a bad value.
 * Parse is case-insensitive; TD_OK / TD_ERR_INVALID. */
const char *td_tray_status_name(int status);
int td_tray_status_parse(const char *code, int *out);

typedef enum {
  TD_TRAY_ENTRY_NORMAL = 0,
  TD_TRAY_ENTRY_SEPARATOR,
} td_tray_entry_kind;

typedef struct td_tray_menu td_tray_menu;

td_tray_menu *td_tray_menu_create(void);
void td_tray_menu_destroy(td_tray_menu *m);
/* Append an entry.  A separator ignores `label` (may be NULL); a normal entry
 * needs a non-empty `label`.  The entry's source menu id is -1.
 * TD_OK / TD_ERR_INVALID / TD_ERR_NOMEM. */
int td_tray_menu_append(td_tray_menu *m, const char *label, int kind);
/* Like td_tray_menu_append but also records the source menu entry id (a
 * com.canonical.dbusmenu id, or -1 when none). */
int td_tray_menu_append_id(td_tray_menu *m, const char *label, int kind,
                           int32_t menu_id);
/* Append an entry recording its source id and dbusmenu toggle state.
 * `toggle_type` is 0 none, 1 checkmark, 2 radio; `toggle_state` is -1 unknown,
 * else 0/1.  A separator ignores the toggle fields.  TD_OK / TD_ERR_INVALID
 * (bad kind or out-of-range toggle value) / TD_ERR_NOMEM. */
int td_tray_menu_append_full(td_tray_menu *m, const char *label, int kind,
                             int32_t menu_id, int toggle_type,
                             int toggle_state);
uint32_t td_tray_menu_count(const td_tray_menu *m);
const char *td_tray_menu_label_at(const td_tray_menu *m, uint32_t i);
int td_tray_menu_kind_at(const td_tray_menu *m, uint32_t i); /* -1 bad */
/* Source menu entry id for entry `i` (-1 when none or bad index). */
int32_t td_tray_menu_id_at(const td_tray_menu *m, uint32_t i);
/* Toggle kind (0 none, 1 checkmark, 2 radio) / state (-1 unknown, else 0/1)
 * for entry `i`; both return -1 for a bad index. */
int td_tray_menu_toggle_type_at(const td_tray_menu *m, uint32_t i);
int td_tray_menu_toggle_state_at(const td_tray_menu *m, uint32_t i);
/* Index of the first normal entry whose label equals `label`
 * (case-insensitive), or -1 when none / bad arguments. */
int td_tray_menu_find_label(const td_tray_menu *m, const char *label);

typedef struct td_tray td_tray;

td_tray *td_tray_create(void);
void td_tray_destroy(td_tray *t);

/* Register a StatusNotifierItem: `id` and `icon_name` are required, `title` may
 * be NULL.  `status` is a td_tray_status.  A duplicate id replaces in place
 * (keeping its position, including its own menu).  TD_OK / TD_ERR_INVALID /
 * TD_ERR_NOMEM. */
int td_tray_register(td_tray *t, const char *id, const char *title,
                     const char *icon_name, int status);
/* Remove item `id`; TD_OK / TD_ERR_NOTFOUND. */
int td_tray_remove(td_tray *t, const char *id);

uint32_t td_tray_count(const td_tray *t);
const char *td_tray_id_at(const td_tray *t, uint32_t i);
const char *td_tray_title_at(const td_tray *t, uint32_t i); /* "" ok */
const char *td_tray_icon_at(const td_tray *t, uint32_t i);
int td_tray_status_at(const td_tray *t, uint32_t i); /* -1 bad */

/* Index of item `id`, or -1 when absent. */
int td_tray_index(const td_tray *t, const char *id);
/* Set the status of item `id`; TD_OK / TD_ERR_NOTFOUND / TD_ERR_INVALID. */
int td_tray_set_status(td_tray *t, const char *id, int status);
/* Number of items with the given status (0 for an invalid status). */
uint32_t td_tray_count_status(const td_tray *t, int status);

/* The item's own menu (StatusNotifierItem Menu), created on first append;
 * NULL when the item is absent or has none. */
td_tray_menu *td_tray_item_menu(td_tray *t, const char *id);
/* Add an entry to item `id`'s own menu (creates it on demand).  TD_OK /
 * TD_ERR_INVALID / TD_ERR_NOTFOUND / TD_ERR_NOMEM. */
int td_tray_menu_add(td_tray *t, const char *id, const char *label, int kind);
/* Like td_tray_menu_add but records the source menu entry id (a
 * com.canonical.dbusmenu id, or -1 when none). */
int td_tray_menu_add_id(td_tray *t, const char *id, const char *label, int kind,
                        int32_t menu_id);
/* Like td_tray_menu_add_id but also records the dbusmenu toggle type/state
 * (see td_tray_menu_append_full).  TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND /
 * TD_ERR_NOMEM. */
int td_tray_menu_add_full(td_tray *t, const char *id, const char *label,
                          int kind, int32_t menu_id, int toggle_type,
                          int toggle_state);

/* Left-click: activate item `i`.  Returns the item's id (so the shell can ask
 * the app to Activate), or NULL when `i` is out of range. */
const char *td_tray_activate(const td_tray *t, uint32_t i);

/* Right-click: build the context menu for item `i` into `menu` (cleared
 * first): the item's own entries followed by the TMOS TD_TRAY_CLOSE_LABEL
 * entry.  TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND. */
int td_tray_context_menu(const td_tray *t, uint32_t i, td_tray_menu *menu);

/* --- MPRIS media player model (plan M7: control from the panel) --- */

#define TD_MPRIS_MAX_ARTISTS 4
#define TD_MPRIS_VOLUME_MAX 100

typedef enum {
  TD_MPRIS_STOPPED = 0,
  TD_MPRIS_PAUSED,
  TD_MPRIS_PLAYING,
} td_mpris_status;

typedef enum {
  TD_MPRIS_LOOP_NONE = 0,
  TD_MPRIS_LOOP_TRACK,
  TD_MPRIS_LOOP_PLAYLIST,
} td_mpris_loop;

/* Canonical names ("stopped"/"paused"/"playing", "none"/"track"/"playlist");
 * NULL for a bad value.  Parse is case-insensitive; TD_OK / TD_ERR_INVALID. */
const char *td_mpris_status_name(int status);
int td_mpris_status_parse(const char *code, int *out);
const char *td_mpris_loop_name(int loop);
int td_mpris_loop_parse(const char *code, int *out);

typedef struct td_mpris_player td_mpris_player;

td_mpris_player *td_mpris_player_create(void);
void td_mpris_player_destroy(td_mpris_player *p);

/* Player identity (the MPRIS bus-name suffix/desktop id).  Required, non-empty
 * for the player to be usable.  TD_OK / TD_ERR_INVALID. */
int td_mpris_player_set_name(td_mpris_player *p, const char *name);
const char *td_mpris_player_name(const td_mpris_player *p); /* "" until set */

/* Metadata.  `title`/`album` may be NULL (-> ""). */
int td_mpris_player_set_title(td_mpris_player *p, const char *title);
int td_mpris_player_set_album(td_mpris_player *p, const char *album);
const char *td_mpris_player_title(const td_mpris_player *p);
const char *td_mpris_player_album(const td_mpris_player *p);

/* Artists (up to TD_MPRIS_MAX_ARTISTS; a duplicate is ignored).  TD_OK /
 * TD_ERR_INVALID / TD_ERR_NOMEM; a full list is TD_ERR_BUSY. */
int td_mpris_player_add_artist(td_mpris_player *p, const char *artist);
uint32_t td_mpris_player_artist_count(const td_mpris_player *p);
const char *td_mpris_player_artist(const td_mpris_player *p, uint32_t i);

/* Playback status / loop / shuffle. */
int td_mpris_player_set_status(td_mpris_player *p, int status);
int td_mpris_player_status(const td_mpris_player *p);
int td_mpris_player_set_loop(td_mpris_player *p, int loop);
int td_mpris_player_loop(const td_mpris_player *p);
int td_mpris_player_set_shuffle(td_mpris_player *p, int on);
int td_mpris_player_shuffle(const td_mpris_player *p);

/* Position within the track, in microseconds (>= 0; negative is
 * TD_ERR_INVALID). */
int td_mpris_player_set_position(td_mpris_player *p, int64_t us);
int64_t td_mpris_player_position(const td_mpris_player *p);

/* Track length in microseconds (-1 = unknown; < -1 is TD_ERR_INVALID). */
int td_mpris_player_set_length(td_mpris_player *p, int64_t us);
int64_t td_mpris_player_length(const td_mpris_player *p);

/* Advance the position by `delta_us` while playing.  When a known length is
 * reached the position is clamped to it and the status becomes stopped (end of
 * track).  Paused/stopped players do not move.  TD_OK / TD_ERR_INVALID. */
int td_mpris_player_tick(td_mpris_player *p, int64_t delta_us);

/* Volume, percent 0..100 (clamped). */
int td_mpris_player_set_volume(td_mpris_player *p, int pct);
int td_mpris_player_volume(const td_mpris_player *p);

/* What the panel may enable.  Default: control/play/pause/go-next/go-previous/
 * seek all on. */
typedef enum {
  TD_MPRIS_CAP_CONTROL = 0, /* master gate: when off, no control is allowed */
  TD_MPRIS_CAP_PLAY,
  TD_MPRIS_CAP_PAUSE,
  TD_MPRIS_CAP_GO_NEXT,
  TD_MPRIS_CAP_GO_PREVIOUS,
  TD_MPRIS_CAP_SEEK,
  TD_MPRIS_CAP_COUNT,
} td_mpris_cap;

int td_mpris_player_set_cap(td_mpris_player *p, int cap, int on);
int td_mpris_player_cap(const td_mpris_player *p, int cap); /* -1 bad cap */

/* Controls.  play/pause/play_pause/stop change the status and seek adjusts the
 * position; each needs TD_MPRIS_CAP_CONTROL and its own capability.  TD_OK /
 * TD_ERR_INVALID / TD_ERR_NOTFOUND (player unusable or not allowed). */
int td_mpris_player_play(td_mpris_player *p);
int td_mpris_player_pause(td_mpris_player *p);
int td_mpris_player_play_pause(td_mpris_player *p); /* toggle */
int td_mpris_player_stop(td_mpris_player *p);       /* also rewinds position */
int td_mpris_player_seek(td_mpris_player *p, int64_t delta_us);

/* "Artist1, Artist2 - Title" into buf (n bytes); the empty string when nothing
 * is known.  Returns the number of bytes that would be written (like snprintf),
 * or -1 for a bad argument. */
int td_mpris_player_label(const td_mpris_player *p, char *buf, size_t n);

/* --- MPRIS registry (plan M7: the panel shows one active player) --- */

typedef struct td_mpris_registry td_mpris_registry;

td_mpris_registry *td_mpris_registry_create(void);
void td_mpris_registry_destroy(td_mpris_registry *r);

/* Add a player by its bus name and return the registry-owned player; adding an
 * existing name returns the existing player (so its metadata can be refreshed).
 * NULL on a bad argument / OOM. */
td_mpris_player *td_mpris_registry_add(td_mpris_registry *r, const char *name);
/* Remove the player named `name`; TD_OK / TD_ERR_NOTFOUND / TD_ERR_INVALID. */
int td_mpris_registry_remove(td_mpris_registry *r, const char *name);

uint32_t td_mpris_registry_count(const td_mpris_registry *r);
td_mpris_player *td_mpris_registry_player(td_mpris_registry *r, uint32_t i);
td_mpris_player *td_mpris_registry_find(td_mpris_registry *r, const char *name);

/* Choose which player the panel shows; an absent name is TD_ERR_NOTFOUND (the
 * current choice is left alone).  The active player falls back to the first
 * player when the explicit choice is gone or was never set.  NULL when the
 * registry is empty. */
int td_mpris_registry_set_active(td_mpris_registry *r, const char *name);
td_mpris_player *td_mpris_registry_active(td_mpris_registry *r);

/* --- clipboard panel/history UI model (plan M7: clipboard has no UI yet) --- */

#define TD_CLIPUI_MAX 16
#define TD_CLIPUI_TEXT_MAX 256

typedef struct td_clipui td_clipui;

td_clipui *td_clipui_create(void);
void td_clipui_destroy(td_clipui *c);

/* Publish a new copy, newest first.  `text` must be non-empty and at most
 * TD_CLIPUI_TEXT_MAX-1 bytes.  An identical existing text is moved to the top
 * (keeping its pinned flag) instead of duplicated.  At the cap the oldest
 * unpinned entry is dropped; when every entry is pinned TD_ERR_BUSY is
 * returned and nothing is added.  TD_OK / TD_ERR_INVALID / TD_ERR_BUSY. */
int td_clipui_publish(td_clipui *c, const char *mime, const char *text);

uint32_t td_clipui_count(const td_clipui *c);
const char *td_clipui_text(const td_clipui *c, uint32_t i); /* NULL out of range */
const char *td_clipui_mime(const td_clipui *c, uint32_t i); /* NULL out of range */

/* Pinned entries survive td_clipui_clear and are never dropped at the cap. */
int td_clipui_pin(td_clipui *c, uint32_t i, int on);
int td_clipui_pinned(const td_clipui *c, uint32_t i); /* -1 out of range */

/* Drop every unpinned entry (keeps order).  TD_OK always. */
int td_clipui_clear(td_clipui *c);

/* Popup selection.  td_clipui_select needs an in-range index (else
 * TD_ERR_NOTFOUND); td_clipui_move steps +/-1 with wrap-around and returns the
 * new index (or -1 when the list is empty). */
int td_clipui_select(td_clipui *c, uint32_t i);
int td_clipui_move(td_clipui *c, int delta);
int td_clipui_selected(const td_clipui *c); /* index or -1 */

/* Paste the selected text into buf; TD_OK / TD_ERR_NOTFOUND (nothing selected) /
 * TD_ERR_INVALID. */
int td_clipui_activate(td_clipui *c, char *buf, size_t n);

/* One-line label for entry i: tabs/newlines become spaces and long text is
 * truncated with "...".  Returns the bytes that would be written (like
 * snprintf), or -1 for a bad argument (NULL c/buf or an out-of-range index). */
int td_clipui_label(const td_clipui *c, uint32_t i, char *buf, size_t n);

#endif /* TD_WIDGET_H */
