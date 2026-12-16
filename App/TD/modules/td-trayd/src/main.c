/* main.c — td-trayd entry point (phase M7: tray bring-up).
 *
 * Modes:
 *   --version                            print the module version
 *   --discover-mpris                     ListNames on the bus and follow every
 *                                        org.mpris.MediaPlayer2.* player
 *   --audio-play                         probe /dev/snd, pick the first
 *                                        playback PCM, write a short 440 Hz
 *                                        S16_LE tone and publish
 *                                        /run/tmos/audio/playback (real ALSA)
 *   --dump [--item id/icon[/title[/status]]]...
 *          [--wire-item id/icon[/title[/status]]]...
 *          [--player bus-name]... [--active bus-name]
 *                                        build the tray registry (from the
 *                                        given --item flags) plus the MPRIS
 *                                        player registry (from --player), pick
 *                                        the active player (--active, else the
 *                                        first) and print the items, the
 *                                        left-click activation, each context
 *                                        menu, and the panel media row.  A
 *                                        --wire-item is first encoded as a
 *                                        StatusNotifierItem a{sv} and decoded
 *                                        with the D-Bus codec before it is
 *                                        registered (the live-item path).
 *                                        (this is what the real panel draws;
 *                                        the D-Bus watcher is not wired)
 *   --serve --bus-fd N [--max-calls N] [--mpris-name NAME]
 *                                        [--mpris-control ACTION]
 *                                        [--mpris-seek-us N]
 *                                        [--tray-action ACTION]
 *                                        [--menu-click ROW]
 *                                        [--menu-open]
 *                                        [--tray-close]
 *                                        run as org.kde.StatusNotifierWatcher
 *                                        on an inherited, already-connected
 *                                        bus socket: authenticate, Hello,
 *                                        RequestName, then answer
 *                                        RegisterStatusNotifierItem/Host (and
 *                                        emit StatusNotifierItemRegistered)
 *                                        plus Properties.Get for the watcher
 *                                        properties; exits after N calls.
 *                                        With --mpris-name, also read that
 *                                        player with Properties.GetAll and
 *                                        follow its PropertiesChanged into the
 *                                        panel player model.  With
 *                                        --mpris-control ACTION, send one
 *                                        player control (play/pause/playpause/
 *                                        next/previous/stop/seek; seek uses
 *                                        --mpris-seek-us).  With --tray-action
 *                                        ACTION, send one item method
 *                                        (activate/secondary/context/scroll) to
 *                                        each item that registers.
 *   (default)                            stub, prints a line (no D-Bus needed)
 */
#include <poll.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>

#include "td-audio.h"
#include "td-core.h"
#include "td-dbus.h"
#include "td-dbusmenu.h"
#include "td-error.h"
#include "td-mpris-dbus.h"
#include "td-tray-dbus.h"
#include "td-widget.h"

/* One real ALSA playback pass: probe /dev/snd, choose the first playback PCM,
 * write a short tone, then publish what happened for the desktop gate. */
static int audio_play(void) {
  enum { CAP = 8, FRAMES = 4800, CHANNELS = 2, RATE = 48000 };
  td_audio_pcm_info pcms[CAP];
  size_t count = 0;
  int probe = TD_ERR_NOTFOUND;
  const td_audio_pcm_info *pick = NULL;
  /* The HDA codec probes asynchronously: give the PCM nodes ~3 s to appear. */
  for (int attempt = 0; attempt < 30 && pick == NULL; attempt++) {
    count = 0;
    probe = td_audio_probe_scan("/dev/snd", pcms, CAP, &count);
    for (size_t i = 0; i < count; i++) {
      if (pcms[i].stream == TD_AUDIO_PLAYBACK) {
        pick = &pcms[i];
        break;
      }
    }
    if (pick == NULL) {
      usleep(100000);
    }
  }
  mkdir("/run/tmos/audio", 0755);
  if (pick == NULL) {
    FILE *f = fopen("/run/tmos/audio/playback", "w");
    if (f != NULL) {
      fprintf(f, "pcm=-\nframes=0\nrc=%d\nnodes=%zu\n", probe, count);
      fclose(f);
    }
    printf("audio: no playback pcm probe=%d nodes=%zu\n", probe, count);
    fflush(stdout);
    return 1;
  }
  static int16_t tone[FRAMES * CHANNELS];
  if (td_audio_tone_fill(tone, FRAMES, CHANNELS, RATE, 440.0, 6000) != TD_OK) {
    printf("audio: tone fill failed\n");
    fflush(stdout);
    return 1;
  }
  uint32_t written = 0;
  int rc = td_audio_play_samples(pick->path, RATE, CHANNELS, tone, FRAMES,
                                 &written);
  FILE *f = fopen("/run/tmos/audio/playback", "w");
  if (f != NULL) {
    fprintf(f, "pcm=%s\nframes=%u\nrc=%d\nrate=%u\nchannels=%u\n",
            pick->path, written, rc, (unsigned)RATE, (unsigned)CHANNELS);
    fclose(f);
  }
  printf("audio: play pcm=%s frames=%u rc=%d\n", pick->path, written, rc);
  fflush(stdout);
  return rc == TD_OK ? 0 : 1;
}

/* Add "id/icon[/title[/status]]"; id and icon are required. */
static void add_item(td_tray *t, char *spec) {
  char *icon = strchr(spec, '/');
  if (icon == NULL) {
    return;
  }
  *icon++ = '\0';
  char *title = strchr(icon, '/');
  char *status = NULL;
  if (title != NULL) {
    *title++ = '\0';
    status = strchr(title, '/');
    if (status != NULL) {
      *status++ = '\0';
    }
  }
  int st = TD_TRAY_ACTIVE;
  if (status != NULL) {
    int parsed = 0;
    if (td_tray_status_parse(status, &parsed) == TD_OK) {
      st = parsed;
    }
  }
  td_tray_register(t, spec, title, icon, st);
}

/* Add a wire-decoded item: build the a{sv} a real StatusNotifierItem publishes
 * (Properties.GetAll on org.kde.StatusNotifierItem), decode it with the D-Bus
 * codec, and register the result in the tray model — the same path a live item
 * takes. */
static void wire_dict_str(td_dbus_writer *w, const char *key, const char *sig,
                          const char *value) {
  td_dbus_w_dict_entry_begin(w);
  td_dbus_w_string(w, key);
  td_dbus_w_variant_header(w, sig);
  td_dbus_w_string(w, value);
}

static int add_wire_item(td_tray *t, const char *spec) {
  char buf[512];
  snprintf(buf, sizeof(buf), "%s", spec);
  char *icon = strchr(buf, '/');
  if (icon == NULL) {
    return -1;
  }
  *icon++ = '\0';
  char *title = strchr(icon, '/');
  char *status = NULL;
  if (title != NULL) {
    *title++ = '\0';
    status = strchr(title, '/');
    if (status != NULL) {
      *status++ = '\0';
    }
  }
  int st = TD_TRAY_ACTIVE;
  if (status != NULL) {
    int parsed = 0;
    if (td_tray_status_parse(status, &parsed) == TD_OK) {
      st = parsed;
    }
  }
  const char *wire_status = "Active";
  if (st == TD_TRAY_PASSIVE) {
    wire_status = "Passive";
  } else if (st == TD_TRAY_NEEDS_ATTENTION) {
    wire_status = "NeedsAttention";
  }

  unsigned char body[1024];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_array_mark mark;
  if (td_dbus_w_array_open(&w, '{', &mark) != TD_OK) {
    return -1;
  }
  wire_dict_str(&w, "Id", "s", buf);
  wire_dict_str(&w, "IconName", "s", icon);
  wire_dict_str(&w, "Title", "s", title != NULL ? title : "");
  wire_dict_str(&w, "Category", "s", "ApplicationStatus");
  wire_dict_str(&w, "Status", "s", wire_status);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "ItemIsMenu");
  td_dbus_w_variant_header(&w, "b");
  td_dbus_w_bool(&w, 0);
  if (td_dbus_w_array_close(&w, &mark) != TD_OK) {
    return -1;
  }

  td_tray_dbus_item it;
  td_tray_dbus_item_init(&it);
  if (td_tray_dbus_parse_item_properties(body, w.len, &it) != TD_OK) {
    return -1;
  }
  if (td_tray_register(t, it.id, it.title, it.icon, it.status) != TD_OK) {
    return -1;
  }
  printf("td-trayd: wire id=%s icon=%s status=%s item_is_menu=%d\n", it.id,
         it.icon, td_tray_status_name(it.status), it.item_is_menu);
  return 0;
}

