/* td-widget-render.h — draw a libtd-widget scene with libtd-render.
 *
 * Kept separate from td-widget.h so the core scene/workspace API does not pull
 * in libtd-render: only modules that actually composite (td-compositor, this
 * module's tests) include this header and link libtd-render.
 */
#ifndef TD_WIDGET_RENDER_H
#define TD_WIDGET_RENDER_H

#include "td-vkcomp.h"
#include "td-widget.h"

/* Map the scene's visible nodes, in render order (bottom..top), onto vkcomp
 * layers.  A node with a texture becomes an SHM layer (destination clamped to
 * the texture size); a coloured node without a texture becomes a SOLID layer;
 * a node with neither is skipped.  Returns the number of layers written
 * (<= `max`). */
uint32_t td_scene_build_layers(const td_scene *s, td_vkcomp_layer *layers,
                               uint32_t max);

/* Map a visible cursor to a vkcomp SHM layer (destination = position - hotspot).
 * TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND (hidden, no texture, or no size). */
int td_cursor_to_layer(const td_cursor *c, td_vkcomp_layer *out);

/* Composite the scene into a new width x height BGRA8 frame via `vk`
 * (td_vkcomp_render).  TD_OK on success; TD_ERR_NOTFOUND when the scene is
 * empty or nothing is drawable; TD_ERR_INVALID on bad args.  The caller frees
 * the frame with td_vkcomp_frame_free(). */
int td_scene_render(const td_scene *s, td_vkcomp *vk, int32_t width,
                    int32_t height, td_vkcomp_frame **out);

/* Like td_scene_render, but draws `cursor` on top when it is visible.  A
 * hidden/empty cursor is ignored. */
int td_scene_render_with_cursor(const td_scene *s, const td_cursor *cursor,
                                td_vkcomp *vk, int32_t width, int32_t height,
                                td_vkcomp_frame **out);

/* --- window decoration rendering --- */

/* Colours for the client-side window decoration (straight-alpha RGBA). */
typedef struct {
  uint8_t border[4];
  uint8_t title[4];        /* inactive title bar */
  uint8_t title_active[4]; /* focused title bar */
  uint8_t close[4];
  uint8_t maximize[4];
  uint8_t minimize[4];
} td_decor_colors;

td_decor_colors td_decor_default_colors(void);
int td_decor_colors_valid(const td_decor_colors *c);

/* Map a window's decoration (border + title bar + buttons) onto vkcomp SOLID
 * layers, in paint order (border, title, buttons).  `active` picks the focused
 * title colour.  Returns the number of layers written (<= `max`); 0 on bad
 * args.  The client content is not drawn (composite it over the content rect). */
uint32_t td_decor_build_layers(const td_decor_style *st, td_rect frame,
                               const td_decor_colors *colors, int active,
                               td_vkcomp_layer *layers, uint32_t max);

/* Composite just the decoration onto a new width x height BGRA8 frame (the
 * un-decorated area stays transparent).  TD_OK / TD_ERR_NOTFOUND (nothing to
 * draw) / TD_ERR_INVALID.  Caller frees with td_vkcomp_frame_free(). */
int td_decor_render(const td_decor_style *st, td_rect frame,
                    const td_decor_colors *colors, int active, td_vkcomp *vk,
                    int32_t width, int32_t height, td_vkcomp_frame **out);

/* --- window / desktop composition --- */

/* Compose one decorated window: the decoration layers (border/title/buttons)
 * followed by the client content drawn inside the content rect.  `frame` is the
 * outer frame; `info` describes the node (texture or flat colour).  Content is
 * cropped to the texture (no scaling).  Returns the number of layers written
 * (<= `max`); 0 on bad args or nothing drawable. */
uint32_t td_window_build_layers(const td_decor_style *st,
                                const td_decor_colors *colors, td_rect frame,
                                int active, const td_scene_node_info *info,
                                td_vkcomp_layer *layers, uint32_t max);

/* Compose a whole desktop: walk the scene in render order, decorate every node
 * the WM manages (the focused window uses the active title colour), draw the
 * rest plainly, then put `cursor` on top, and composite onto a new width x
 * height BGRA8 frame.  `wm`/`st`/`colors` may be NULL to draw nodes plainly.
 * TD_OK / TD_ERR_NOTFOUND (nothing drawable) / TD_ERR_INVALID / TD_ERR_NOMEM.
 * Caller frees the frame with td_vkcomp_frame_free(). */
