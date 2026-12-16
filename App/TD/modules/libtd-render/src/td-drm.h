/* td-drm.h — DRM/KMS types and output selection (plan section 4.4).
 *
 * TD talks to KMS with raw ioctls (no libdrm).  This header defines the
 * smallest subset we need plus a *pure* output-selection routine that is unit
 * tested without hardware (fixtures feed synthetic resource tables).
 */
#ifndef TD_DRM_H
#define TD_DRM_H

#include <stdint.h>

#define TD_DRM_MAX_NAME 64
#define TD_DRM_MAX_CRTCS 16

/* connector connection states (values mirror the DRM UAPI: DRM_MODE_CONNECTED
 * is 1, DRM_MODE_DISCONNECTED is 2, DRM_MODE_UNKNOWNCONNECTION is 3). */
enum {
  TD_DRM_CONNECTED = 1,
  TD_DRM_DISCONNECTED = 2,
  TD_DRM_UNKNOWN = 3,
};

/* mode type flags (mirror DRM_MODE_TYPE_*) */
#define TD_DRM_MODE_PREFERRED 0x8u
#define TD_DRM_MODE_DRIVER 0x4u

typedef struct {
  uint32_t clock;    /* kHz */
  uint32_t hdisplay; /* width */
  uint32_t hsync_start;
  uint32_t hsync_end;
  uint32_t htotal;
  uint32_t vdisplay; /* height */
  uint32_t vsync_start;
  uint32_t vsync_end;
  uint32_t vtotal;
  uint32_t vrefresh; /* Hz */
  uint32_t type;     /* TD_DRM_MODE_* flags */
  char name[TD_DRM_MAX_NAME];
} td_drm_mode;

typedef struct {
  uint32_t id;
  uint32_t type;       /* DRM_MODE_CONNECTOR_* */
  uint32_t connection; /* TD_DRM_CONNECTED / _DISCONNECTED / _UNKNOWN */
  uint32_t encoder_id;
  uint32_t crtc_id;
  uint32_t mm_width;
  uint32_t mm_height;
  char name[TD_DRM_MAX_NAME];
  uint32_t mode_count;
  td_drm_mode *modes; /* owned heap array */
  int preferred;      /* index of preferred mode, or -1 */
} td_drm_connector;

typedef struct {
  uint32_t id;
  uint32_t crtc_id; /* CRTC currently bound, or 0 */
} td_drm_encoder;

typedef struct {
  uint32_t id;
} td_drm_crtc;

typedef struct {
  uint32_t count_connectors;
  uint32_t count_crtcs;
  uint32_t count_encoders;
  td_drm_connector *connectors;
  td_drm_crtc *crtcs;
  td_drm_encoder *encoders;
} td_drm_resources;

/* Selected output: one connector bound to one CRTC at one mode. */
typedef struct {
  uint32_t connector_id;
  uint32_t crtc_id;
  uint32_t width;
  uint32_t height;
  uint32_t vrefresh;
  char name[TD_DRM_MAX_NAME];
} td_drm_output;

/* --- hotplug snapshots (plan 4.4: poll connectors, add/remove outputs) ----- */

/* One drivable output: a connected connector with a chosen mode and CRTC. */
typedef struct {
  uint32_t connector_id;
  uint32_t crtc_id;
  uint32_t width;
  uint32_t height;
  uint32_t vrefresh;
  char name[TD_DRM_MAX_NAME];
} td_drm_output_snapshot;

/* Kinds emitted by td_drm_diff(): an output appeared, disappeared, or kept its
 * connector but changed CRTC/mode. */
enum {
  TD_DRM_HOTPLUG_ADDED = 1,
  TD_DRM_HOTPLUG_REMOVED = 2,
  TD_DRM_HOTPLUG_CHANGED = 3,
};

typedef struct {
  uint32_t kind; /* TD_DRM_HOTPLUG_* */
  td_drm_output_snapshot out;
} td_drm_hotplug_event;

/* Pure: fill up to `cap` entries of `out` with every drivable output (connected
 * connector + mode + CRTC, in resource order) and return the total found; the
 * total may exceed `cap`, only the first `cap` entries are stored. */
uint32_t td_drm_snapshot(const td_drm_resources *res,
                         td_drm_output_snapshot *out, uint32_t cap);

/* Pure: compare two snapshots and write up to `cap` events; returns the total
 * number of events (removals/changes in previous order, then additions). */
uint32_t td_drm_diff(const td_drm_output_snapshot *prev, uint32_t prev_count,
                     const td_drm_output_snapshot *next, uint32_t next_count,
                     td_drm_hotplug_event *events, uint32_t cap);

/* Hardware path: enumerate `fd` and snapshot its drivable outputs.  The caller
 * compares the result with its previous snapshot via td_drm_diff().
 * TD_OK / TD_ERR_INVALID / TD_ERR_IO / TD_ERR_NOMEM. */
int td_drm_poll(int fd, td_drm_output_snapshot *out, uint32_t cap,
                uint32_t *count);

void td_drm_resources_free(td_drm_resources *res);

/* Pure: choose the best mode of a connector (preferred else highest refresh
 * else first).  Returns 0 and fills *out, or a negative error. */
int td_drm_pick_mode(const td_drm_connector *conn, td_drm_mode *out);

/* Pure: pick the first connected connector that has a mode and can be driven
 * by a CRTC.  Hardware-independent; unit tested with fixtures. */
int td_drm_select_output(const td_drm_resources *res, td_drm_output *out);

/* Hardware path: open a card node read/write. */
int td_drm_open_card(const char *path);

/* Hardware path: read resources/modes via ioctls into `res` (caller frees). */
int td_drm_enumerate(int fd, td_drm_resources *res);

/* Hardware path: pick output and remember the chosen mode for modeset. */
int td_drm_choose_output(const td_drm_resources *res, td_drm_output *out,
                         td_drm_mode *mode);

#endif /* TD_DRM_H */