static int dump(int argc, char **argv) {
  td_tray *t = td_tray_create();
  if (t == NULL) {
    fprintf(stderr, "td-trayd: cannot create tray\n");
    return 1;
  }

  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--item") == 0 && i + 1 < argc) {
      add_item(t, argv[++i]);
    }
    if (strcmp(argv[i], "--wire-item") == 0 && i + 1 < argc) {
      if (add_wire_item(t, argv[++i]) != 0) {
        td_tray_destroy(t);
        fprintf(stderr, "td-trayd: cannot decode wire item\n");
        return 1;
      }
    }
  }

  uint32_t n = td_tray_count(t);
  printf("td-trayd: items %u\n", n);

  td_tray_menu *menu = td_tray_menu_create();
  if (menu == NULL) {
    td_tray_destroy(t);
    fprintf(stderr, "td-trayd: cannot create menu\n");
    return 1;
  }

  for (uint32_t i = 0; i < n; i++) {
    printf("item[%u] id=%s icon=%s title=%s status=%s\n", i,
           td_tray_id_at(t, i), td_tray_icon_at(t, i), td_tray_title_at(t, i),
           td_tray_status_name(td_tray_status_at(t, i)));
    printf("activate[%u] %s\n", i, td_tray_activate(t, i));

    if (td_tray_context_menu(t, i, menu) != TD_OK) {
      td_tray_menu_destroy(menu);
      td_tray_destroy(t);
      fprintf(stderr, "td-trayd: cannot build menu %u\n", i);
      return 1;
    }
    printf("menu[%u]", i);
    for (uint32_t k = 0; k < td_tray_menu_count(menu); k++) {
      int kind = td_tray_menu_kind_at(menu, k);
      if (kind == TD_TRAY_ENTRY_SEPARATOR) {
        printf(" | ---");
      } else {
        printf(" | %s", td_tray_menu_label_at(menu, k));
      }
    }
    printf("\n");
  }

  td_tray_menu_destroy(menu);
  td_tray_destroy(t);

  /* --- panel media row: MPRIS registry + active player --- */
  td_mpris_registry *reg = td_mpris_registry_create();
  if (reg == NULL) {
    fprintf(stderr, "td-trayd: cannot create mpris registry\n");
    return 1;
  }
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--player") != 0 || i + 1 >= argc) {
      continue;
    }
    const char *name = argv[++i];
    td_mpris_player *p = td_mpris_registry_add(reg, name);
    if (p == NULL || td_mpris_player_set_title(p, name) != TD_OK ||
        td_mpris_player_add_artist(p, "TD Artist") != TD_OK) {
      td_mpris_registry_destroy(reg);
      fprintf(stderr, "td-trayd: cannot add player %s\n", name);
      return 1;
    }
  }

  uint32_t players = td_mpris_registry_count(reg);
  printf("td-trayd: players %u\n", players);
  char label[256];
  for (uint32_t i = 0; i < players; i++) {
    td_mpris_player *p = td_mpris_registry_player(reg, i);
    label[0] = '\0';
    (void)td_mpris_player_label(p, label, sizeof(label));
    printf("player[%u] name=%s status=%s title=%s label=%s\n", i,
           td_mpris_player_name(p),
           td_mpris_status_name(td_mpris_player_status(p)),
           td_mpris_player_title(p), label);
  }

  const char *want = NULL;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--active") == 0 && i + 1 < argc) {
      want = argv[++i];
    }
  }
  if (want != NULL) {
    if (td_mpris_registry_set_active(reg, want) != TD_OK) {
      td_mpris_registry_destroy(reg);
      fprintf(stderr, "td-trayd: no such player %s\n", want);
      return 1;
    }
  }
  td_mpris_player *active = td_mpris_registry_active(reg);
  printf("td-trayd: active %s\n",
         active != NULL ? td_mpris_player_name(active) : "none");

  if (active != NULL) {
    int rc = td_mpris_player_play_pause(active);
    printf("td-trayd: media play-pause rc=%d status=%s\n", rc,
           td_mpris_status_name(td_mpris_player_status(active)));
    rc = td_mpris_player_stop(active);
    printf("td-trayd: media stop rc=%d status=%s\n", rc,
           td_mpris_status_name(td_mpris_player_status(active)));
  }

  td_mpris_registry_destroy(reg);
  return 0;
}

/* --- live StatusNotifierWatcher on an inherited bus socket --- */

static int tray_send_reply(td_dbus_conn *conn, const td_dbus_message *req,
                           const char *sig, const void *body,
                           size_t body_len) {
  unsigned char out[8192];
  size_t on = 0;
  int rc = td_dbus_build_reply(TD_DBUS_METHOD_RETURN, 0,
                               td_dbus_next_serial(conn), req->serial,
                               req->sender, NULL, sig, body, body_len, out,
                               sizeof(out), &on);
  if (rc != TD_OK) {
    return rc;
  }
  return td_dbus_send(conn, out, on);
}

static int tray_send_error(td_dbus_conn *conn, const td_dbus_message *req,
                           const char *name, const char *message) {
  unsigned char body[256];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  if (td_dbus_w_string(&w, message) != TD_OK) {
    return TD_ERR_IO;
  }
  unsigned char out[1024];
  size_t on = 0;
  int rc = td_dbus_build_reply(TD_DBUS_ERROR, 0, td_dbus_next_serial(conn),
                               req->serial, req->sender, name, "s", body,
                               w.len, out, sizeof(out), &on);
  if (rc != TD_OK) {
    return rc;
  }
  return td_dbus_send(conn, out, on);
}

static int tray_send_signal(td_dbus_conn *conn, const char *member,
                            const char *sig, const void *body,
                            size_t body_len) {
  unsigned char out[8192];
  size_t on = 0;
  int rc = td_dbus_build_message(
      TD_DBUS_SIGNAL, 0, td_dbus_next_serial(conn), TD_TRAY_DBUS_WATCHER_PATH,
      TD_TRAY_DBUS_WATCHER_IFACE, member, NULL, sig, body, body_len, out,
      sizeof(out), &on);
  if (rc != TD_OK) {
    return rc;
  }
  return td_dbus_send(conn, out, on);
}

typedef struct {
  char items[TD_TRAY_DBUS_MAX_ITEMS][TD_TRAY_DBUS_STR_MAX];
  char ids[TD_TRAY_DBUS_MAX_ITEMS][TD_TRAY_DBUS_STR_MAX];
  size_t count;
  int host;
} td_tray_watcher;

/* A registered item is a bus name, an object path, or "<bus-name>/<path>".
 * Resolve it into the Properties.GetAll destination + object path. */
static void tray_item_target(const char *spec, const char *sender, char *dest,
                             size_t dcap, char *path, size_t pcap) {
  dest[0] = '\0';
  snprintf(path, pcap, "%s", "/StatusNotifierItem");
  const char *slash = strchr(spec, '/');
  if (spec[0] == '/') {
    snprintf(dest, dcap, "%s", sender);
    snprintf(path, pcap, "%s", spec);
  } else if (slash != NULL) {
    size_t n = (size_t)(slash - spec);
    if (n >= dcap) {
      n = dcap - 1;
    }
    memcpy(dest, spec, n);
    dest[n] = '\0';
    snprintf(path, pcap, "/%s", slash + 1);
  } else {
    snprintf(dest, dcap, "%s", spec);
  }
}

/* Send a com.canonical.dbusmenu Event(id, "clicked", {}, ts).  Returns TD_OK
 * when the item replied. */
static int tray_send_event(td_dbus_conn *conn, const char *dest,
                           const char *menu_path, int32_t menu_id,
                           uint32_t timestamp) {
  unsigned char ebody[128];
  size_t en = 0;
  if (td_dbusmenu_build_event(menu_id, "clicked", timestamp, ebody,
                              sizeof(ebody), &en) != TD_OK) {
    return TD_ERR_IO;
  }
  unsigned char reply[256];
  size_t rn = 0;
  return td_dbus_call(conn, dest, menu_path, TD_DBUSMENU_IFACE, "Event", "isvu",
                      ebody, en, reply, sizeof(reply), &rn, 3000);
}

/* Send a click Event and log it. */
static void tray_send_menu_event(td_dbus_conn *conn, const char *id,
                                 const char *dest, const char *menu_path,
                                 int32_t menu_id, uint32_t timestamp) {
  int rc = tray_send_event(conn, dest, menu_path, menu_id, timestamp);
  printf("td-trayd: item menu event id=%s menu_id=%d event=clicked result=%s\n",
         id, (int)menu_id, rc == TD_OK ? "ok" : "error");
}

/* Graceful close: find the item's own quit-ish menu entry and send its click
 * Event (the app quits itself; TMOS never signals the process).  Logs
 * "result=no-quit-entry" when the item offers none. */
