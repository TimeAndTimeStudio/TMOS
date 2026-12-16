/* td-dbusmenu.h — com.canonical.dbusmenu codec (phase M7).
 *
 * A StatusNotifierItem exposes its menu as an object implementing
 * com.canonical.dbusmenu.  The panel calls GetLayout to fetch the tree once
 * (as a flat, pre-order list with depth) and Event to report a click; it also
 * calls AboutToShow before opening.  This file builds those calls and decodes
 * the GetLayout reply; it is pure (no bus I/O, no libdbus).
 */
#ifndef TD_DBUSMENU_H
#define TD_DBUSMENU_H

#include <stddef.h>
#include <stdint.h>

#define TD_DBUSMENU_IFACE "com.canonical.dbusmenu"
#define TD_DBUSMENU_STR_MAX 256
#define TD_DBUSMENU_MAX_ENTRIES 64

/* One menu node flattened in pre-order.  `depth` is the nesting level (the
 * root node is 0, its children 1, ...). */
typedef struct {
  int32_t id;
  char label[TD_DBUSMENU_STR_MAX];
  char type[TD_DBUSMENU_STR_MAX]; /* "standard" / "separator" (default standard) */
  int enabled;                     /* -1 unknown, else 0/1 (default enabled) */
  int visible;                     /* -1 unknown, else 0/1 (default visible) */
  int toggle_type;  /* 0 none, 1 checkmark, 2 radio */
  int toggle_state; /* -1 unknown, else 0/1 (checkbox/radio state) */
  int depth;
  int has_children;
} td_dbusmenu_entry;

/* Reset every field (id 0, empty strings, enabled/visible/toggle_state -1,
 * toggle_type 0, depth 0). */
void td_dbusmenu_entry_init(td_dbusmenu_entry *e);

/* GetLayout(i i as): parent id, recursion depth, requested property names.
 * An empty (nprops 0) list asks for all properties.  TD_OK / TD_ERR_INVALID. */
int td_dbusmenu_build_get_layout(int32_t parent_id, int32_t depth,
                                 const char *const *props, size_t nprops,
                                 void *out, size_t cap, size_t *out_len);

/* Event(i s v u): item id, event id ("clicked"), event data (an empty a{sv})
 * and a timestamp.  TD_OK / TD_ERR_INVALID. */
int td_dbusmenu_build_event(int32_t id, const char *event_id, uint32_t timestamp,
                            void *out, size_t cap, size_t *out_len);

/* AboutToShow(i): item id to open.  TD_OK / TD_ERR_INVALID. */
int td_dbusmenu_build_about_to_show(int32_t id, void *out, size_t cap,
                                    size_t *out_len);

/* Decode a GetLayout reply (u(ia{sv}av)): the revision, then the root node's
 * (id, properties, children) recursively flattened.  Fills up to `cap` entries
 * and writes the number stored.  TD_OK / TD_ERR_INVALID / TD_ERR_BUSY (more
 * than `cap` nodes) / TD_ERR_IO. */
int td_dbusmenu_parse_layout(const void *body, size_t body_len,
                             td_dbusmenu_entry *entries, size_t cap,
                             size_t *count);

#endif /* TD_DBUSMENU_H */