int td_desktop_render(const td_scene *scene, td_wm *wm,
                      const td_decor_style *st, const td_decor_colors *colors,
                      const td_cursor *cursor, td_vkcomp *vk, int32_t width,
                      int32_t height, td_vkcomp_frame **out);

/* Like td_desktop_render, but shift every layer horizontally by `shift_x`
 * (positive = right) — used to slide a workspace during a switch transition.
 * Offsets come from td_transition_slide_offsets().  Parts shifted off the output
 * are clipped.  Same returns as td_desktop_render. */
int td_desktop_render_shifted(const td_scene *scene, td_wm *wm,
                              const td_decor_style *st,
                              const td_decor_colors *colors,
                              const td_cursor *cursor, int32_t shift_x,
                              td_vkcomp *vk, int32_t width, int32_t height,
                              td_vkcomp_frame **out);

/* Band a panel/overlay is composited in, relative to the desktop windows. */
typedef enum {
  TD_PANEL_BACKGROUND = 0, /* below the windows (wallpaper) */
  TD_PANEL_BOTTOM,         /* below the windows, above BACKGROUND */
  TD_PANEL_TOP,            /* above the windows (a panel) */
  TD_PANEL_OVERLAY,        /* above the windows and TOP, below the cursor */
} td_panel_band;

/* A panel/overlay rectangle composited around the desktop windows — a texture
 * (SHM, cropped to the texture size, no scaling) or a flat colour, at `rect`,
 * in `band`.  Used for layer-shell surfaces (wallpaper, panels, overlays). */
typedef struct {
  const td_texture *texture; /* when non-NULL, SHM blit */
  int has_color;             /* when texture is NULL and set, flat fill */
  uint8_t color[4];          /* straight-alpha RGBA */
  td_rect rect;
  td_panel_band band;
} td_widget_panel;

/* Like td_desktop_render, then composite `panel_count` panels around the
 * windows: BACKGROUND/BOTTOM panels under the windows and TOP/OVERLAY panels
 * over them (but under the cursor), each in array order within its band.
 * `panels` may be NULL/0.  Same returns as td_desktop_render. */
int td_desktop_render_panels(const td_scene *scene, td_wm *wm,
                             const td_decor_style *st,
                             const td_decor_colors *colors,
                             const td_cursor *cursor,
                             const td_widget_panel *panels, int panel_count,
                             td_vkcomp *vk, int32_t width, int32_t height,
                             td_vkcomp_frame **out);

/* --- alt-tab switcher popup --- */

/* Layout/colours for the switcher popup.  `item_w`/`item_h` size a thumbnail,
 * `spacing` gap between items, `padding` panel inset, `border` the selection
 * frame thickness (all >= 0 except the item sizes, which must be > 0). */
typedef struct {
  int32_t item_w;
  int32_t item_h;
  int32_t spacing;
  int32_t padding;
  int32_t border;
  uint8_t panel[4];     /* panel background */
  uint8_t highlight[4]; /* selected-item frame */
  uint8_t item[4];      /* fill for a window with no texture */
} td_switcher_style;

td_switcher_style td_switcher_default_style(void);
int td_switcher_style_valid(const td_switcher_style *st);

/* Panel rect for `count` items centred in width x height.  TD_OK /
 * TD_ERR_INVALID. */
int td_switcher_panel_rect(const td_switcher_style *st, int32_t count,
                           int32_t width, int32_t height, td_rect *out);

/* Map an active switcher into layers: the panel, one box per item (the window
 * texture cropped to the box, or a flat fill), then a highlight frame around
 * the selected item.  Returns layers written (<= `max`); 0 when inactive/empty
 * or on bad args. */
uint32_t td_switcher_build_layers(const td_switcher *sw,
                                  const td_switcher_style *st, int32_t width,
                                  int32_t height, td_vkcomp_layer *layers,
                                  uint32_t max);

/* Composite the switcher popup onto a new width x height BGRA8 frame.  TD_OK /
 * TD_ERR_NOTFOUND (inactive/empty) / TD_ERR_INVALID. */
int td_switcher_render(const td_switcher *sw, const td_switcher_style *st,
                       td_vkcomp *vk, int32_t width, int32_t height,
                       td_vkcomp_frame **out);

#endif /* TD_WIDGET_RENDER_H */