static void tray_close_item(td_dbus_conn *conn, td_tray *tray, const char *id,
                            const char *dest, const char *menu_path) {
  static const char *const quit_labels[] = {"quit", "exit", "close",
                                            "close app"};
  td_tray_menu *m = td_tray_item_menu(tray, id);
  if (m == NULL) {
    printf("td-trayd: item close id=%s result=no-quit-entry\n", id);
    return;
  }
  for (size_t k = 0; k < sizeof(quit_labels) / sizeof(quit_labels[0]); k++) {
    int idx = td_tray_menu_find_label(m, quit_labels[k]);
    if (idx >= 0) {
      int32_t menu_id = td_tray_menu_id_at(m, (uint32_t)idx);
      if (menu_id < 0) {
        continue;
      }
      int rc = tray_send_event(conn, dest, menu_path, menu_id, 1);
      printf("td-trayd: item close id=%s label=%s menu_id=%d result=%s\n", id,
             quit_labels[k], (int)menu_id, rc == TD_OK ? "ok" : "error");
      return;
    }
  }
  printf("td-trayd: item close id=%s result=no-quit-entry\n", id);
}

/* Ask the item to populate its menu (com.canonical.dbusmenu AboutToShow). */
static void tray_about_to_show(td_dbus_conn *conn, const char *id,
                               const char *dest, const char *menu_path) {
  unsigned char bbody[16];
  size_t bn = 0;
  if (td_dbusmenu_build_about_to_show(0, bbody, sizeof(bbody), &bn) != TD_OK) {
    return;
  }
  unsigned char reply[64];
  size_t rn = 0;
  int rc = td_dbus_call(conn, dest, menu_path, TD_DBUSMENU_IFACE,
                        "AboutToShow", "i", bbody, bn, reply, sizeof(reply),
                        &rn, 3000);
  printf("td-trayd: item menu about-to-show id=%s menu_id=0 result=%s\n", id,
         rc == TD_OK ? "ok" : "error");
}

/* Runtime menu targets: the panel sends `menu-click <menu id> <spec>`, so the
 * service must remember each item's bus name and dbusmenu path. */
typedef struct {
  char id[TD_TRAY_DBUS_STR_MAX];
  char spec[TD_TRAY_DBUS_STR_MAX];
  char dest[TD_DBUS_NAME_MAX];
  char path[TD_DBUS_NAME_MAX];
} menu_target;

static menu_target g_menu_targets[TD_TRAY_DBUS_MAX_ITEMS];
static size_t g_menu_target_count;

static void remember_menu_target(const char *id, const char *spec,
                                 const char *dest, const char *path) {
  for (size_t i = 0; i < g_menu_target_count; i++) {
    if (strcmp(g_menu_targets[i].id, id) == 0) {
      snprintf(g_menu_targets[i].spec, sizeof(g_menu_targets[i].spec), "%s",
               spec);
      snprintf(g_menu_targets[i].dest, sizeof(g_menu_targets[i].dest), "%s",
               dest);
      snprintf(g_menu_targets[i].path, sizeof(g_menu_targets[i].path), "%s",
               path);
      return;
    }
  }
  if (g_menu_target_count < TD_TRAY_DBUS_MAX_ITEMS) {
    menu_target *t = &g_menu_targets[g_menu_target_count++];
    snprintf(t->id, sizeof(t->id), "%s", id);
    snprintf(t->spec, sizeof(t->spec), "%s", spec);
    snprintf(t->dest, sizeof(t->dest), "%s", dest);
    snprintf(t->path, sizeof(t->path), "%s", path);
  }
}

static const menu_target *find_menu_target(const char *id) {
  for (size_t i = 0; i < g_menu_target_count; i++) {
    if (strcmp(g_menu_targets[i].id, id) == 0) {
      return &g_menu_targets[i];
    }
  }
  return NULL;
}

/* Publish each item's live dbusmenu rows for the shell:
 *   item <spec>
 *   <label>|<menu id>|<kind>|<toggle type>|<toggle state> */
static void tray_publish_menus(const td_tray *tray, const char *path) {
  if (tray == NULL || path == NULL) {
    return;
  }
  FILE *f = fopen(path, "w");
  if (f == NULL) {
    return;
  }
  for (uint32_t i = 0; i < td_tray_count(tray); i++) {
    const char *id = td_tray_id_at(tray, i);
    td_tray_menu *m = td_tray_item_menu((td_tray *)tray, id);
    if (id == NULL || m == NULL || td_tray_menu_count(m) == 0) {
      continue;
    }
    const menu_target *tgt = find_menu_target(id);
    fprintf(f, "item %s\n", tgt != NULL ? tgt->spec : id);
    for (uint32_t r = 0; r < td_tray_menu_count(m); r++) {
      fprintf(f, "%s|%d|%d|%d|%d\n", td_tray_menu_label_at(m, r),
              (int)td_tray_menu_id_at(m, r), td_tray_menu_kind_at(m, r),
              td_tray_menu_toggle_type_at(m, r),
              td_tray_menu_toggle_state_at(m, r));
    }
  }
  fclose(f);
}

/* Fetch the item's com.canonical.dbusmenu layout (GetLayout) and add each
 * non-root entry to the tray model's per-item menu.  Separators map to
 * TD_TRAY_ENTRY_SEPARATOR.  When `menu_open` is set, AboutToShow is sent first
 * (the panel notifies the item the menu is opening).  When `menu_click` >= 0, a
 * "clicked" Event is sent for that row (0-based, excluding the root).  A failure
 * only leaves the item with its built-in context menu. */
static void tray_fetch_menu(td_dbus_conn *conn, td_tray *tray, const char *id,
                            const char *dest, const char *menu_path,
                            int menu_open, int menu_click) {
  if (menu_open) {
    tray_about_to_show(conn, id, dest, menu_path);
  }
  unsigned char gbody[64];
  size_t gn = 0;
  if (td_dbusmenu_build_get_layout(0, -1, NULL, 0, gbody, sizeof(gbody), &gn) !=
      TD_OK) {
    return;
  }
  unsigned char reply[16384];
  size_t rn = 0;
  if (td_dbus_call(conn, dest, menu_path, TD_DBUSMENU_IFACE, "GetLayout",
                   "iias", gbody, gn, reply, sizeof(reply), &rn,
                   3000) != TD_OK) {
    fprintf(stderr, "td-trayd: item menu GetLayout failed for %s\n", id);
    return;
  }
  td_dbus_message gm;
  if (td_dbus_parse_message(reply, rn, &gm) != TD_OK ||
      gm.type != TD_DBUS_METHOD_RETURN) {
    return;
  }
  td_dbusmenu_entry entries[TD_DBUSMENU_MAX_ENTRIES];
  size_t count = 0;
  if (td_dbusmenu_parse_layout(reply + gm.body_offset, gm.body_len, entries,
                               TD_DBUSMENU_MAX_ENTRIES, &count) != TD_OK) {
    fprintf(stderr, "td-trayd: item menu unreadable for %s\n", id);
    return;
  }
  printf("td-trayd: item menu id=%s entries=%zu\n", id, count);
  /* Entries[0] is the root node (id 0); its children follow. */
  for (size_t i = 1; i < count; i++) {
    int kind = strcmp(entries[i].type, "separator") == 0
                   ? TD_TRAY_ENTRY_SEPARATOR
                   : TD_TRAY_ENTRY_NORMAL;
    if (td_tray_menu_add_full(tray, id, entries[i].label, kind,
                              (int32_t)entries[i].id, entries[i].toggle_type,
                              entries[i].toggle_state) == TD_OK) {
      printf("td-trayd: item menu id=%s row=%zu menu_id=%d label=%s kind=%s "
             "depth=%d toggle=%d/%d\n",
             id, i - 1, (int)entries[i].id, entries[i].label,
             kind == TD_TRAY_ENTRY_SEPARATOR ? "separator" : "normal",
             entries[i].depth, entries[i].toggle_type, entries[i].toggle_state);
    }
  }
  if (menu_click >= 0 && (size_t)(menu_click + 1) < count) {
    tray_send_menu_event(conn, id, dest, menu_path, entries[menu_click + 1].id,
                         1);
  }
}

