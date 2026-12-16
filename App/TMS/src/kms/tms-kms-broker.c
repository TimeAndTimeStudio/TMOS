#define _GNU_SOURCE
#include "protocol.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <grp.h>
#include <inttypes.h>
#include <limits.h>
#include <linux/dma-buf.h>
#include <linux/socket.h>
#include <libdrm/drm_fourcc.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/types.h>
#include <sys/un.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#define POLKIT_ACTION "com.tmos.tms.capture-screen"
#define CARD_DIR "/dev/dri"
#define MAX_PACKET (sizeof(struct tms_kms_response) + TMS_KMS_MAX_DISPLAYS * sizeof(struct tms_kms_display) + TMS_KMS_MAX_PLANES * sizeof(struct tms_kms_plane))

struct peer { pid_t pid; uid_t uid; uint64_t start_time; };

static void response_init(struct tms_kms_response *r, uint16_t opcode) {
  memset(r, 0, sizeof(*r)); memcpy(r->magic, TMS_KMS_MAGIC, 4);
  r->version = TMS_KMS_VERSION; r->opcode = opcode;
}

static bool proc_start_time(pid_t pid, uint64_t *out) {
  char path[64], line[4096];
  snprintf(path, sizeof(path), "/proc/%ld/stat", (long)pid);
  FILE *f = fopen(path, "re"); if (!f) return false;
  bool ok = fgets(line, sizeof(line), f) != NULL; fclose(f); if (!ok) return false;
  char *p = strrchr(line, ')'); if (!p || p[1] != ' ') return false;
  p += 2;
  /* p starts at field 3 (state); starttime is field 22. */
  for (unsigned field = 3; field < 22; field++) {
    p = strchr(p, ' '); if (!p) return false;
    while (*p == ' ') p++;
  }
  errno = 0; char *end = NULL; unsigned long long value = strtoull(p, &end, 10);
  if (errno || end == p) return false;
  *out = (uint64_t)value; return true;
}

static bool process_has_wayland_socket(pid_t pid, uid_t uid) {
  char proc_path[64], environment[65537];
  snprintf(proc_path, sizeof(proc_path), "/proc/%ld/environ", (long)pid);
  int fd = open(proc_path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  ssize_t length = read(fd, environment, sizeof(environment) - 1);
  close(fd);
  if (length <= 0 || length == (ssize_t)(sizeof(environment) - 1)) return false;
  environment[length] = '\0';

  char expected_runtime[64];
  snprintf(expected_runtime, sizeof(expected_runtime), "/run/user/%lu",
           (unsigned long)uid);
  const char *runtime = NULL, *display = NULL;
  for (char *entry = environment; entry < environment + length;) {
    size_t entry_length = strnlen(entry, (size_t)(environment + length - entry));
    if (entry_length == 0) break;
    if (strncmp(entry, "XDG_RUNTIME_DIR=", 16) == 0)
      runtime = entry + 16;
    else if (strncmp(entry, "WAYLAND_DISPLAY=", 16) == 0)
      display = entry + 16;
    entry += entry_length + 1;
  }
  if (!runtime || strcmp(runtime, expected_runtime) != 0 || !display ||
      !*display || strlen(display) >= PATH_MAX) return false;

  char socket_path[PATH_MAX];
  if (display[0] == '/') {
    const size_t runtime_length = strlen(expected_runtime);
    if (strncmp(display, expected_runtime, runtime_length) != 0 ||
        display[runtime_length] != '/') return false;
    snprintf(socket_path, sizeof(socket_path), "%s", display);
  } else {
    if (strchr(display, '/') || strcmp(display, ".") == 0 ||
        strcmp(display, "..") == 0) return false;
    int written = snprintf(socket_path, sizeof(socket_path), "%s/%s",
                           expected_runtime, display);
    if (written <= 0 || (size_t)written >= sizeof(socket_path)) return false;
  }
  struct stat socket_stat;
  return lstat(socket_path, &socket_stat) == 0 &&
         S_ISSOCK(socket_stat.st_mode) && socket_stat.st_uid == uid;
}

static bool session_path_is_active_wayland(GDBusConnection *bus,
                                            const char *session_path) {
  GError *error = NULL;
  GVariant *props = g_dbus_connection_call_sync(bus, "org.freedesktop.login1",
      session_path, "org.freedesktop.DBus.Properties", "GetAll",
      g_variant_new("(s)", "org.freedesktop.login1.Session"),
      G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &error);
  if (!props) { g_clear_error(&error); return false; }
  GVariant *dict = NULL;
  g_variant_get(props, "(@a{sv})", &dict);
  GVariant *value = g_variant_lookup_value(dict, "Active", G_VARIANT_TYPE_BOOLEAN);
  bool active = value && g_variant_get_boolean(value);
  if (value) g_variant_unref(value);
  value = g_variant_lookup_value(dict, "LockedHint", G_VARIANT_TYPE_BOOLEAN);
  bool unlocked = value && !g_variant_get_boolean(value);
  if (value) g_variant_unref(value);
  value = g_variant_lookup_value(dict, "Remote", G_VARIANT_TYPE_BOOLEAN);
  bool local = value && !g_variant_get_boolean(value);
  if (value) g_variant_unref(value);
  value = g_variant_lookup_value(dict, "Type", G_VARIANT_TYPE_STRING);
  bool wayland = value && g_strcmp0(g_variant_get_string(value, NULL), "wayland") == 0;
  if (value) g_variant_unref(value);
  g_variant_unref(dict);
  g_variant_unref(props);
  return active && unlocked && local && wayland;
}

static bool find_active_wayland_session_for_uid(GDBusConnection *bus,
                                                 uid_t uid,
                                                 gchar **session_path) {
  GError *error = NULL;
  GVariant *reply = g_dbus_connection_call_sync(bus, "org.freedesktop.login1",
      "/org/freedesktop/login1", "org.freedesktop.login1.Manager",
      "ListSessions", NULL, G_VARIANT_TYPE("(a(susso))"),
      G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &error);
  if (!reply) { g_clear_error(&error); return false; }
  GVariant *sessions = NULL;
  g_variant_get(reply, "(@a(susso))", &sessions);
  GVariantIter iter;
  g_variant_iter_init(&iter, sessions);
  const char *id = NULL, *name = NULL, *seat = NULL, *path = NULL;
  guint32 session_uid = 0;
  gchar *candidate = NULL;
  bool ambiguous = false;
  while (g_variant_iter_loop(&iter, "(&su&s&s&o)", &id, &session_uid,
                             &name, &seat, &path)) {
    (void)id; (void)name; (void)seat;
    if (session_uid != (guint32)uid ||
        !session_path_is_active_wayland(bus, path)) continue;
    if (candidate) { ambiguous = true; break; }
    candidate = g_strdup(path);
  }
  g_variant_unref(sessions);
  g_variant_unref(reply);
  if (ambiguous || !candidate) { g_free(candidate); return false; }
  *session_path = candidate;
  return true;
}

static bool get_active_wayland_session(pid_t pid, uid_t uid,
                                       const char *known_session_path,
                                       gchar **resolved_session_path) {
  GError *error = NULL;
  GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &error);
  if (!bus) { g_clear_error(&error); return false; }
  gchar *session_path = NULL;
  if (known_session_path) {
    session_path = g_strdup(known_session_path);
  } else {
    GVariant *reply = g_dbus_connection_call_sync(bus, "org.freedesktop.login1",
        "/org/freedesktop/login1", "org.freedesktop.login1.Manager", "GetSessionByPID",
        g_variant_new("(u)", (guint32)pid), G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE,
        3000, NULL, &error);
    if (reply) {
      const char *object_path = NULL; g_variant_get(reply, "(&o)", &object_path);
      session_path = g_strdup(object_path); g_variant_unref(reply);
    }
    g_clear_error(&error);
  }
  bool allowed = session_path && session_path_is_active_wayland(bus, session_path);
  /* Desktop applications and terminal sessions can run under the per-user
     systemd manager. GetSessionByPID then returns a manager session (or no
     session), not the user's active graphical session. Resolve that case to
     the unique active, unlocked, local Wayland session for the same UID. */
  if (!allowed && !known_session_path) {
    const bool wayland_environment = process_has_wayland_socket(pid, uid);
    g_clear_pointer(&session_path, g_free);
    allowed = find_active_wayland_session_for_uid(bus, uid, &session_path);
    if (!allowed)
      syslog(LOG_NOTICE,
             "Rejected KMS peer pid=%ld uid=%lu: no unique active Wayland session (caller_socket_env=%s)",
             (long)pid, (unsigned long)uid,
             wayland_environment ? "valid" : "invalid");
  }
  /* The active session is revalidated on every broker request; UID and start
     time are checked independently to reject stale/reused process IDs. */
  struct stat st; char proc[64]; snprintf(proc, sizeof(proc), "/proc/%ld", (long)pid);
  bool same_uid = stat(proc, &st) == 0 && st.st_uid == uid;
  allowed = allowed && same_uid;
  if (allowed && resolved_session_path)
    *resolved_session_path = g_strdup(session_path);
  g_free(session_path); g_object_unref(bus);
  return allowed;
}