static void tray_resolve_item(td_dbus_conn *conn, td_tray *tray,
                              td_tray_watcher *watcher, size_t slot,
                              const char *service, const char *sender,
                              int menu_open, int menu_click, int tray_close) {
  char dest[TD_DBUS_NAME_MAX];
  char path[TD_DBUS_NAME_MAX];
  tray_item_target(service, sender, dest, sizeof(dest), path, sizeof(path));
  if (dest[0] == '\0') {
    fprintf(stderr, "td-trayd: item has no bus name (%s)\n", service);
    return;
  }
  unsigned char gbody[128];
  size_t gn = 0;
  if (td_tray_dbus_build_item_get_all(gbody, sizeof(gbody), &gn) != TD_OK) {
    return;
  }
  unsigned char greply[8192];
  size_t grn = 0;
  if (td_dbus_call(conn, dest, path, TD_TRAY_DBUS_PROPS_IFACE, "GetAll", "s",
                   gbody, gn, greply, sizeof(greply), &grn, 3000) != TD_OK) {
    fprintf(stderr, "td-trayd: item GetAll failed for %s\n", service);
    return;
  }
  td_dbus_message gm;
  if (td_dbus_parse_message(greply, grn, &gm) != TD_OK ||
      gm.type != TD_DBUS_METHOD_RETURN) {
    return;
  }
  td_tray_dbus_item it;
  td_tray_dbus_item_init(&it);
  if (td_tray_dbus_parse_item_properties(greply + gm.body_offset, gm.body_len,
                                         &it) != TD_OK) {
    return;
  }
  if (it.id[0] == '\0' || it.icon[0] == '\0' || it.status < 0) {
    fprintf(stderr, "td-trayd: item %s has no usable properties\n", service);
    return;
  }
  if (td_tray_register(tray, it.id, it.title, it.icon, it.status) != TD_OK) {
    return;
  }
  if (slot < TD_TRAY_DBUS_MAX_ITEMS) {
    snprintf(watcher->ids[slot], TD_TRAY_DBUS_STR_MAX, "%s", it.id);
  }
  printf("td-trayd: item id=%s icon=%s title=%s status=%s\n", it.id, it.icon,
         it.title, td_tray_status_name(it.status));
  if (it.menu[0] != '\0') {
    remember_menu_target(it.id, service, dest, it.menu);
    tray_fetch_menu(conn, tray, it.id, dest, it.menu, menu_open, menu_click);
    const char *menu_file = getenv("TD_TRAY_MENU_FILE");
    tray_publish_menus(tray, menu_file != NULL && menu_file[0] != '\0'
                                 ? menu_file
                                 : "/run/tmos/tray/menu");
  }
  if (tray_close) {
    tray_close_item(conn, tray, it.id, dest, it.menu);
  }
}

/* An item string is "<bus-name>/<path>" (or just a bus name); match when the
 * owning service is the same. */
static int tray_item_matches(const char *item, const char *service) {
  size_t n = strlen(service);
  if (n == 0) {
    return 0;
  }
  return strncmp(item, service, n) == 0 &&
         (item[n] == '/' || item[n] == '\0');
}

/* Copy the decoded D-Bus state into the panel's player model.  Artists are
 * added only once (the model has no "clear" call). */
static void mpris_apply_state(td_mpris_player *p, const td_mpris_dbus_state *st) {
  if (st->title[0] != '\0') {
    (void)td_mpris_player_set_title(p, st->title);
  }
  if (st->album[0] != '\0') {
    (void)td_mpris_player_set_album(p, st->album);
  }
  if (st->artist_count > 0 && td_mpris_player_artist_count(p) == 0) {
    for (size_t i = 0; i < st->artist_count; i++) {
      (void)td_mpris_player_add_artist(p, st->artists[i]);
    }
  }
  if (st->playback_status >= 0) {
    (void)td_mpris_player_set_status(p, st->playback_status);
  }
  if (st->loop_status >= 0) {
    (void)td_mpris_player_set_loop(p, st->loop_status);
  }
  if (st->shuffle >= 0) {
    (void)td_mpris_player_set_shuffle(p, st->shuffle);
  }
  if (st->volume_pct >= 0) {
    (void)td_mpris_player_set_volume(p, st->volume_pct);
  }
  if (st->position_us >= 0) {
    (void)td_mpris_player_set_position(p, st->position_us);
  }
  if (st->length_us >= 0) {
    (void)td_mpris_player_set_length(p, st->length_us);
  }
  if (st->can_play >= 0) {
    (void)td_mpris_player_set_cap(p, TD_MPRIS_CAP_PLAY, st->can_play);
  }
  if (st->can_pause >= 0) {
    (void)td_mpris_player_set_cap(p, TD_MPRIS_CAP_PAUSE, st->can_pause);
  }
  if (st->can_go_next >= 0) {
    (void)td_mpris_player_set_cap(p, TD_MPRIS_CAP_GO_NEXT, st->can_go_next);
  }
  if (st->can_go_previous >= 0) {
    (void)td_mpris_player_set_cap(p, TD_MPRIS_CAP_GO_PREVIOUS,
                                  st->can_go_previous);
  }
  if (st->can_seek >= 0) {
    (void)td_mpris_player_set_cap(p, TD_MPRIS_CAP_SEEK, st->can_seek);
  }
}

static void mpris_print(const char *verb, const char *name,
                        const td_mpris_player *p) {
  char label[512];
  if (td_mpris_player_label(p, label, sizeof(label)) != TD_OK) {
    label[0] = '\0';
  }
  const char *status = td_mpris_status_name(td_mpris_player_status(p));
  printf("td-trayd: mpris %s %s status=%s title=%s label=%s len=%lld\n", verb,
         name, status != NULL ? status : "unknown", td_mpris_player_title(p),
         label, (long long)td_mpris_player_length(p));
}

/* Subscribe to the player's PropertiesChanged, read its properties once with
 * GetAll and build the panel player.  Returns the registry (or NULL when the
 * player cannot be read). */
static void mpris_match_props(td_dbus_conn *conn) {
  if (td_dbus_add_match(
          conn,
          "type='signal',interface='org.freedesktop.DBus.Properties',"
          "member='PropertiesChanged',path='/org/mpris/MediaPlayer2'",
          3000) != TD_OK) {
    fprintf(stderr, "td-trayd: mpris AddMatch failed\n");
  }
}

/* Read one player's properties and add it to `reg`.  NULL when it cannot be
 * read. */
static td_mpris_player *mpris_player_read(td_dbus_conn *conn,
                                         td_mpris_registry *reg,
                                         const char *name) {
  unsigned char gbody[128];
  size_t gn = 0;
  if (td_mpris_dbus_build_get_all(TD_MPRIS_DBUS_PLAYER_IFACE, gbody,
                                  sizeof(gbody), &gn) != TD_OK) {
    return NULL;
  }
  unsigned char greply[8192];
  size_t grn = 0;
  if (td_dbus_call(conn, name, TD_MPRIS_DBUS_PATH, TD_MPRIS_DBUS_PROPS_IFACE,
                   "GetAll", "s", gbody, gn, greply, sizeof(greply), &grn,
                   3000) != TD_OK) {
    fprintf(stderr, "td-trayd: mpris GetAll failed for %s\n", name);
    return NULL;
  }
  td_dbus_message gm;
  if (td_dbus_parse_message(greply, grn, &gm) != TD_OK ||
      gm.type != TD_DBUS_METHOD_RETURN) {
    return NULL;
  }
  td_mpris_dbus_state st;
  td_mpris_dbus_state_init(&st);
  if (td_mpris_dbus_parse_properties(greply + gm.body_offset, gm.body_len,
                                     &st) != TD_OK) {
    fprintf(stderr, "td-trayd: mpris properties unreadable for %s\n", name);
    return NULL;
  }
  td_mpris_player *p = td_mpris_registry_add(reg, name);
  if (p == NULL) {
    return NULL;
  }
  (void)td_mpris_player_set_cap(p, TD_MPRIS_CAP_CONTROL, 1);
  mpris_apply_state(p, &st);
  mpris_print("name", name, p);
  return p;
}

static td_mpris_registry *mpris_start(td_dbus_conn *conn, const char *name,
                                      td_mpris_player **out_player) {
  *out_player = NULL;
  mpris_match_props(conn);
  td_mpris_registry *reg = td_mpris_registry_create();
  if (reg == NULL) {
    return NULL;
  }
  td_mpris_player *p = mpris_player_read(conn, reg, name);
  if (p == NULL) {
    td_mpris_registry_destroy(reg);
    return NULL;
  }
  *out_player = p;
  return reg;
}

#define TD_MPRIS_NAME_PREFIX "org.mpris.MediaPlayer2."

/* Discover players on the bus (ListNames → org.mpris.MediaPlayer2.*). */
static void mpris_discover(td_dbus_conn *conn, td_mpris_registry *reg,
                           td_mpris_player **active) {
  unsigned char reply[8192];
  size_t rn = 0;
  if (td_dbus_call(conn, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                   "org.freedesktop.DBus", "ListNames", "", NULL, 0, reply,
                   sizeof(reply), &rn, 3000) != TD_OK) {
    fprintf(stderr, "td-trayd: mpris ListNames failed\n");
    return;
  }
  td_dbus_message m;
  if (td_dbus_parse_message(reply, rn, &m) != TD_OK ||
      m.type != TD_DBUS_METHOD_RETURN || strcmp(m.signature, "as") != 0) {
    fprintf(stderr, "td-trayd: mpris ListNames reply unusable type=%u sig=%s\n",
            (unsigned)m.type, m.signature);
    return;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, reply + m.body_offset, m.body_len);
  size_t end = 0;
  if (td_dbus_r_array_open(&r, 's', &end) != TD_OK) {
    fprintf(stderr, "td-trayd: mpris ListNames array unreadable\n");
    return;
  }
  while (r.pos < end) {
    char name[TD_DBUS_NAME_MAX];
    if (td_dbus_r_string(&r, name, sizeof(name)) != TD_OK) {
      break;
    }
    if (strncmp(name, TD_MPRIS_NAME_PREFIX, sizeof(TD_MPRIS_NAME_PREFIX) - 1) !=
        0) {
      continue;
    }
    if (td_mpris_registry_find(reg, name) != NULL) {
      continue;
    }
    td_mpris_player *p = mpris_player_read(conn, reg, name);
    if (p != NULL) {
      printf("td-trayd: mpris discover name=%s\n", name);
      if (*active == NULL) {
        *active = p;
      }
    }
  }
  printf("td-trayd: mpris discover players=%u active=%s\n",
         td_mpris_registry_count(reg),
         *active != NULL ? td_mpris_player_name(*active) : "-");
  fflush(stdout);
}

/* Send one Player control method (Play/Pause/PlayPause/Next/Previous/Stop or
 * Seek with `--mpris-seek-us`).  Returns TD_OK when the player replied. */
static int mpris_control(td_dbus_conn *conn, const char *name,
                         const char *action, int64_t seek_us, int volume_pct,
                         const char *loop_status, int shuffle) {
  char member[32];
  const char *sig = NULL;
  const char *iface = TD_MPRIS_DBUS_PLAYER_IFACE;
  unsigned char body[128];
  size_t bn = 0;
  if (strcmp(action, "play") == 0) {
    snprintf(member, sizeof(member), "Play");
  } else if (strcmp(action, "pause") == 0) {
    snprintf(member, sizeof(member), "Pause");
  } else if (strcmp(action, "playpause") == 0) {
    snprintf(member, sizeof(member), "PlayPause");
  } else if (strcmp(action, "next") == 0) {
    snprintf(member, sizeof(member), "Next");
  } else if (strcmp(action, "previous") == 0) {
    snprintf(member, sizeof(member), "Previous");
  } else if (strcmp(action, "stop") == 0) {
    snprintf(member, sizeof(member), "Stop");
  } else if (strcmp(action, "seek") == 0) {
    snprintf(member, sizeof(member), "Seek");
    if (td_mpris_dbus_build_seek(seek_us, body, sizeof(body), &bn) != TD_OK) {
      return TD_ERR_IO;
    }
    sig = "x";
  } else if (strcmp(action, "volume") == 0) {
    /* MPRIS Volume is a read-write property, set via Properties.Set. */
    snprintf(member, sizeof(member), "Set");
    if (td_mpris_dbus_build_set_volume(volume_pct, body, sizeof(body), &bn) !=
        TD_OK) {
      fprintf(stderr, "td-trayd: mpris volume %d out of range (0..100)\n",
              volume_pct);
      return TD_ERR_INVALID;
    }
    sig = "ssv";
    iface = TD_MPRIS_DBUS_PROPS_IFACE;
  } else if (strcmp(action, "loop") == 0) {
    snprintf(member, sizeof(member), "Set");
    if (td_mpris_dbus_build_set_loop_status(loop_status, body, sizeof(body),
                                            &bn) != TD_OK) {
      fprintf(stderr, "td-trayd: mpris loop status invalid (%s)\n",
              loop_status != NULL ? loop_status : "(null)");
      return TD_ERR_INVALID;
    }
    sig = "ssv";
    iface = TD_MPRIS_DBUS_PROPS_IFACE;
  } else if (strcmp(action, "shuffle") == 0) {
    snprintf(member, sizeof(member), "Set");
    if (td_mpris_dbus_build_set_shuffle(shuffle, body, sizeof(body), &bn) !=
        TD_OK) {
      fprintf(stderr, "td-trayd: mpris shuffle %d invalid (0/1)\n", shuffle);
      return TD_ERR_INVALID;
    }
    sig = "ssv";
    iface = TD_MPRIS_DBUS_PROPS_IFACE;
  } else {
    return TD_ERR_INVALID;
  }
  unsigned char reply[256];
  size_t rn = 0;
  int rc = td_dbus_call(conn, name, TD_MPRIS_DBUS_PATH, iface, member, sig,
                        sig != NULL ? body : NULL, bn, reply, sizeof(reply),
                        &rn, 3000);
  printf("td-trayd: mpris control %s action=%s result=%s\n", name, member,
         rc == TD_OK ? "ok" : "error");
  return rc;
}

/* Send one StatusNotifierItem method (Activate/SecondaryActivate/ContextMenu/
 * Scroll) to a registered item over the bus — the panel driving the item.
 * Returns TD_OK when the item replied. */
static int tray_dispatch_action(td_dbus_conn *conn, const char *spec,
                                const char *sender, const char *action) {
  char dest[TD_DBUS_NAME_MAX];
  char path[TD_DBUS_NAME_MAX];
  tray_item_target(spec, sender, dest, sizeof(dest), path, sizeof(path));
  if (dest[0] == '\0') {
    return TD_ERR_INVALID;
  }
  char member[32];
  const char *sig = NULL;
  unsigned char body[64];
  size_t bn = 0;
  if (strcmp(action, "activate") == 0) {
    snprintf(member, sizeof(member), "Activate");
    if (td_tray_dbus_build_activate(0, 0, body, sizeof(body), &bn) != TD_OK) {
      return TD_ERR_IO;
    }
    sig = "ii";
  } else if (strcmp(action, "secondary") == 0) {
    snprintf(member, sizeof(member), "SecondaryActivate");
    if (td_tray_dbus_build_secondary_activate(0, 0, body, sizeof(body), &bn) !=
        TD_OK) {
      return TD_ERR_IO;
    }
    sig = "ii";
  } else if (strcmp(action, "context") == 0) {
    snprintf(member, sizeof(member), "ContextMenu");
    if (td_tray_dbus_build_context_menu(0, 0, body, sizeof(body), &bn) !=
        TD_OK) {
      return TD_ERR_IO;
    }
    sig = "ii";
  } else if (strcmp(action, "scroll") == 0) {
    snprintf(member, sizeof(member), "Scroll");
    if (td_tray_dbus_build_scroll(1, "vertical", body, sizeof(body), &bn) !=
        TD_OK) {
      return TD_ERR_IO;
    }
    sig = "is";
  } else {
    return TD_ERR_INVALID;
  }
  unsigned char reply[256];
  size_t rn = 0;
  int rc = td_dbus_call(conn, dest, path, TD_TRAY_DBUS_ITEM_IFACE, member, sig,
                        body, bn, reply, sizeof(reply), &rn, 3000);
  printf("td-trayd: tray action %s target=%s path=%s result=%s\n", member, dest,
         path, rc == TD_OK ? "ok" : "error");
  return rc;
}

static const char *g_state_path;
static const char *g_cmd_path;
static int g_discover_mpris;
static const char *g_mpris_state_path;
static const char *g_mpris_cmd_path;
static const char *g_seed_mpris;
static td_mpris_player *g_demo_player;
static const char *g_seeds[4];
static int g_seed_count;

/* Publish the registered item specs for the shell panel (one per line). */
static td_tray *g_tray_state;

/* Publish "<spec>|<item-id>|<icon-name>|<status>" so the panel can draw the
 * symbolic icon without a theme bitmap decoder. */
static void tray_publish(const td_tray_watcher *w, const char *path) {
  if (w == NULL || path == NULL) {
    return;
  }
  FILE *f = fopen(path, "w");
  if (f == NULL) {
    return;
  }
  for (size_t i = 0; i < w->count; i++) {
    const char *id = w->ids[i];
    const char *icon = "application-x-executable";
    const char *title = "";
    int status = TD_TRAY_ACTIVE;
    int idx = (g_tray_state != NULL && id[0] != '\0')
                  ? td_tray_index(g_tray_state, id)
                  : -1;
    if (idx >= 0) {
      icon = td_tray_icon_at(g_tray_state, (uint32_t)idx);
      title = td_tray_title_at(g_tray_state, (uint32_t)idx);
      status = td_tray_status_at(g_tray_state, (uint32_t)idx);
    }
    fprintf(f, "%s|%s|%s|%s|%d\n", w->items[i], id,
            icon != NULL ? icon : "-", title != NULL ? title : "", status);
  }
  fclose(f);
}

static void mpris_publish(void) {
  if (g_mpris_state_path == NULL || g_demo_player == NULL) return;
  FILE *f = fopen(g_mpris_state_path, "w");
  if (f == NULL) return;
  fprintf(f, "name=%s\nstatus=%s\ntitle=%s\n",
          td_mpris_player_name(g_demo_player),
          td_mpris_status_name(td_mpris_player_status(g_demo_player)),
          td_mpris_player_title(g_demo_player));
  fclose(f);
}