static bool authorize_peer(const struct peer *peer) {
  uint64_t start = 0;
  if (peer->uid == 0 || !proc_start_time(peer->pid, &start) || start != peer->start_time) return false;
  GError *error = NULL;
  GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &error);
  if (!bus) { g_clear_error(&error); return false; }
  GVariantBuilder subject, details;
  g_variant_builder_init(&subject, G_VARIANT_TYPE("a{sv}"));
  /* Polkit's unix-process subject schema requires unsigned 32-bit pid/uid;
     signed values are rejected even when their numeric value is positive. */
  g_variant_builder_add(&subject, "{sv}", "pid", g_variant_new_uint32((guint32)peer->pid));
  g_variant_builder_add(&subject, "{sv}", "uid", g_variant_new_uint32((guint32)peer->uid));
  g_variant_builder_add(&subject, "{sv}", "start-time", g_variant_new_uint64(peer->start_time));
  g_variant_builder_init(&details, G_VARIANT_TYPE("a{ss}"));
  GVariant *reply = g_dbus_connection_call_sync(bus, "org.freedesktop.PolicyKit1",
      "/org/freedesktop/PolicyKit1/Authority", "org.freedesktop.PolicyKit1.Authority", "CheckAuthorization",
      g_variant_new("((s@a{sv})s@a{ss}us)", "unix-process", g_variant_builder_end(&subject),
          POLKIT_ACTION, g_variant_builder_end(&details), 1u, ""),
      G_VARIANT_TYPE("((bba{ss}))"), G_DBUS_CALL_FLAGS_NONE, 30000, NULL, &error);
  bool authorized = false;
  if (reply) {
    gboolean allowed = FALSE, challenge = FALSE;
    GVariant *result = NULL, *challenge_details = NULL;
    g_variant_get(reply, "(@(bba{ss}))", &result);
    g_variant_get(result, "(bb@a{ss})", &allowed, &challenge, &challenge_details);
    authorized = allowed;
    g_variant_unref(challenge_details);
    g_variant_unref(result);
    g_variant_unref(reply);
  }
  if (error)
    syslog(LOG_WARNING, "Polkit authorization check failed for pid=%ld uid=%lu: %s",
           (long)peer->pid, (unsigned long)peer->uid, error->message);
  g_clear_error(&error); g_object_unref(bus);
  return authorized;
}

static uint32_t refresh_millihz(const drmModeModeInfo *mode) {
  if (!mode || !mode->htotal || !mode->vtotal) return 0;
  uint64_t rate = (uint64_t)mode->clock * 1000000u / ((uint64_t)mode->htotal * mode->vtotal);
  if (mode->flags & DRM_MODE_FLAG_INTERLACE) rate *= 2;
  if (mode->flags & DRM_MODE_FLAG_DBLSCAN) rate /= 2;
  if (mode->vscan > 1) rate /= mode->vscan;
  return rate > UINT32_MAX ? UINT32_MAX : (uint32_t)rate;
}