static void mpris_cmd(void) {
  if (g_mpris_cmd_path == NULL || g_demo_player == NULL) return;
  FILE *f = fopen(g_mpris_cmd_path, "r");
  if (f == NULL) return;
  char line[64] = "";
  if (fgets(line, sizeof(line), f) == NULL) {
    fclose(f);
    unlink(g_mpris_cmd_path);
    return;
  }
  fclose(f);
  unlink(g_mpris_cmd_path);
  size_t n = strcspn(line, "\r\n");
  line[n] = '\0';
  if (strcmp(line, "playpause") == 0) {
    int st = td_mpris_player_status(g_demo_player);
    (void)td_mpris_player_set_status(
        g_demo_player,
        st == TD_MPRIS_PLAYING ? TD_MPRIS_PAUSED : TD_MPRIS_PLAYING);
  } else if (strcmp(line, "stop") == 0) {
    (void)td_mpris_player_set_status(g_demo_player, TD_MPRIS_STOPPED);
  }
  mpris_publish();
  printf("td-trayd: mpris cmd=%s status=%s\n", line,
         td_mpris_status_name(td_mpris_player_status(g_demo_player)));
  fflush(stdout);
}

/* Apply a panel command: "<activate|menu|close> <spec>". */
static void tray_cmd(td_dbus_conn *conn, td_tray_watcher *w, const char *path) {
  if (path == NULL) {
    return;
  }
  FILE *f = fopen(path, "r");
  if (f == NULL) {
    return;
  }
  char line[256] = "";
  if (fgets(line, sizeof(line), f) == NULL) {
    fclose(f);
    unlink(path);
    return;
  }
  fclose(f);
  unlink(path);
  size_t n = strlen(line);
  while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) {
    line[--n] = '\0';
  }
  char *sp = strchr(line, ' ');
  if (sp == NULL) {
    return;
  }
  *sp = '\0';
  const char *action = line;
  const char *spec = sp + 1;
  int changed = 0;
  if (strcmp(action, "close") == 0) {
    for (size_t i = 0; i < w->count; i++) {
      if (strcmp(w->items[i], spec) == 0) {
        memmove(w->items[i], w->items[i + 1],
                (size_t)(w->count - i - 1) * TD_TRAY_DBUS_STR_MAX);
        w->count--;
        changed = 1;
        break;
      }
    }
    printf("td-trayd: cmd close spec=%s result=%s\n", spec,
           changed ? "ok" : "missing");
  } else if (strcmp(action, "menu-click") == 0) {
    /* "<menu-id> <item-id>": forward one dbusmenu Event(clicked). */
    const char *sep = strchr(spec, ' ');
    const menu_target *tgt = NULL;
    char idbuf[TD_TRAY_DBUS_STR_MAX] = "";
    int32_t menu_id = 0;
    if (sep != NULL) {
      size_t n = (size_t)(sep - spec);
      if (n >= sizeof(idbuf)) {
        n = sizeof(idbuf) - 1;
      }
      memcpy(idbuf, spec, n);
      idbuf[n] = '\0';
      menu_id = (int32_t)atoi(idbuf);
      tgt = find_menu_target(sep + 1);
    }
    if (tgt == NULL) {
      printf("td-trayd: cmd menu-click item=%s result=missing\n",
             sep != NULL ? sep + 1 : "-");
    } else {
      tray_send_menu_event(conn, sep + 1, tgt->dest, tgt->path, menu_id, 1);
    }
  } else if (strcmp(action, "activate") == 0 || strcmp(action, "menu") == 0) {
    int rc;
    if (strncmp(spec, ":seed/", 6) == 0) {
      rc = TD_OK; /* built-in indicator: the panel menu is the action */
    } else {
      rc = tray_dispatch_action(conn, spec, "",
                                strcmp(action, "menu") == 0 ? "context"
                                                            : "activate");
    }
    printf("td-trayd: cmd %s spec=%s result=%s\n", action, spec,
           rc == TD_OK ? "ok" : "error");
  }
  fflush(stdout);
  if (changed) {
    tray_publish(w, g_state_path);
  }
}

static int serve_watcher(int fd, const char *address, int max_calls,
                         const char *mpris_name,
                         const char *mpris_control_action,
                         int64_t mpris_seek_us, int mpris_volume_pct,
                         const char *mpris_loop_status, int mpris_shuffle,
                         const char *tray_action, int menu_open, int menu_click,
                         int tray_close) {
  td_dbus_conn conn;
  if (address != NULL) {
    if (td_dbus_connect(address, &conn) != TD_OK) {
      fprintf(stderr, "td-trayd: serve cannot connect to %s\n", address);
      return 1;
    }
  } else {
    td_dbus_conn_init(&conn, fd);
    if (td_dbus_authenticate(&conn) != TD_OK) {
      fprintf(stderr, "td-trayd: serve auth failed\n");
      td_dbus_disconnect(&conn);
      return 1;
    }
  }
  char unique[TD_DBUS_NAME_MAX];
  if (td_dbus_hello(&conn, unique, sizeof(unique)) != TD_OK) {
    fprintf(stderr, "td-trayd: serve hello failed\n");
    td_dbus_disconnect(&conn);
    return 1;
  }

  unsigned char body[512];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  if (td_dbus_w_string(&w, TD_TRAY_DBUS_WATCHER_SERVICE) != TD_OK ||
      td_dbus_w_u32(&w, 0) != TD_OK) {
    td_dbus_disconnect(&conn);
    return 1;
  }
  unsigned char reply[4096];
  size_t rn = 0;
  (void)td_dbus_call(&conn, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                     "org.freedesktop.DBus", "RequestName", "su", body, w.len,
                     reply, sizeof(reply), &rn, 3000);

  printf("td-trayd: serve name=%s service=%s\n", unique,
         TD_TRAY_DBUS_WATCHER_SERVICE);
  fflush(stdout);

  /* Watch for owners disappearing so a registered item can be dropped.  A bus
   * that refuses the match only loses unregistration, not the watcher. */
  if (td_dbus_add_match(
          &conn,
          "type='signal',interface='org.freedesktop.DBus',"
          "member='NameOwnerChanged'",
          3000) != TD_OK) {
    fprintf(stderr, "td-trayd: serve AddMatch failed (no unregister)\n");
  }

  td_mpris_registry *mpris_reg = NULL;
  td_mpris_player *mpris_player = NULL;
  if (mpris_name != NULL) {
    mpris_reg = mpris_start(&conn, mpris_name, &mpris_player);
    if (mpris_reg == NULL) {
      fprintf(stderr, "td-trayd: mpris unavailable (%s)\n", mpris_name);
    } else if (mpris_control_action != NULL &&
               mpris_control(&conn, mpris_name, mpris_control_action,
                             mpris_seek_us, mpris_volume_pct, mpris_loop_status,
                             mpris_shuffle) != TD_OK) {
      fprintf(stderr, "td-trayd: mpris control failed (%s)\n",
              mpris_control_action);
    }
  }

  if (g_discover_mpris) {
    if (mpris_reg == NULL) {
      mpris_reg = td_mpris_registry_create();
    }
    if (mpris_reg != NULL) {
      mpris_match_props(&conn);
      mpris_discover(&conn, mpris_reg, &mpris_player);
    }
  }

  td_tray_watcher watcher;
  memset(&watcher, 0, sizeof(watcher));
  for (int i = 0;
       i < g_seed_count && watcher.count < TD_TRAY_DBUS_MAX_ITEMS; i++) {
    snprintf(watcher.items[watcher.count], TD_TRAY_DBUS_STR_MAX, "%s",
             g_seeds[i]);
          tray_publish(&watcher, g_state_path);
  if (g_seed_mpris != NULL) {
    char spec[192];
    snprintf(spec, sizeof(spec), "%s", g_seed_mpris);
    char *status = strchr(spec, ':');
    char *title = NULL;
    if (status != NULL) {
      *status++ = '\0';
      title = strchr(status, ':');
      if (title != NULL) *title++ = '\0';
    }
    g_demo_player = td_mpris_player_create();
    if (g_demo_player != NULL) {
      (void)td_mpris_player_set_name(g_demo_player, spec[0] ? spec : "TD Player");
      if (title != NULL) (void)td_mpris_player_set_title(g_demo_player, title);
      int st = TD_MPRIS_PLAYING;
      if (status != NULL && strcmp(status, "paused") == 0) {
        st = TD_MPRIS_PAUSED;
      }
      (void)td_mpris_player_set_status(g_demo_player, st);
      mpris_publish();
    }
  }
    watcher.count++;
  }
  tray_publish(&watcher, g_state_path);
  if (g_seed_mpris != NULL) {
    char spec[192];
    snprintf(spec, sizeof(spec), "%s", g_seed_mpris);
    char *status = strchr(spec, ':');
    char *title = NULL;
    if (status != NULL) {
      *status++ = '\0';
      title = strchr(status, ':');
      if (title != NULL) *title++ = '\0';
    }
    g_demo_player = td_mpris_player_create();
    if (g_demo_player != NULL) {
      (void)td_mpris_player_set_name(g_demo_player, spec[0] ? spec : "TD Player");
      if (title != NULL) (void)td_mpris_player_set_title(g_demo_player, title);
      int st = TD_MPRIS_PLAYING;
      if (status != NULL && strcmp(status, "paused") == 0) {
        st = TD_MPRIS_PAUSED;
      }
      (void)td_mpris_player_set_status(g_demo_player, st);
      mpris_publish();
    }
  }

  td_tray *tray = td_tray_create();
  g_tray_state = tray;
  if (tray == NULL) {
    fprintf(stderr, "td-trayd: serve cannot create tray model\n");
    td_dbus_disconnect(&conn);
    return 1;
  }

  int ok = 1;
  int handled = 0;
  while (handled < max_calls) {
    unsigned char msg[16384];
    size_t mn = 0;
    struct pollfd pfd = {.fd = conn.fd, .events = POLLIN};
    int pr = poll(&pfd, 1, 1000);
    if (pr == 0) {
      tray_cmd(&conn, &watcher, g_cmd_path);
      mpris_cmd();
      continue; /* idle: a session service waits for calls */
    }
    if (pr < 0 || (pfd.revents & (POLLHUP | POLLERR))) {
      fprintf(stderr, "td-trayd: serve bus closed\n");
      ok = 0;
      break;
    }
    if (!(pfd.revents & POLLIN)) {
      continue;
    }
    int rc = td_dbus_recv(&conn, msg, sizeof(msg), &mn, 1000);
    if (rc != TD_OK) {
      fprintf(stderr, "td-trayd: serve recv failed (%d)\n", rc);
      ok = 0;
      break;
    }
    td_dbus_message m;
    if (td_dbus_parse_message(msg, mn, &m) != TD_OK) {
      continue;
    }
    if (m.type == TD_DBUS_SIGNAL && mpris_player != NULL &&
        strcmp(m.interface, TD_MPRIS_DBUS_PROPS_IFACE) == 0 &&
        strcmp(m.member, "PropertiesChanged") == 0 &&
        strcmp(m.path, TD_MPRIS_DBUS_PATH) == 0) {
      char iface[TD_MPRIS_DBUS_STR_MAX];
      td_mpris_dbus_state upd;
      td_mpris_dbus_state_init(&upd);
      if (td_mpris_dbus_parse_properties_changed(
              msg + m.body_offset, m.body_len, iface, sizeof(iface),
              &upd) == TD_OK &&
          strcmp(iface, TD_MPRIS_DBUS_PLAYER_IFACE) == 0) {
        mpris_apply_state(mpris_player, &upd);
        mpris_print("update", mpris_name, mpris_player);
      }
      continue;
    }
    if (m.type == TD_DBUS_SIGNAL && g_discover_mpris && mpris_reg != NULL &&
        strcmp(m.interface, "org.freedesktop.DBus") == 0 &&
        strcmp(m.member, "NameOwnerChanged") == 0) {
      char mname[TD_TRAY_DBUS_STR_MAX];
      char mold[TD_TRAY_DBUS_STR_MAX];
      char mnew[TD_TRAY_DBUS_STR_MAX];
      if (td_tray_dbus_parse_name_owner_changed(
              msg + m.body_offset, m.body_len, mname, sizeof(mname), mold,
              sizeof(mold), mnew, sizeof(mnew)) == TD_OK &&
          strncmp(mname, TD_MPRIS_NAME_PREFIX,
                  sizeof(TD_MPRIS_NAME_PREFIX) - 1) == 0) {
        if (mnew[0] == '\0') {
          (void)td_mpris_registry_remove(mpris_reg, mname);
          if (mpris_player != NULL &&
              strcmp(td_mpris_player_name(mpris_player), mname) == 0) {
            mpris_player = td_mpris_registry_active(mpris_reg);
          }
          printf("td-trayd: mpris lost name=%s players=%u\n", mname,
                 td_mpris_registry_count(mpris_reg));
          fflush(stdout);
        } else if (mold[0] == '\0') {
          td_mpris_player *p = mpris_player_read(&conn, mpris_reg, mname);
          if (p != NULL) {
            if (mpris_player == NULL) {
              mpris_player = p;
            }
            printf("td-trayd: mpris appeared name=%s players=%u\n", mname,
                   td_mpris_registry_count(mpris_reg));
            fflush(stdout);
          }
        }
        continue;
      }
    }
    if (m.type == TD_DBUS_SIGNAL &&
        strcmp(m.interface, "org.freedesktop.DBus") == 0 &&
        strcmp(m.member, "NameOwnerChanged") == 0) {
      char name[TD_TRAY_DBUS_STR_MAX];
      char old_owner[TD_TRAY_DBUS_STR_MAX];
      char new_owner[TD_TRAY_DBUS_STR_MAX];
      if (td_tray_dbus_parse_name_owner_changed(
              msg + m.body_offset, m.body_len, name, sizeof(name), old_owner,
              sizeof(old_owner), new_owner, sizeof(new_owner)) == TD_OK &&
          new_owner[0] == '\0') {
        char gone[TD_TRAY_DBUS_STR_MAX];
        gone[0] = '\0';
        for (size_t i = 0; i < watcher.count;) {
          if (!tray_item_matches(watcher.items[i], name)) {
            i++;
            continue;
          }
          snprintf(gone, sizeof(gone), "%s", watcher.items[i]);
          char gone_id[TD_TRAY_DBUS_STR_MAX];
          snprintf(gone_id, sizeof(gone_id), "%s", watcher.ids[i]);
          printf("td-trayd: signal NameOwnerChanged name=%s\n", name);
          if (gone_id[0] != '\0') {
            (void)td_tray_remove(tray, gone_id);
            printf("td-trayd: tray remove id=%s count=%u\n", gone_id,
                   td_tray_count(tray));
          }
          memmove(watcher.items[i], watcher.items[i + 1],
                  (watcher.count - i - 1) * TD_TRAY_DBUS_STR_MAX);
          memmove(watcher.ids[i], watcher.ids[i + 1],
                  (watcher.count - i - 1) * TD_TRAY_DBUS_STR_MAX);
          watcher.count--;
          unsigned char sbody[TD_TRAY_DBUS_STR_MAX + 8];
          size_t sn = 0;
          if (td_tray_dbus_build_item_unregistered_signal(
                  gone, sbody, sizeof(sbody), &sn) != TD_OK ||
              tray_send_signal(&conn, "StatusNotifierItemUnregistered", "s",
                               sbody, sn) != TD_OK) {
            ok = 0;
            break;
          }
          printf("td-trayd: signal StatusNotifierItemUnregistered service=%s\n",
                 gone);
        }
        if (!ok) {
          break;
        }
      }
      continue;
    }
    if (m.type != TD_DBUS_METHOD_CALL) {
      continue;
    }
    const unsigned char *mbody = msg + m.body_offset;
    if (strcmp(m.interface, TD_TRAY_DBUS_WATCHER_IFACE) == 0 &&
        strcmp(m.member, "RegisterStatusNotifierItem") == 0) {
      char service[TD_TRAY_DBUS_STR_MAX];
      td_dbus_reader rd;
      td_dbus_reader_init(&rd, mbody, m.body_len);
      if (td_dbus_r_string(&rd, service, sizeof(service)) != TD_OK) {
        (void)tray_send_error(&conn, &m,
                              "org.freedesktop.DBus.Error.InvalidArgs",
                              "bad RegisterStatusNotifierItem");
      } else {
        size_t slot = watcher.count;
        if (watcher.count < TD_TRAY_DBUS_MAX_ITEMS) {
          snprintf(watcher.items[watcher.count], TD_TRAY_DBUS_STR_MAX, "%s",
                   service);
          watcher.ids[watcher.count][0] = '\0';
          watcher.count++;
        }
        printf("td-trayd: call RegisterStatusNotifierItem service=%s\n",
               service);
        if (tray_send_reply(&conn, &m, NULL, NULL, 0) != TD_OK) {
          ok = 0;
          break;
        }
        unsigned char sbody[TD_TRAY_DBUS_STR_MAX + 8];
        size_t sn = 0;
        if (td_tray_dbus_build_item_registered_signal(service, sbody,
                                                      sizeof(sbody),
                                                      &sn) != TD_OK ||
            tray_send_signal(&conn, "StatusNotifierItemRegistered", "s",
                             sbody, sn) != TD_OK) {
          ok = 0;
          break;
        }
        printf("td-trayd: signal StatusNotifierItemRegistered service=%s\n",
               service);
        if (slot < TD_TRAY_DBUS_MAX_ITEMS) {
          tray_resolve_item(&conn, tray, &watcher, slot, service, m.sender,
                            menu_open, menu_click, tray_close);
          if (tray_action != NULL) {
            (void)tray_dispatch_action(&conn, service, m.sender, tray_action);
          }
        }
      }
    } else if (strcmp(m.interface, TD_TRAY_DBUS_WATCHER_IFACE) == 0 &&
               strcmp(m.member, "RegisterStatusNotifierHost") == 0) {
      char service[TD_TRAY_DBUS_STR_MAX];
      td_dbus_reader rd;
      td_dbus_reader_init(&rd, mbody, m.body_len);
      if (td_dbus_r_string(&rd, service, sizeof(service)) != TD_OK) {
        (void)tray_send_error(&conn, &m,
                              "org.freedesktop.DBus.Error.InvalidArgs",
                              "bad RegisterStatusNotifierHost");
      } else {
        watcher.host = 1;
        printf("td-trayd: call RegisterStatusNotifierHost service=%s\n",
               service);
        if (tray_send_reply(&conn, &m, NULL, NULL, 0) != TD_OK) {
          ok = 0;
          break;
        }
      }
    } else if (strcmp(m.interface, TD_TRAY_DBUS_PROPS_IFACE) == 0 &&
               strcmp(m.member, "Get") == 0) {
      char iface[TD_TRAY_DBUS_STR_MAX];
      char prop[TD_TRAY_DBUS_STR_MAX];
      unsigned char pbody[8192];
      size_t pn = 0;
      if (td_tray_dbus_parse_properties_get(mbody, m.body_len, iface,
                                            sizeof(iface), prop,
                                            sizeof(prop)) != TD_OK) {
        (void)tray_send_error(&conn, &m,
                              "org.freedesktop.DBus.Error.InvalidArgs",
                              "bad Properties.Get");
      } else if (strcmp(iface, TD_TRAY_DBUS_WATCHER_IFACE) != 0) {
        (void)tray_send_error(&conn, &m,
                              "org.freedesktop.DBus.Error.UnknownProperty",
                              "unknown interface");
      } else if (strcmp(prop, "RegisteredStatusNotifierItems") == 0) {
        const char *ptrs[TD_TRAY_DBUS_MAX_ITEMS];
        for (size_t i = 0; i < watcher.count; i++) {
          ptrs[i] = watcher.items[i];
        }
        if (td_tray_dbus_build_registered_items_variant(
                ptrs, watcher.count, pbody, sizeof(pbody), &pn) != TD_OK ||
            tray_send_reply(&conn, &m, "v", pbody, pn) != TD_OK) {
          ok = 0;
          break;
        }
        printf("td-trayd: call Get property=%s count=%zu\n", prop,
               watcher.count);
      } else if (strcmp(prop, "IsStatusNotifierHostRegistered") == 0) {
        if (td_tray_dbus_build_host_registered_variant(
                watcher.host, pbody, sizeof(pbody), &pn) != TD_OK ||
            tray_send_reply(&conn, &m, "v", pbody, pn) != TD_OK) {
          ok = 0;
          break;
        }
        printf("td-trayd: call Get property=%s value=%d\n", prop,
               watcher.host);
      } else {
        (void)tray_send_error(&conn, &m,
                              "org.freedesktop.DBus.Error.UnknownProperty",
                              "unknown property");
      }
    } else if (strcmp(m.interface, TD_TRAY_DBUS_WATCHER_IFACE) == 0 ||
               strcmp(m.interface, TD_TRAY_DBUS_PROPS_IFACE) == 0) {
      (void)tray_send_error(&conn, &m,
                            "org.freedesktop.DBus.Error.UnknownMethod",
                            "unknown method");
    } else {
      (void)tray_send_error(&conn, &m,
                            "org.freedesktop.DBus.Error.UnknownMethod",
                            "unknown interface");
    }
    handled++;
  }

  td_mpris_registry_destroy(mpris_reg);
  td_tray_destroy(tray);
  td_dbus_disconnect(&conn);
  return ok ? 0 : 1;
}