static bool is_supported_card(const char *node) {
  char name[32], path[256], value[64];
  const char *base = strrchr(node, '/'); if (!base) return false;
  snprintf(name, sizeof(name), "%s", base + 1);
  snprintf(path, sizeof(path), "/sys/class/drm/%s/device/vendor", name);
  FILE *f = fopen(path, "re"); if (!f) return false;
  bool ok = fgets(value, sizeof(value), f) != NULL; fclose(f);
  return ok && (strncmp(value, "0x1002", 6) == 0 ||
                strncmp(value, "0x8086", 6) == 0);
}

struct opened_display { int fd; uint32_t card_minor; drmModeRes *res; drmModeConnector *conn; drmModeCrtc *crtc; int crtc_index; };

static void close_display(struct opened_display *d) {
  if (d->crtc) drmModeFreeCrtc(d->crtc);
  if (d->conn) drmModeFreeConnector(d->conn);
  if (d->res) drmModeFreeResources(d->res);
  if (d->fd >= 0) close(d->fd);
  memset(d, 0, sizeof(*d)); d->fd = -1;
}

static bool open_display(uint64_t id, struct opened_display *out) {
  memset(out, 0, sizeof(*out)); out->fd = -1;
  uint32_t want_minor = (uint32_t)(id >> 32), want_connector = (uint32_t)id;
  DIR *dir = opendir(CARD_DIR); if (!dir) return false;
  struct dirent *entry; bool found = false;
  while (!found && (entry = readdir(dir))) {
    unsigned card_num; char tail;
    if (sscanf(entry->d_name, "card%u%c", &card_num, &tail) != 1) continue;
    char node[64]; snprintf(node, sizeof(node), CARD_DIR "/card%u", card_num);
    if (!is_supported_card(node)) continue;
    int fd = open(node, O_RDWR | O_CLOEXEC | O_NOCTTY); if (fd < 0) continue;
    struct stat st; if (fstat(fd, &st) != 0 || (uint32_t)minor(st.st_rdev) != want_minor) { close(fd); continue; }
    drmModeRes *res = drmModeGetResources(fd); if (!res) { close(fd); continue; }
    for (int ci = 0; ci < res->count_connectors && !found; ci++) {
      drmModeConnector *conn = drmModeGetConnector(fd, res->connectors[ci]);
      if (!conn) continue;
      if (conn->connector_id != want_connector || conn->connection != DRM_MODE_CONNECTED) { drmModeFreeConnector(conn); continue; }
      uint32_t crtc_id = 0;
      for (int ei = 0; ei < conn->count_encoders && !crtc_id; ei++) {
        drmModeEncoder *enc = drmModeGetEncoder(fd, conn->encoders[ei]);
        if (enc) { crtc_id = enc->crtc_id; drmModeFreeEncoder(enc); }
      }
      int crtc_index = -1;
      for (int ri = 0; ri < res->count_crtcs; ri++) if ((uint32_t)res->crtcs[ri] == crtc_id) crtc_index = ri;
      drmModeCrtc *crtc = crtc_id ? drmModeGetCrtc(fd, crtc_id) : NULL;
      if (!crtc || !crtc->mode_valid || !crtc->buffer_id || crtc_index < 0) {
        if (crtc) drmModeFreeCrtc(crtc);
        drmModeFreeConnector(conn);
        continue;
      }
      out->fd = fd; out->card_minor = want_minor; out->res = res; out->conn = conn; out->crtc = crtc; out->crtc_index = crtc_index; found = true;
    }
    if (!found) { drmModeFreeResources(res); close(fd); }
  }
  closedir(dir); return found;
}

static drmModePropertyRes *find_property(int fd, uint32_t object_id, uint32_t object_type, const char *name, uint64_t *value) {
  drmModeObjectProperties *props = drmModeObjectGetProperties(fd, object_id, object_type);
  if (!props) return NULL;
  drmModePropertyRes *result = NULL;
  for (uint32_t i = 0; i < props->count_props; i++) {
    drmModePropertyRes *p = drmModeGetProperty(fd, props->props[i]);
    if (p && strcmp(p->name, name) == 0) { *value = props->prop_values[i]; result = p; break; }
    if (p) drmModeFreeProperty(p);
  }
  drmModeFreeObjectProperties(props); return result;
}

static void property_value(int fd, uint32_t object_id, uint32_t object_type, const char *name, uint64_t *value, uint64_t fallback) {
  *value = fallback; drmModePropertyRes *p = find_property(fd, object_id, object_type, name, value); if (p) drmModeFreeProperty(p);
}

static uint32_t format_plane_count(uint32_t format) {
  switch (format) {
    case DRM_FORMAT_NV12: case DRM_FORMAT_NV21: case DRM_FORMAT_NV16:
    case DRM_FORMAT_NV61: case DRM_FORMAT_NV24: case DRM_FORMAT_NV42:
    case DRM_FORMAT_P010: case DRM_FORMAT_P012: case DRM_FORMAT_P016:
      return 2;
    case DRM_FORMAT_YUV420: case DRM_FORMAT_YVU420: case DRM_FORMAT_YUV422:
    case DRM_FORMAT_YVU422: case DRM_FORMAT_YUV444: case DRM_FORMAT_YVU444:
      return 3;
    default:
      /* The common packed RGB, packed YUV, and 10-bit RGB formats have one
         memory plane. Unknown formats are rejected instead of mis-imported. */
      switch (format) {
        case DRM_FORMAT_XRGB8888: case DRM_FORMAT_ARGB8888: case DRM_FORMAT_XBGR8888: case DRM_FORMAT_ABGR8888:
        case DRM_FORMAT_RGB888: case DRM_FORMAT_BGR888: case DRM_FORMAT_RGB565: case DRM_FORMAT_BGR565:
        case DRM_FORMAT_XRGB2101010: case DRM_FORMAT_ARGB2101010: case DRM_FORMAT_XBGR2101010: case DRM_FORMAT_ABGR2101010:
        case DRM_FORMAT_YUYV: case DRM_FORMAT_YVYU: case DRM_FORMAT_UYVY: case DRM_FORMAT_VYUY:
          return 1;
        default: return 0;
      }
  }
}