int main(int argc, char **argv) {
  int want_dump = 0;
  int want_serve = 0;
  int bus_fd = -1;
  const char *bus_address = NULL;
  const char *state_path = NULL;
  const char *cmd_path = NULL;
  const char *mpris_state_path = NULL;
  const char *mpris_cmd_path = NULL;
  const char *seed_mpris = NULL;
  int max_calls = 1;
  const char *mpris_name = NULL;
  const char *mpris_control_action = NULL;
  int64_t mpris_seek_us = 0;
  int mpris_volume_pct = 50;
  const char *mpris_loop_status = "None";
  int mpris_shuffle = 1;
  const char *tray_action = NULL;
  int menu_open = 0;
  int menu_click = -1;
  int tray_close = 0;
  int want_audio_play = 0;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--version") == 0) {
      printf("%s %s\n", TD_MODULE_NAME, TD_MODULE_VERSION);
      return 0;
    }
    if (strcmp(argv[i], "--discover-mpris") == 0) {
      g_discover_mpris = 1;
    }
    if (strcmp(argv[i], "--audio-play") == 0) {
      want_audio_play = 1;
    }
    if (strcmp(argv[i], "--dump") == 0) {
      want_dump = 1;
    }
    if (strcmp(argv[i], "--serve") == 0) {
      want_serve = 1;
    }
    if (strcmp(argv[i], "--bus-fd") == 0 && i + 1 < argc) {
      bus_fd = atoi(argv[++i]);
    }
    if (strcmp(argv[i], "--bus") == 0 && i + 1 < argc) {
      bus_address = argv[++i];
    }
    if (strcmp(argv[i], "--mpris-state") == 0 && i + 1 < argc) {
      mpris_state_path = argv[++i];
    }
    if (strcmp(argv[i], "--mpris-cmd") == 0 && i + 1 < argc) {
      mpris_cmd_path = argv[++i];
    }
    if (strcmp(argv[i], "--seed-mpris") == 0 && i + 1 < argc) {
      seed_mpris = argv[++i];
    }
    if (strcmp(argv[i], "--state") == 0 && i + 1 < argc) {
      state_path = argv[++i];
    }
    if (strcmp(argv[i], "--cmd") == 0 && i + 1 < argc) {
      cmd_path = argv[++i];
    }
    if (strcmp(argv[i], "--seed-item") == 0 && i + 1 < argc &&
        g_seed_count < 4) {
      g_seeds[g_seed_count++] = argv[++i];
    }
    if (strcmp(argv[i], "--max-calls") == 0 && i + 1 < argc) {
      max_calls = atoi(argv[++i]);
      if (max_calls < 1) {
        max_calls = 1;
      }
    }
    if (strcmp(argv[i], "--mpris-name") == 0 && i + 1 < argc) {
      mpris_name = argv[++i];
    }
    if (strcmp(argv[i], "--mpris-control") == 0 && i + 1 < argc) {
      mpris_control_action = argv[++i];
    }
    if (strcmp(argv[i], "--mpris-seek-us") == 0 && i + 1 < argc) {
      mpris_seek_us = strtoll(argv[++i], NULL, 10);
    }
    if (strcmp(argv[i], "--mpris-volume") == 0 && i + 1 < argc) {
      mpris_volume_pct = atoi(argv[++i]);
    }
    if (strcmp(argv[i], "--mpris-loop") == 0 && i + 1 < argc) {
      mpris_loop_status = argv[++i];
    }
    if (strcmp(argv[i], "--mpris-shuffle") == 0 && i + 1 < argc) {
      mpris_shuffle = atoi(argv[++i]);
    }
    if (strcmp(argv[i], "--tray-action") == 0 && i + 1 < argc) {
      tray_action = argv[++i];
    }
    if (strcmp(argv[i], "--menu-open") == 0) {
      menu_open = 1;
    }
    if (strcmp(argv[i], "--menu-click") == 0 && i + 1 < argc) {
      menu_click = atoi(argv[++i]);
    }
    if (strcmp(argv[i], "--tray-close") == 0) {
      tray_close = 1;
    }
  }

  /* Force-link every declared dependency (proves the dep chain links). */
  (void)td_core_module_info();
  (void)td_dbus_module_info();
  (void)td_widget_module_info();

  if (want_audio_play) {
    /* Real ALSA playback before serving: the tone exercises the PCM path and
     * the result is published for the desktop gate. */
    (void)audio_play();
  }
  if (want_serve) {
    if (bus_fd < 0 && bus_address == NULL) {
      fprintf(stderr, "td-trayd: --serve needs --bus-fd N or --bus ADDRESS\n");
      return 1;
    }
    g_state_path = state_path;
    g_cmd_path = cmd_path;
    g_mpris_state_path = mpris_state_path;
    g_mpris_cmd_path = mpris_cmd_path;
    g_seed_mpris = seed_mpris;
    return serve_watcher(bus_fd, bus_address, max_calls, mpris_name,
                         mpris_control_action,
                         mpris_seek_us, mpris_volume_pct, mpris_loop_status,
                         mpris_shuffle, tray_action, menu_open, menu_click,
                         tray_close);
  }
  if (want_dump) {
    return dump(argc, argv);
  }
  printf("%s: stub (phase M7)\n", TD_MODULE_NAME);
  return 0;
}