static int wait_vblank(struct opened_display *d, uint64_t *sequence,
                       uint64_t *monotonic_ns) {
  drmVBlank request; memset(&request, 0, sizeof(request));
  request.request.type = DRM_VBLANK_RELATIVE | ((unsigned)d->crtc_index << DRM_VBLANK_HIGH_CRTC_SHIFT);
  request.request.sequence = 1;
  if (drmWaitVBlank(d->fd, &request) != 0) return -1;
  if (drmCrtcGetSequence(d->fd, d->crtc->crtc_id, sequence,
                         monotonic_ns) != 0) return -1;
  return 0;
}

static int export_plane(struct opened_display *d, const drmModePlane *plane,
                        struct tms_kms_plane *out, int *fds,
                        uint32_t *fd_count) {
  uint32_t plane_id = plane->plane_id;
  uint64_t type = UINT64_MAX;
  property_value(d->fd, plane_id, DRM_MODE_OBJECT_PLANE, "type", &type, UINT64_MAX);
  /* GETPLANE reports the live atomic plane state on this AMD driver. The
     CRTC_ID/FB_ID object properties are present but read as zero, so use the
     ioctl's current crtc_id/fb_id fields as the active-state source. */
  uint32_t crtc_id = plane->crtc_id, fb_id = plane->fb_id;
  if (crtc_id != d->crtc->crtc_id || !fb_id || type == UINT64_MAX) return 0;
  drmModeFB2 *fb = drmModeGetFB2(d->fd, (uint32_t)fb_id); if (!fb) return -1;
  const uint32_t minimum_planes = format_plane_count(fb->pixel_format);
  uint32_t num_planes = 0;
  if (!fb->width || !fb->height || !minimum_planes || minimum_planes > 4) {
    drmModeFreeFB2(fb); return -1;
  }
  /* Modifiers may add auxiliary memory planes beyond the FourCC's pixel
     planes (for example AMD DCC_RETILE). GETFB2 returns their handles,
     pitches and offsets when the driver exposes them; preserve the full
     layout for PRIME/EGL import instead of truncating it to the base format. */
  for (uint32_t i = 0; i < 4; i++) {
    if (fb->handles[i]) {
      if (i != num_planes) { drmModeFreeFB2(fb); return -1; }
      num_planes++;
    } else if (fb->pitches[i] || fb->offsets[i]) {
      drmModeFreeFB2(fb); return -1;
    }
  }
  if (num_planes < minimum_planes || num_planes > 4) {
    drmModeFreeFB2(fb); return -1;
  }
  memset(out, 0, sizeof(*out)); out->plane_id = plane_id; out->plane_type = (uint32_t)type;
  out->format = fb->pixel_format; out->width = fb->width; out->height = fb->height;
  out->modifier_hi = (uint32_t)(fb->modifier >> 32); out->modifier_lo = (uint32_t)fb->modifier;
  out->fd_count = num_planes;
  uint64_t v = 0;
  property_value(d->fd, plane_id, DRM_MODE_OBJECT_PLANE, "SRC_X", &v, 0); out->src_x = (uint32_t)v;
  property_value(d->fd, plane_id, DRM_MODE_OBJECT_PLANE, "SRC_Y", &v, 0); out->src_y = (uint32_t)v;
  property_value(d->fd, plane_id, DRM_MODE_OBJECT_PLANE, "SRC_W", &v, (uint64_t)fb->width << 16); out->src_w = (uint32_t)v;
  property_value(d->fd, plane_id, DRM_MODE_OBJECT_PLANE, "SRC_H", &v, (uint64_t)fb->height << 16); out->src_h = (uint32_t)v;
  property_value(d->fd, plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_X", &v, 0); out->dst_x = (int32_t)v;
  property_value(d->fd, plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_Y", &v, 0); out->dst_y = (int32_t)v;
  property_value(d->fd, plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_W", &v, fb->width); out->dst_w = (uint32_t)v;
  property_value(d->fd, plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_H", &v, fb->height); out->dst_h = (uint32_t)v;
  property_value(d->fd, plane_id, DRM_MODE_OBJECT_PLANE, "rotation", &v, 1); out->rotation = (uint32_t)v;
  property_value(d->fd, plane_id, DRM_MODE_OBJECT_PLANE, "COLOR_ENCODING", &v, 0); out->color_encoding = (uint32_t)v;
  property_value(d->fd, plane_id, DRM_MODE_OBJECT_PLANE, "COLOR_RANGE", &v, 0); out->color_range = (uint32_t)v;
  uint64_t alpha = 0; drmModePropertyRes *alpha_prop = find_property(d->fd, plane_id, DRM_MODE_OBJECT_PLANE, "alpha", &alpha);
  if (alpha_prop) { out->alpha = alpha; out->alpha_max = alpha_prop->count_values >= 2 ? alpha_prop->values[1] : 1; drmModeFreeProperty(alpha_prop); } else { out->alpha = out->alpha_max = 1; }
  uint64_t default_zpos = type == DRM_PLANE_TYPE_PRIMARY ? 0u : type == DRM_PLANE_TYPE_OVERLAY ? 1u : 2u;
  property_value(d->fd, plane_id, DRM_MODE_OBJECT_PLANE, "zpos", &v, default_zpos); out->zpos = (int64_t)v;
  for (uint32_t i = 0; i < num_planes; i++) {
    /* TMS only samples the active scanout. Do not hand the media process a
       writable DMA-BUF when read-only access is sufficient for EGL import. */
    if (!fb->handles[i] || drmPrimeHandleToFD(d->fd, fb->handles[i], DRM_CLOEXEC, &fds[*fd_count]) != 0) {
      drmModeFreeFB2(fb); return -1;
    }
    out->pitches[i] = fb->pitches[i]; out->offsets[i] = fb->offsets[i];
    (*fd_count)++;
  }
  drmModeFreeFB2(fb); return 1;
}

/* Keep every plane property value from the start of a capture sample. FB_ID
   alone is insufficient: crop, position, rotation, alpha, z-order and color
   properties can change while the framebuffer object remains the same. */
struct plane_snapshot {
  uint32_t id;
  uint32_t crtc_id;
  uint32_t fb_id;
  uint32_t property_count;
  uint32_t *property_ids;
  uint64_t *property_values;
};

static void free_plane_snapshot(struct plane_snapshot *snapshot) {
  free(snapshot->property_ids);
  free(snapshot->property_values);
  memset(snapshot, 0, sizeof(*snapshot));
}

static bool read_plane_snapshot(int fd, uint32_t plane_id,
                                struct plane_snapshot *snapshot) {
  memset(snapshot, 0, sizeof(*snapshot));
  drmModePlane *plane = drmModeGetPlane(fd, plane_id);
  if (!plane) return false;
  snapshot->id = plane->plane_id;
  snapshot->crtc_id = plane->crtc_id;
  snapshot->fb_id = plane->fb_id;
  drmModeFreePlane(plane);

  drmModeObjectProperties *properties =
      drmModeObjectGetProperties(fd, plane_id, DRM_MODE_OBJECT_PLANE);
  if (!properties) return false;
  snapshot->property_count = properties->count_props;
  if (snapshot->property_count) {
    snapshot->property_ids = calloc(snapshot->property_count,
                                    sizeof(*snapshot->property_ids));
    snapshot->property_values = calloc(snapshot->property_count,
                                       sizeof(*snapshot->property_values));
    if (!snapshot->property_ids || !snapshot->property_values) {
      drmModeFreeObjectProperties(properties);
      free_plane_snapshot(snapshot);
      return false;
    }
    memcpy(snapshot->property_ids, properties->props,
           snapshot->property_count * sizeof(*snapshot->property_ids));
    memcpy(snapshot->property_values, properties->prop_values,
           snapshot->property_count * sizeof(*snapshot->property_values));
  }
  drmModeFreeObjectProperties(properties);
  return true;
}

static bool plane_property_is_stable(const char *name) {
  /* These are the properties that actually define the captured image. Do not
     include fences, damage blobs, or other per-frame scratch properties: the
     compositor updates them between the two reads even when the scanout is
     unchanged, which used to reject valid samples. */
  static const char *const stable[] = {
      "CRTC_ID",
      "SRC_X", "SRC_Y", "SRC_W", "SRC_H",
      "CRTC_X", "CRTC_Y", "CRTC_W", "CRTC_H",
      "rotation", "alpha", "zpos",
      "COLOR_ENCODING", "COLOR_RANGE", "type",
  };
  for (size_t i = 0; i < sizeof(stable) / sizeof(stable[0]); i++) {
    if (strcmp(name, stable[i]) == 0)
      return true;
  }
  return false;
}

static bool plane_snapshot_unchanged(int fd,
                                     const struct plane_snapshot *before) {
  struct plane_snapshot after;
  if (!read_plane_snapshot(fd, before->id, &after)) return false;
  /* Page flips replace the framebuffer every frame; the still-open DMA-BUF
     keeps the sampled framebuffer alive, so FB_ID is not a consistency
     requirement. Keep the plane attached to the same CRTC and compare only
     image-defining properties. */
  bool unchanged = before->crtc_id == after.crtc_id;
  for (uint32_t i = 0; unchanged && i < before->property_count; ++i) {
    drmModePropertyRes *property =
        drmModeGetProperty(fd, before->property_ids[i]);
    if (!property)
      continue;
    bool stable = plane_property_is_stable(property->name);
    drmModeFreeProperty(property);
    if (!stable)
      continue;
    bool found = false;
    for (uint32_t j = 0; j < after.property_count; ++j) {
      if (after.property_ids[j] != before->property_ids[i])
        continue;
      found = true;
      if (after.property_values[j] != before->property_values[i])
        unchanged = false;
      break;
    }
    if (!found)
      unchanged = false;
  }
  free_plane_snapshot(&after);
  return unchanged;
}

static void free_plane_snapshots(struct plane_snapshot *snapshots,
                                 uint32_t count) {
  if (!snapshots) return;
  for (uint32_t i = 0; i < count; ++i) free_plane_snapshot(&snapshots[i]);
  free(snapshots);
}

static int list_displays(struct tms_kms_display *items, uint32_t *count) {
  *count = 0; DIR *dir = opendir(CARD_DIR); if (!dir) return -1;
  unsigned supported_cards = 0, opened_cards = 0, readable_cards = 0;
  unsigned connected_connectors = 0, active_crtcs = 0;
  struct dirent *entry;
  while ((entry = readdir(dir)) && *count < TMS_KMS_MAX_DISPLAYS) {
    unsigned card_num; char tail;
    if (sscanf(entry->d_name, "card%u%c", &card_num, &tail) != 1) continue;
    char node[64]; snprintf(node, sizeof(node), CARD_DIR "/card%u", card_num);
    if (!is_supported_card(node)) continue;
    supported_cards++;
    int fd = open(node, O_RDWR | O_CLOEXEC | O_NOCTTY); if (fd < 0) continue;
    opened_cards++;
    struct stat st; drmModeRes *res = drmModeGetResources(fd);
    if (!res || fstat(fd, &st) != 0) { if (res) drmModeFreeResources(res); close(fd); continue; }
    readable_cards++;
    uint32_t card_minor = (uint32_t)minor(st.st_rdev);
    for (int ci = 0; ci < res->count_connectors && *count < TMS_KMS_MAX_DISPLAYS; ci++) {
      drmModeConnector *conn = drmModeGetConnector(fd, res->connectors[ci]); if (!conn) continue;
      if (conn->connection != DRM_MODE_CONNECTED || conn->count_modes < 1) { drmModeFreeConnector(conn); continue; }
      connected_connectors++;
      uint32_t crtc_id = 0;
      for (int ei = 0; ei < conn->count_encoders && !crtc_id; ei++) {
        drmModeEncoder *enc = drmModeGetEncoder(fd, conn->encoders[ei]); if (enc) { crtc_id = enc->crtc_id; drmModeFreeEncoder(enc); }
      }
      drmModeCrtc *crtc = crtc_id ? drmModeGetCrtc(fd, crtc_id) : NULL;
      if (!crtc || !crtc->mode_valid || !crtc->buffer_id) { if (crtc) drmModeFreeCrtc(crtc); drmModeFreeConnector(conn); continue; }
      active_crtcs++;
      struct tms_kms_display *item = &items[(*count)++]; memset(item, 0, sizeof(*item));
      item->id = ((uint64_t)card_minor << 32) | conn->connector_id; item->connector_id = conn->connector_id;
      item->width = crtc->mode.hdisplay; item->height = crtc->mode.vdisplay; item->refresh_millihz = refresh_millihz(&crtc->mode);
      snprintf(item->connector, sizeof(item->connector), "%s-%u", drmModeGetConnectorTypeName(conn->connector_type), conn->connector_type_id);
      drmModeFreeCrtc(crtc); drmModeFreeConnector(conn);
    }
    drmModeFreeResources(res); close(fd);
  }
  closedir(dir);
  if (*count == 0)
    syslog(LOG_WARNING,
           "DRM display enumeration returned empty: AMD/Intel cards=%u opened=%u resources=%u connected=%u active CRTCs=%u",
           supported_cards, opened_cards, readable_cards, connected_connectors,
           active_crtcs);
  return 0;
}

static int capture_display(uint64_t id, struct tms_kms_response *r, struct tms_kms_plane *planes, int *fds) {
  struct opened_display d;
  if (!open_display(id, &d)) { r->status = TMS_KMS_NO_DISPLAY; snprintf(r->message, sizeof(r->message), "Selected AMD/Intel display is not active"); return -1; }
  uint64_t sequence = 0, monotonic_ns = 0;
  if (wait_vblank(&d, &sequence, &monotonic_ns) != 0) { r->status = TMS_KMS_UNSUPPORTED; snprintf(r->message, sizeof(r->message), "KMS vblank sequence is unavailable"); close_display(&d); return -1; }
  r->width = d.crtc->mode.hdisplay; r->height = d.crtc->mode.vdisplay; r->refresh_millihz = refresh_millihz(&d.crtc->mode);
  r->crtc_id = d.crtc->crtc_id; r->crtc_sequence = sequence;
  r->monotonic_ns = monotonic_ns;
  /* DRM defaults legacy clients to overlay-only plane enumeration. Enable
     universal planes on this file descriptor so primary and cursor planes
     are visible to GETPLANERESOURCES and carry their `type` properties. */
  if (drmSetClientCap(d.fd, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1) != 0) {
    r->status = TMS_KMS_UNSUPPORTED;
    snprintf(r->message, sizeof(r->message),
             "Cannot enable universal DRM planes: %s", strerror(errno));
    close_display(&d);
    return -1;
  }
  drmModePlaneRes *pres = drmModeGetPlaneResources(d.fd);
  if (!pres) { r->status = TMS_KMS_IO_ERROR; snprintf(r->message, sizeof(r->message), "Cannot read active KMS planes"); close_display(&d); return -1; }
  struct plane_snapshot *before = calloc(
      pres->count_planes ? pres->count_planes : 1, sizeof(*before));
  if (!before) { drmModeFreePlaneResources(pres); close_display(&d); r->status = TMS_KMS_IO_ERROR; snprintf(r->message, sizeof(r->message), "Cannot allocate KMS plane snapshot"); return -1; }
  uint32_t snapshots_read = 0;
  for (uint32_t i = 0; i < pres->count_planes; i++) {
    /* Only active, CRTC-compatible scanout planes matter for the DMA-BUF
       consistency check. Cursor planes move independently and inactive planes
       can be recycled by the compositor while descriptors are exported; either
       one used to abort an otherwise valid capture sample. */
    drmModePlane *plane = drmModeGetPlane(d.fd, pres->planes[i]);
    if (!plane)
      continue;
    bool compatible = (plane->possible_crtcs & (1u << d.crtc_index)) != 0;
    bool active = plane->crtc_id == d.crtc->crtc_id && plane->fb_id != 0;
    uint64_t plane_type = UINT64_MAX;
    property_value(d.fd, plane->plane_id, DRM_MODE_OBJECT_PLANE, "type",
                   &plane_type, UINT64_MAX);
    bool cursor = plane_type == DRM_PLANE_TYPE_CURSOR;
    drmModeFreePlane(plane);
    if (!compatible || !active || cursor)
      continue;
    if (!read_plane_snapshot(d.fd, pres->planes[i], &before[snapshots_read]))
      continue;
    snapshots_read++;
  }
  int result = 0; uint32_t fdc = 0; bool primary = false;
  unsigned compatible_planes = 0, active_planes = 0;
  char plane_summary[640] = {0};
  size_t summary_length = 0;
  for (uint32_t i = 0; i < pres->count_planes; i++) {
    drmModePlane *plane = drmModeGetPlane(d.fd, pres->planes[i]); if (!plane) continue;
    if (!(plane->possible_crtcs & (1u << d.crtc_index))) { drmModeFreePlane(plane); continue; }
    compatible_planes++;
    uint64_t prop_crtc = 0, prop_fb = 0, prop_type = UINT64_MAX;
    property_value(d.fd, plane->plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_ID", &prop_crtc, 0);
    property_value(d.fd, plane->plane_id, DRM_MODE_OBJECT_PLANE, "FB_ID", &prop_fb, 0);
    property_value(d.fd, plane->plane_id, DRM_MODE_OBJECT_PLANE, "type", &prop_type, UINT64_MAX);
    if (plane->crtc_id == d.crtc->crtc_id && plane->fb_id) active_planes++;
    if (summary_length < sizeof(plane_summary) - 1) {
      int written = snprintf(plane_summary + summary_length,
          sizeof(plane_summary) - summary_length,
          "%s%u{mask=%x,state=%u/%u,props=%llu/%llu,type=%llu}",
          summary_length ? " " : "", plane->plane_id,
          plane->possible_crtcs, plane->crtc_id, plane->fb_id,
          (unsigned long long)prop_crtc, (unsigned long long)prop_fb,
          (unsigned long long)prop_type);
      if (written > 0) summary_length += (size_t)written < sizeof(plane_summary) - summary_length
          ? (size_t)written : sizeof(plane_summary) - summary_length - 1;
    }
    /* Cursor planes move independently of the scanout. TMS samples the screen
       content, not the pointer, so never export them here either. */
    if (prop_type == DRM_PLANE_TYPE_CURSOR) { drmModeFreePlane(plane); continue; }
    if (r->plane_count >= TMS_KMS_MAX_PLANES) { drmModeFreePlane(plane); result = -1; break; }
    struct tms_kms_plane *meta = &planes[r->plane_count];
    int exported = export_plane(&d, plane, meta, fds, &fdc);
    if (exported > 0) { if (meta->plane_type == DRM_PLANE_TYPE_PRIMARY) primary = true; r->plane_count++; }
    else if (exported < 0) { result = -1; drmModeFreePlane(plane); break; }
    drmModeFreePlane(plane);
  }
  /* A DMA-BUF export refers to mutable scanout memory. Refuse this sample if
     the plane set changed while the descriptors were being exported. */
  if (!result) {
    for (uint32_t i = 0; i < snapshots_read; i++) {
      if (!plane_snapshot_unchanged(d.fd, &before[i])) {
        result = -1;
        break;
      }
    }
  }
  uint32_t selected_connector = d.conn->connector_id;
  uint32_t selected_crtc = d.crtc->crtc_id;
  uint32_t crtc_framebuffer = d.crtc->buffer_id;
  uint32_t plane_resource_count = pres->count_planes;
  free_plane_snapshots(before, snapshots_read);
  drmModeFreePlaneResources(pres); close_display(&d);
  if (result || !primary || !r->plane_count) {
    syslog(LOG_WARNING,
           "KMS capture plane selection failed: connector=%u crtc=%u crtc_fb=%u planes=%u compatible=%u active=%u exported=%u primary=%u details=[%s]",
           selected_connector, selected_crtc, crtc_framebuffer,
           plane_resource_count, compatible_planes, active_planes,
           r->plane_count, primary ? 1u : 0u, plane_summary);
    for (uint32_t i = 0; i < fdc; i++) close(fds[i]);
    r->plane_count = 0; r->fd_count = 0; r->status = TMS_KMS_UNSUPPORTED;
    snprintf(r->message, sizeof(r->message), result ? "Plane metadata or DMA-BUF export failed" : "Active primary plane was not found"); return -1;
  }
  r->fd_count = fdc; return 0;
}

static int send_packet(int sock, const struct tms_kms_response *r, const void *extra, size_t extra_size, int *fds, uint32_t fd_count) {
  struct iovec iov[2] = {{ .iov_base = (void *)r, .iov_len = sizeof(*r) }, { .iov_base = (void *)extra, .iov_len = extra_size }};
  struct msghdr msg; memset(&msg, 0, sizeof(msg)); msg.msg_iov = iov; msg.msg_iovlen = extra_size ? 2 : 1;
  char control[CMSG_SPACE(sizeof(int) * TMS_KMS_MAX_FDS)];
  if (fd_count) {
    msg.msg_control = control; msg.msg_controllen = CMSG_SPACE(sizeof(int) * fd_count);
    struct cmsghdr *c = CMSG_FIRSTHDR(&msg); c->cmsg_level = SOL_SOCKET; c->cmsg_type = SCM_RIGHTS; c->cmsg_len = CMSG_LEN(sizeof(int) * fd_count);
    memcpy(CMSG_DATA(c), fds, sizeof(int) * fd_count);
  }
  ssize_t n = sendmsg(sock, &msg, MSG_NOSIGNAL); return n == (ssize_t)(sizeof(*r) + extra_size) ? 0 : -1;
}

static int notify_systemd_ready(void) {
  const char *notify_socket = getenv("NOTIFY_SOCKET");
  if (!notify_socket || !*notify_socket) return 0;

  struct sockaddr_un address;
  memset(&address, 0, sizeof(address));
  address.sun_family = AF_UNIX;
  bool abstract = notify_socket[0] == '@';
  const char *path = abstract ? notify_socket + 1 : notify_socket;
  size_t stored_length = strlen(path);
  if (stored_length == 0 || stored_length >= sizeof(address.sun_path)) {
    errno = ENAMETOOLONG;
    return -1;
  }
  if (abstract) {
    address.sun_path[0] = '\0';
    memcpy(address.sun_path + 1, path, stored_length);
  } else {
    memcpy(address.sun_path, path, stored_length + 1);
  }
  socklen_t address_length = (socklen_t)(offsetof(struct sockaddr_un, sun_path) +
      (abstract ? stored_length + 1 : stored_length + 1));
  int socket_fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (socket_fd < 0) return -1;
  static const char message[] = "READY=1\nSTATUS=KMS broker socket ready";
  ssize_t sent = sendto(socket_fd, message, sizeof(message) - 1, MSG_NOSIGNAL,
                        (struct sockaddr *)&address, address_length);
  int saved_errno = errno;
  close(socket_fd);
  if (sent != (ssize_t)(sizeof(message) - 1)) {
    errno = sent < 0 ? saved_errno : EIO;
    return -1;
  }
  return 0;
}

/* Compile-time fixture seams; production always uses the real session,
 * Polkit and DRM checks. There are no environment/runtime bypasses. */
#ifndef TMS_KMS_TEST_SESSION_CHECK
#define TMS_KMS_TEST_SESSION_CHECK get_active_wayland_session
#define TMS_KMS_TEST_AUTHORIZE authorize_peer
#define TMS_KMS_TEST_CAPTURE capture_display
#endif
static void *serve_client(void *arg) {
  int sock = *(int *)arg; free(arg);
  struct ucred cred; socklen_t len = sizeof(cred);
  if (getsockopt(sock, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0) { close(sock); return NULL; }
  struct peer peer = { .pid = cred.pid, .uid = cred.uid };
  gchar *session_path = NULL;
  (void)proc_start_time(peer.pid, &peer.start_time);
  bool capture_authorized = false;
  bool active_session = false;
  for (;;) {
    struct tms_kms_request req; ssize_t n = recv(sock, &req, sizeof(req), 0);
    if (n <= 0) break;
    struct tms_kms_response r; response_init(&r, req.opcode);
    if (n != sizeof(req) || memcmp(req.magic, TMS_KMS_MAGIC, 4) || req.version != TMS_KMS_VERSION) {
      r.status = TMS_KMS_BAD_REQUEST; snprintf(r.message, sizeof(r.message), "Invalid KMS broker request"); send_packet(sock, &r, NULL, 0, NULL, 0); continue;
    }
    uint64_t now_start = 0;
    struct timespec now_ts; clock_gettime(CLOCK_MONOTONIC, &now_ts);
    uint64_t now_ns = (uint64_t)now_ts.tv_sec * 1000000000u + now_ts.tv_nsec;
    if (!proc_start_time(peer.pid, &now_start) || now_start != peer.start_time) {
      r.status = TMS_KMS_DENIED;
      snprintf(r.message, sizeof(r.message), "KMS peer process identity changed");
      send_packet(sock, &r, NULL, 0, NULL, 0);
      break;
    }
    active_session = TMS_KMS_TEST_SESSION_CHECK(peer.pid, peer.uid,
                                                   session_path,
                                                   session_path ? NULL : &session_path);
    if (!active_session) {
      r.status = TMS_KMS_SESSION_INACTIVE;
      r.monotonic_ns = now_ns;
      snprintf(r.message, sizeof(r.message),
               "Caller is not in the active, unlocked local Wayland session");
      if (send_packet(sock, &r, NULL, 0, NULL, 0) != 0) break;
      /* Do not resolve a different session on resume: session_path stays
       * pinned once validated. No plane export takes place while inactive. */
      continue;
    }
    if (req.opcode == TMS_KMS_LIST) {
      struct tms_kms_display displays[TMS_KMS_MAX_DISPLAYS];
      if (list_displays(displays, &r.count) != 0) { r.status = TMS_KMS_IO_ERROR; snprintf(r.message, sizeof(r.message), "Cannot enumerate DRM devices"); send_packet(sock, &r, NULL, 0, NULL, 0); }
      else send_packet(sock, &r, displays, r.count * sizeof(displays[0]), NULL, 0);
    } else if (req.opcode == TMS_KMS_CAPTURE) {
      if (!capture_authorized) {
        if (!TMS_KMS_TEST_AUTHORIZE(&peer)) {
          r.status = TMS_KMS_DENIED;
          snprintf(r.message, sizeof(r.message), "Polkit authorization is required to capture the display");
          send_packet(sock, &r, NULL, 0, NULL, 0);
          continue;
        }
        capture_authorized = true;
      }
      struct tms_kms_plane planes[TMS_KMS_MAX_PLANES]; int fds[TMS_KMS_MAX_FDS];
      if (TMS_KMS_TEST_CAPTURE(req.display_id, &r, planes, fds) == 0) {
        /* Revalidate after Polkit/vblank/DRM work: the desktop may have
         * locked while those operations were blocked. Never send that frame. */
        const uint32_t exported = r.fd_count;
        if (!proc_start_time(peer.pid, &now_start) || now_start != peer.start_time ||
            !TMS_KMS_TEST_SESSION_CHECK(peer.pid, peer.uid, session_path, NULL)) {
          response_init(&r, req.opcode);
          r.status = TMS_KMS_SESSION_INACTIVE;
          clock_gettime(CLOCK_MONOTONIC, &now_ts);
          r.monotonic_ns = (uint64_t)now_ts.tv_sec * 1000000000u + now_ts.tv_nsec;
          snprintf(r.message, sizeof(r.message), "Capture paused: session inactive or locked");
        } else if (send_packet(sock, &r, planes, r.plane_count * sizeof(planes[0]), fds, r.fd_count) != 0) r.status = TMS_KMS_IO_ERROR;
        for (uint32_t i = 0; i < exported; i++) close(fds[i]);
      }
      if (r.status != TMS_KMS_OK) send_packet(sock, &r, NULL, 0, NULL, 0);
    } else { r.status = TMS_KMS_BAD_REQUEST; snprintf(r.message, sizeof(r.message), "Unsupported KMS broker operation"); send_packet(sock, &r, NULL, 0, NULL, 0); }
  }
  close(sock); g_free(session_path); return NULL;
}

int main(void) {
  openlog("tms-kms-broker", LOG_PID, LOG_DAEMON);
  if (geteuid() != 0) { fprintf(stderr, "tms-kms-broker must run as root from its systemd unit\n"); return 1; }
  if (mkdir("/run/tmos", 0755) != 0 && errno != EEXIST) { perror("mkdir /run/tmos"); return 1; }
  struct stat dir_st;
  if (lstat("/run/tmos", &dir_st) != 0 || !S_ISDIR(dir_st.st_mode) || dir_st.st_uid != 0) { fprintf(stderr, "unsafe /run/tmos directory\n"); return 1; }
  struct group *render = getgrnam("render"); if (!render) { fprintf(stderr, "render group is missing\n"); return 1; }
  struct stat old;
  if (lstat(TMS_KMS_SOCKET, &old) == 0) {
    if (!S_ISSOCK(old.st_mode) || old.st_uid != 0) { fprintf(stderr, "refusing to remove an unsafe KMS socket path\n"); return 1; }
    if (unlink(TMS_KMS_SOCKET) != 0) { perror("unlink old socket"); return 1; }
  }
  int server = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0); if (server < 0) { perror("socket"); return 1; }
  struct sockaddr_un address; memset(&address, 0, sizeof(address)); address.sun_family = AF_UNIX;
  snprintf(address.sun_path, sizeof(address.sun_path), "%s", TMS_KMS_SOCKET);
  if (bind(server, (struct sockaddr *)&address, sizeof(address)) != 0 || chown(TMS_KMS_SOCKET, 0, render->gr_gid) != 0 || chmod(TMS_KMS_SOCKET, 0660) != 0 || listen(server, 8) != 0) {
    perror("bind KMS socket"); close(server); unlink(TMS_KMS_SOCKET); return 1;
  }
  if (notify_systemd_ready() != 0) {
    perror("notify systemd that KMS socket is ready");
    close(server);
    unlink(TMS_KMS_SOCKET);
    return 1;
  }
  for (;;) {
    int client = accept4(server, NULL, NULL, SOCK_CLOEXEC);
    if (client < 0) { if (errno == EINTR) continue; perror("accept"); continue; }
    int *arg = malloc(sizeof(*arg)); if (!arg) { close(client); continue; } *arg = client;
    pthread_t thread;
    if (pthread_create(&thread, NULL, serve_client, arg) != 0) { close(client); free(arg); continue; }
    pthread_detach(thread);
  }
  close(server); unlink(TMS_KMS_SOCKET); return 0;
}
