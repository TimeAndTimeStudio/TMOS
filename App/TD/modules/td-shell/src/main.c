/* main.c — td-shell entry point (phase M5: read the config store at bring-up).
 *
 * Modes:
 *   --version                 print the module version
 *   --dump [--config P]       load the config store (P or empty), resolve the
 *                             feature toggles and the shortcut table, build the
 *                             libtd-widget keymap from them, and print the
 *                             resolved settings (this is what the real shell
 *                             reads instead of hard-coded constants)
 *   --polkit-dump             drive the polkit Authority -> agent -> prompt
 *                             bridge: marshal/decode BeginAuthentication, queue
 *                             the panel prompt, answer it, and round-trip the
 *                             AuthenticationAgentResponse2 (plus the
 *                             CheckAuthorization the panel runs first)
 *   --media-key KEY [--ctl P] [--step N]
 *                             decode an evdev media key, apply it to the mixer
 *                             (writing the new volume to the real control card
 *                             when --ctl is given), and update the OSD model
 *   --clipboard-dump          read lines from stdin as copied texts, build the
 *                             clipboard history panel model (newest first,
 *                             dedupe), and print its labels + selected paste
 *   --control-center          drive the Control Center model (Super+A open/
 *                             close, quick toggles, sliders, power modal) and
 *                             print the state after each step
 *   --calendar [--year Y --month M]
 *                             build the top-bar month grid model and print it
 *                             (weekday header + day-of-month grid)
 *   --apps-search QUERY [--allowlist FILE]
 *                             register the seed app list, apply the optional
 *                             allowlist config + the case-insensitive query
 *                             through td_apps_filter, and print the matches
 *   --mpris-panel             build the MPRIS player registry (two players),
 *                             refresh metadata/status/loop/volume, switch the
 *                             active player, and drive play/pause/tick/seek,
 *                             printing the panel state after each step
 *   --shell-state             drive the shell chrome/Overview model (Super
 *                             toggle, top-bar visibility, backdrop blur) and
 *                             print the state after each step
 *   --theme                   print the default "apps" theme (flat/none) plus
 *                             resolved control colours for a few controls/states
 *   --wallpapers              build the wallpaper registry from an embedded JSON
 *                             config, print entries, pick/assign per monitor,
 *                             and check the animated decode limit
 *   --transition              run the workspace-switch animation clock
 *                             (slide-left + fade), sampling progress, slide
 *                             offsets and fade alphas at fixed times
 *   --decor                   print the default window-decoration style,
 *                             content/frame round-trip, title-bar button rects,
 *                             and hit-tests (title/content/buttons/border)
 *   --grid                    lay out an app grid (area/cell/count →
 *                             columns/rows/cell rects) and hit-test cells
 *   --frame-clock             run the vsync frame-pacing clock: should_draw
 *                             (too-early/due/no-damage idle skip) and present
 *                             (no catch-up burst after a stall)
 *   --controls                drive the button/toggle/slider/list widget models
 *                             (hover/press/release/disable, click, value clamp +
 *                             value_at, list rows + clipped row rects)
 *   --monitors                drive the monitor-layout model (add/get/find,
 *                             point routing, global→local, in-place re-add,
 *                             remove + error paths)
 *   --entry                   drive the single-line text entry (UTF-8-safe
 *                             insert/backspace/delete, caret moves, byte vs
 *                             codepoint counts, password masking) + Super-tap
 *                             detection (clean tap vs cancelled)
 *   --screenshot              drive the screenshot UI state (full vs region,
 *                             drag/clamp selection, empty-confirm, cancel, and
 *                             the Bangkok default filename)
 *   --keymap                  print the default shell key bindings, show an
 *                             unbound chord, then parse a custom `chord = action`
 *                             config and verify the remapped lookups
 *   --workspace               drive the workspace-set model over a scene (assign
 *                             nodes, switch active workspace, observe node
 *                             visibility + per-workspace counts, unassign)
 *   --keygrab                 drive the keyboard-grab model (begin with a serial,
 *                             route keys to the owner vs the focused window,
 *                             stale-serial end rejected, end + error paths)
 *   --cursor                  drive the cursor + shape->glyph theme models
 *                             (glyph lookup, apply-theme on shape change, rect
 *                             math, and hide-on-typing auto-hide)
 *   --wm                      drive the window-management policy (manage/focus,
 *                             MRU alt-tab cycle, gap + panel reserves, maximize/
 *                             snap/restore, minimize, clamped move/resize, tile)
 *   --switcher                drive the alt-tab switcher over the WM (snapshot
 *                             MRU, step/wrap selection, at/selected, commit ->
 *                             focus, cancel, empty-WM NOTFOUND)
 *   --grab                    drive the interactive pointer grab (move vs resize
 *                             from the press point, clamped through the WM,
 *                             end, motion-after-end, unmanaged/bad-kind errors)
 *   --osd                     drive the volume/brightness OSD model (defaults,
 *                             show, step clamping, auto-hide tick, immediate
 *                             hide, per-kind levels, delay=0, kind names)
 *   --mpris                   drive the MPRIS media-player model + registry
 *                             (metadata/label, status/loop parse, capability-
 *                             gated controls, tick/end-of-track, volume clamp,
 *                             seek clamp, registry add/find/active/remove)
 *   --i18n                    drive the en/th UI-string model (default lang,
 *                             code/parse of locales, full en+th tables,
 *                             out-of-range/fallback handling)
 *   --layout                  drive the screen-anchored overlay geometry
 *                             (top-right popup, bottom-centre OSD, centred
 *                             power modal, clamp + invalid cases)
 *   --tray                    drive the StatusNotifier tray model (register/
 *                             replace, status updates + counts, per-item menu
 *                             with toggle ids, context menu + "Close app",
 *                             activate, remove + errors)
 *   (default)                 stub, prints a line (no display required)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td-audio.h"
#include "td-config.h"
#include "td-core.h"
#include "td-dbus.h"
#include "td-polkit.h"
#include "td-widget.h"

static int dump(const char *path) {
  td_config *cfg = td_config_new("td-shell");
  if (cfg == NULL) {
    fprintf(stderr, "td-shell: cannot create config store\n");
    return 1;
  }
  if (path != NULL && td_config_load_or_empty(cfg, path) != TD_OK) {
    fprintf(stderr, "td-shell: cannot read %s\n", path);
    td_config_free(cfg);
    return 1;
  }

  td_features *feat = td_features_create();
  if (feat == NULL) {
    fprintf(stderr, "td-shell: cannot create feature registry\n");
    td_config_free(cfg);
    return 1;
  }
  td_features_from_config(feat, cfg);

  td_shortcuts *sc = td_shortcuts_create();
  if (sc == NULL) {
    fprintf(stderr, "td-shell: cannot create shortcut table\n");
    td_features_destroy(feat);
    td_config_free(cfg);
    return 1;
  }
  td_shortcuts_from_config(sc, cfg);

  char text[512];
  size_t len = 0;
  int text_ok = td_shortcuts_to_text(sc, text, sizeof(text), &len) == TD_OK;

  printf("td-shell: config\n");
  for (int i = 0; i < TD_FEATURE_COUNT; i++) {
    printf("feature %s = %s\n", td_feature_key((td_feature)i),
           td_features_enabled(feat, (td_feature)i) ? "true" : "false");
  }
  for (int i = 0; i < TD_SHORTCUT_COUNT; i++) {
    printf("shortcut-%s = %s\n", td_shortcut_action((td_shortcut)i),
           td_shortcuts_chord(sc, (td_shortcut)i));
  }

  /* The shell builds its keymap from the config text. */
  td_keymap *km = td_keymap_default();
  int valid = km != NULL && text_ok && td_keymap_parse(km, text, len) == TD_OK;
  printf("keymap-valid = %s\n", valid ? "true" : "false");
  if (km != NULL) {
    printf("keymap-count = %llu\n", (unsigned long long)td_keymap_count(km));
  }
  td_keymap_destroy(km);

  td_shortcuts_destroy(sc);
  td_features_destroy(feat);
  td_config_free(cfg);
  return valid ? 0 : 1;
}

/* Demonstrate the Authority -> agent -> prompt bridge without a bus: marshal a
 * BeginAuthentication body, decode it with the codec, feed the panel prompt
 * model, answer it, and encode/decode the AuthenticationAgentResponse2 the
 * agent would send back.  Also builds the CheckAuthorization the panel runs
 * first. */
static int polkit_dump(void) {
  unsigned char body[1024];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_array_mark mark;
  if (td_dbus_w_string(&w, "org.tmos.settings.modify") != TD_OK ||
      td_dbus_w_string(&w, "Authentication is required to change settings") !=
          TD_OK ||
      td_dbus_w_string(&w, "dialog-password") != TD_OK ||
      td_dbus_w_array_open(&w, '{', &mark) != TD_OK ||
      td_dbus_w_dict_entry_begin(&w) != TD_OK ||
      td_dbus_w_string(&w, "reason") != TD_OK ||
      td_dbus_w_string(&w, "change settings") != TD_OK ||
      td_dbus_w_array_close(&w, &mark) != TD_OK ||
      td_dbus_w_string(&w, "cookie-1") != TD_OK) {
    fprintf(stderr, "td-shell: cannot build BeginAuthentication\n");
    return 1;
  }

  td_polkit_auth_request req;
  memset(&req, 0, sizeof(req));
  if (td_polkit_parse_begin(body, w.len, &req) != TD_OK) {
    fprintf(stderr, "td-shell: cannot parse BeginAuthentication\n");
    return 1;
  }
  printf("td-shell: polkit request action=%s message=%s cookie=%s details=%zu\n",
         req.action_id, req.message, req.cookie, req.details_count);

  td_polkit_agent *agent = td_polkit_agent_create();
  if (agent == NULL) {
    fprintf(stderr, "td-shell: cannot create polkit prompt\n");
    return 1;
  }
  if (td_polkit_agent_request(agent, 1, req.action_id, req.message,
                              req.cookie) != TD_OK) {
    fprintf(stderr, "td-shell: cannot queue polkit prompt\n");
    td_polkit_agent_destroy(agent);
    return 1;
  }
  printf("td-shell: polkit prompt pending=%u active=%d\n",
         td_polkit_agent_pending(agent), td_polkit_agent_active(agent));
  int answered = td_polkit_agent_answer(agent, TD_POLKIT_AUTHENTICATE);
  printf("td-shell: polkit answer id=%d pending=%u\n", answered,
         td_polkit_agent_pending(agent));
  td_polkit_agent_destroy(agent);

  unsigned char rbody[256];
  size_t rn = 0;
  uint32_t uid = 0;
  char cookie[TD_DBUS_NAME_MAX];
  if (td_polkit_build_agent_response(1000, req.cookie, rbody, sizeof(rbody),
                                     &rn) != TD_OK ||
      td_polkit_parse_agent_response(rbody, rn, &uid, cookie,
                                     sizeof(cookie)) != TD_OK) {
    fprintf(stderr, "td-shell: cannot round-trip agent response\n");
    return 1;
  }
  printf("td-shell: polkit agent response uid=%u cookie=%s\n", uid, cookie);

  td_polkit_detail detail;
  memset(&detail, 0, sizeof(detail));
  snprintf(detail.key, sizeof(detail.key), "reason");
  snprintf(detail.value, sizeof(detail.value), "change settings");
  unsigned char cbody[1024];
  size_t cn = 0;
  if (td_polkit_build_check_authorization("c1", req.action_id, &detail, 1, 1,
                                          "ck-1", cbody, sizeof(cbody),
                                          &cn) != TD_OK) {
    fprintf(stderr, "td-shell: cannot build CheckAuthorization\n");
    return 1;
  }
  printf("td-shell: polkit check action=%s flags=1 details=1 bytes=%zu\n",
         req.action_id, cn);
  return 0;
}

/* Send a method-return reply to `req`. */
static int send_reply(td_dbus_conn *conn, const td_dbus_message *req,
                      const char *sig, const void *body, size_t body_len) {
  unsigned char out[4096];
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

static int send_error(td_dbus_conn *conn, const td_dbus_message *req,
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

/* Serve as a polkit authentication agent on an inherited bus fd: register with
 * the Authority, then for each BeginAuthentication queue the panel prompt,
 * answer it, and call AuthenticationAgentResponse2 back on the Authority.
 * CancelAuthentication is acknowledged.  Exits after `max_calls` calls. */
static int serve(int fd, int max_calls) {
  td_dbus_conn conn;
  td_dbus_conn_init(&conn, fd);
  if (td_dbus_authenticate(&conn) != TD_OK) {
    fprintf(stderr, "td-shell: serve auth failed\n");
    td_dbus_disconnect(&conn);
    return 1;
  }
  char unique[TD_DBUS_NAME_MAX];
  if (td_dbus_hello(&conn, unique, sizeof(unique)) != TD_OK) {
    fprintf(stderr, "td-shell: serve hello failed\n");
    td_dbus_disconnect(&conn);
    return 1;
  }
  printf("td-shell: serve name=%s\n", unique);

  /* Register the agent object with the Authority. */
  unsigned char rbody[512];
  size_t rn = 0;
  if (td_polkit_build_register("tty1", "C", TD_POLKIT_AGENT_PATH, rbody,
                               sizeof(rbody), &rn) != TD_OK) {
    fprintf(stderr, "td-shell: serve cannot build registration\n");
    td_dbus_disconnect(&conn);
    return 1;
  }
  unsigned char rreply[512];
  size_t rpn = 0;
  int rrc = td_dbus_call(&conn, TD_POLKIT_SERVICE, TD_POLKIT_PATH,
                         TD_POLKIT_AUTHORITY, "RegisterAuthenticationAgent",
                         "(sa{sv})ss", rbody, rn, rreply, sizeof(rreply), &rpn,
                         3000);
  printf("td-shell: serve register session=tty1 path=%s result=%s\n",
         TD_POLKIT_AGENT_PATH, rrc == TD_OK ? "ok" : "error");

  td_polkit_agent *agent = td_polkit_agent_create();
  if (agent == NULL) {
    fprintf(stderr, "td-shell: serve cannot create prompt\n");
    td_dbus_disconnect(&conn);
    return 1;
  }

  int ok = 1;
  uint32_t next_id = 1;
  int handled = 0;
  while (handled < max_calls) {
    unsigned char msg[16384];
    size_t mn = 0;
    int rc = td_dbus_recv(&conn, msg, sizeof(msg), &mn, 5000);
    if (rc != TD_OK) {
      fprintf(stderr, "td-shell: serve recv failed (%d)\n", rc);
      ok = 0;
      break;
    }
    td_dbus_message m;
    if (td_dbus_parse_message(msg, mn, &m) != TD_OK) {
      continue;
    }
    if (m.type != TD_DBUS_METHOD_CALL) {
      continue;
    }
    const unsigned char *mbody = msg + m.body_offset;
    if (strcmp(m.interface, TD_POLKIT_AGENT_IFACE) == 0 &&
        strcmp(m.member, "BeginAuthentication") == 0) {
      td_polkit_auth_request req;
      memset(&req, 0, sizeof(req));
      if (td_polkit_parse_begin(mbody, m.body_len, &req) != TD_OK) {
        (void)send_error(&conn, &m, "org.freedesktop.DBus.Error.InvalidArgs",
                         "bad BeginAuthentication");
      } else {
        printf("td-shell: serve begin action=%s cookie=%s details=%zu\n",
               req.action_id, req.cookie, req.details_count);
        (void)td_polkit_agent_request(agent, next_id, req.action_id,
                                      req.message, req.cookie);
        printf("td-shell: serve prompt pending=%u active=%d\n",
               td_polkit_agent_pending(agent), td_polkit_agent_active(agent));
        int id = td_polkit_agent_answer(agent, TD_POLKIT_AUTHENTICATE);
        printf("td-shell: serve answer id=%d\n", id);
        unsigned char abody[128];
        size_t an = 0;
        if (td_polkit_build_agent_response((uint32_t)getuid(), req.cookie,
                                           abody, sizeof(abody),
                                           &an) == TD_OK) {
          unsigned char areply[256];
          size_t arn = 0;
          int arc = td_dbus_call(
              &conn, TD_POLKIT_SERVICE, TD_POLKIT_PATH, TD_POLKIT_AUTHORITY,
              "AuthenticationAgentResponse2", "ua{sv}s", abody, an, areply,
              sizeof(areply), &arn, 3000);
          printf("td-shell: serve response cookie=%s uid=%u result=%s\n",
                 req.cookie, (unsigned)getuid(), arc == TD_OK ? "ok" : "error");
        }
        next_id++;
        if (send_reply(&conn, &m, NULL, NULL, 0) != TD_OK) {
          ok = 0;
          break;
        }
      }
    } else if (strcmp(m.interface, TD_POLKIT_AGENT_IFACE) == 0 &&
               strcmp(m.member, "CancelAuthentication") == 0) {
      char cookie[TD_DBUS_NAME_MAX];
      if (td_polkit_parse_cancel(mbody, m.body_len, cookie, sizeof(cookie)) ==
          TD_OK) {
        printf("td-shell: serve cancel cookie=%s\n", cookie);
      }
      if (send_reply(&conn, &m, NULL, NULL, 0) != TD_OK) {
        ok = 0;
        break;
      }
    } else {
      (void)send_error(&conn, &m, "org.freedesktop.DBus.Error.UnknownMethod",
                       "unknown method");
    }
    handled++;
  }

  td_polkit_agent_destroy(agent);
  td_dbus_disconnect(&conn);
  return ok ? 0 : 1;
}

/* --media-key: decode an evdev key, apply it to the mixer (writing any new
 * volume to the real card when --ctl is given) and reflect the result in the
 * OSD model.  With no --ctl this exercises the fixture model only. */
static int media_demo(uint16_t keycode, const char *ctl, int step) {
  td_audio_mixer *m = td_audio_mixer_create();
  if (m == NULL) {
    fprintf(stderr, "td-shell: cannot create mixer\n");
    return 1;
  }
  const char *control = "Master";
  if (ctl != NULL) {
    int lrc = td_audio_mixer_load_card(m, ctl);
    if (lrc != TD_OK) {
      fprintf(stderr, "td-shell: cannot load control card %s (%d)\n", ctl, lrc);
      td_audio_mixer_destroy(m);
      return 1;
    }
    if (td_audio_mixer_control_count(m) > 0) {
      control = td_audio_mixer_control_name(m, 0);
    }
  } else if (td_audio_mixer_add_control(m, "Master", 0, 100, 50, 0) != TD_OK) {
    fprintf(stderr, "td-shell: cannot seed mixer control\n");
    td_audio_mixer_destroy(m);
    return 1;
  }
  if (control == NULL) {
    control = "Master";
  }

  int target = -1;
  int level = -1;
  int muted = -1;
  int rc = td_audio_handle_media_key(m, control, ctl, keycode, step, &target,
                                     &level, &muted);
  if (rc != TD_OK) {
    fprintf(stderr, "td-shell: media key %u failed (%d)\n", (unsigned)keycode,
            rc);
    td_audio_mixer_destroy(m);
    return 1;
  }

  td_media action = td_media_from_key(keycode);
  td_osd *osd = td_osd_create();
  const char *osd_name = "none";
  int osd_level = -1;
  int osd_visible = 0;
  if (osd != NULL) {
    if (target == TD_MEDIA_TARGET_BRIGHTNESS) {
      int delta = td_media_delta(action);
      if (delta == 0) {
        delta = 1;
      }
      td_osd_step(osd, TD_OSD_BRIGHTNESS, delta * (step > 0 ? step : 1), 1);
    } else {
      td_osd_show(osd, TD_OSD_VOLUME, level >= 0 ? level : 0, 1);
    }
    osd_name = td_osd_kind_name(td_osd_kind_of(osd));
    osd_level = td_osd_level(osd);
    osd_visible = td_osd_visible(osd);
  }

  const char *target_name = target == TD_MEDIA_TARGET_VOLUME       ? "volume"
                            : target == TD_MEDIA_TARGET_BRIGHTNESS ? "brightness"
                                                                   : "none";
  printf("td-shell: media key %u action=%s target=%s audio-level=%d muted=%d "
         "osd=%s/%d visible=%d\n",
         (unsigned)keycode, td_media_name(action), target_name, level, muted,
         osd_name != NULL ? osd_name : "none", osd_level, osd_visible);

  td_osd_destroy(osd);
  td_audio_mixer_destroy(m);
  return 0;
}

/* --clipboard-dump: read copied texts (one per stdin line), build the clipboard
 * history panel model and print its labels plus the selected paste. */
static int clipboard_dump(void) {
  td_clipui *c = td_clipui_create();
  if (c == NULL) {
    fprintf(stderr, "td-shell: cannot create clipboard panel\n");
    return 1;
  }
  char line[TD_CLIPUI_TEXT_MAX + 8];
  while (fgets(line, sizeof(line), stdin) != NULL) {
    size_t n = strlen(line);
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) {
      line[--n] = '\0';
    }
    if (n == 0) {
      continue;
    }
    (void)td_clipui_publish(c, "text/plain", line);
  }

  uint32_t cnt = td_clipui_count(c);
  printf("td-shell: clipboard count=%u\n", cnt);
  for (uint32_t i = 0; i < cnt; i++) {
    char label[TD_CLIPUI_TEXT_MAX];
    label[0] = '\0';
    (void)td_clipui_label(c, i, label, sizeof(label));
    printf("td-shell: clip %u pinned=%d label=%s\n", i,
           td_clipui_pinned(c, i), label);
  }

  char paste[TD_CLIPUI_TEXT_MAX];
  paste[0] = '\0';
  if (cnt > 0) {
    (void)td_clipui_select(c, 0);
    (void)td_clipui_activate(c, paste, sizeof(paste));
  }
  printf("td-shell: clip selected=%d paste=%s\n", td_clipui_selected(c), paste);

  td_clipui_destroy(c);
  return 0;
}

/* --control-center: drive the Control Center model and print its state after
 * each step (pure model, no display). */
static void cc_print(const td_cc *cc, const char *step) {
  printf("td-shell: cc %-10s open=%d page=%s", step, td_cc_is_open(cc),
         td_cc_page_of(cc) == TD_CC_PAGE_POWER ? "power" : "main");
  for (int t = 0; t < TD_CC_TOGGLE_COUNT; t++) {
    printf(" %s=%d", td_cc_toggle_name((td_cc_toggle)t), td_cc_toggle_state(cc, (td_cc_toggle)t));
  }
  for (int s = 0; s < TD_CC_SLIDER_COUNT; s++) {
    printf(" %s=%d", td_cc_slider_name((td_cc_slider)s), td_cc_slider_value(cc, (td_cc_slider)s));
  }
  printf("\n");
}

static int control_center_demo(void) {
  td_cc *cc = td_cc_create();
  if (cc == NULL) {
    fprintf(stderr, "td-shell: cannot create control center\n");
    return 1;
  }
  cc_print(cc, "initial");
  (void)td_cc_toggle_open(cc); /* Super+A: open */
  cc_print(cc, "open");
  (void)td_cc_set_toggle(cc, TD_CC_TOGGLE_WIFI, 1);
  (void)td_cc_set_toggle(cc, TD_CC_TOGGLE_BLUETOOTH, 1);
  (void)td_cc_set_toggle(cc, TD_CC_TOGGLE_DARK_MODE, 1);
  (void)td_cc_set_slider(cc, TD_CC_SLIDER_VOLUME, 80);
  (void)td_cc_set_slider(cc, TD_CC_SLIDER_BRIGHTNESS, 40);
  cc_print(cc, "adjusted");
  (void)td_cc_open_power(cc);
  cc_print(cc, "power");
  (void)td_cc_close(cc);
  cc_print(cc, "closed");
  td_cc_destroy(cc);
  return 0;
}

/* --calendar: build the top-bar month grid and print it. */
static int calendar_demo(int year, int month) {
  td_calendar *c = td_calendar_create();
  if (c == NULL) {
    fprintf(stderr, "td-shell: cannot create calendar\n");
    return 1;
  }
  int y = year > 0 ? year : 1970;
  int mo = month > 0 ? month : 1;
  if (td_calendar_set_month(c, y, mo) != TD_OK) {
    fprintf(stderr, "td-shell: bad calendar month %d-%d\n", y, mo);
    td_calendar_destroy(c);
    return 1;
  }

  const char *mname = td_clock_month_name(td_calendar_month(c));
  int rows = td_calendar_rows(c);
  printf("td-shell: calendar %s %d rows=%d\n",
         mname != NULL ? mname : "?", td_calendar_year(c), rows);
  printf("Su Mo Tu We Th Fr Sa\n");
  for (int r = 0; r < rows; r++) {
    for (int col = 0; col < 7; col++) {
      int day = td_calendar_cell(c, r, col);
      if (day == 0) {
        printf("   ");
      } else {
        printf("%2d ", day);
      }
    }
    printf("\n");
  }

  td_calendar_destroy(c);
  return 0;
}

/* The seed app list used by --apps-search (mirrors the TM* apps in App/). */
static const struct {
  const char *id;
  const char *name;
  const char *exec;
} k_seed_apps[] = {
    {"tmc", "TMC", "/usr/bin/tmc"},   {"tmf", "TMF", "/usr/bin/tmf"},
    {"tmg", "TMG", "/usr/bin/tmg"},   {"tml", "TML", "/usr/bin/tml"},
    {"tms", "TMS", "/usr/bin/tms"},   {"tmt", "TMT", "/usr/bin/tmt"},
    {"tmv", "TMV", "/usr/bin/tmv"},   {"tmb", "TMB", "/usr/bin/tmb"},
};

/* Read a whole file into `buf` (NUL-terminated).  Returns the length, or -1. */
static long read_whole_file(const char *path, char *buf, size_t cap) {
  FILE *f = fopen(path, "rb");
  if (f == NULL) {
    return -1;
  }
  size_t n = fread(buf, 1, cap - 1, f);
  int err = ferror(f);
  fclose(f);
  if (err) {
    return -1;
  }
  buf[n] = '\0';
  return (long)n;
}

/* --apps-search: register the seed apps, apply the optional allowlist config
 * and the case-insensitive query, and print the matches (pure model). */
static int apps_search_demo(const char *query, const char *allow_path) {
  td_apps *apps = td_apps_create();
  if (apps == NULL) {
    fprintf(stderr, "td-shell: cannot create app registry\n");
    return 1;
  }
  for (size_t i = 0; i < sizeof(k_seed_apps) / sizeof(k_seed_apps[0]); i++) {
    if (td_apps_add(apps, k_seed_apps[i].id, k_seed_apps[i].name,
                    k_seed_apps[i].exec) != TD_OK) {
      fprintf(stderr, "td-shell: cannot add app %s\n", k_seed_apps[i].id);
      td_apps_destroy(apps);
      return 1;
    }
  }

  td_appgrid *grid = NULL;
  if (allow_path != NULL) {
    char text[8192];
    long len = read_whole_file(allow_path, text, sizeof(text));
    if (len < 0) {
      fprintf(stderr, "td-shell: cannot read %s\n", allow_path);
      td_apps_destroy(apps);
      return 1;
    }
    grid = td_appgrid_create();
    if (grid == NULL || td_appgrid_parse(grid, text, (size_t)len) != TD_OK) {
      fprintf(stderr, "td-shell: bad allowlist %s\n", allow_path);
      td_appgrid_destroy(grid);
      td_apps_destroy(apps);
      return 1;
    }
  }

  uint32_t idx[64];
  uint32_t count = 0;
  if (td_apps_filter(apps, grid, query, idx, 64, &count) != TD_OK) {
    fprintf(stderr, "td-shell: filter failed\n");
    td_appgrid_destroy(grid);
    td_apps_destroy(apps);
    return 1;
  }

  const char *mode = "all";
  if (grid != NULL && td_appgrid_mode_of(grid) == TD_APPGRID_MODE_ALLOWLIST) {
    mode = "allowlist";
  }
  printf("td-shell: apps query=\"%s\" allow=%s count=%u\n",
         query != NULL ? query : "", mode, count);
  uint32_t shown = count < 64 ? count : 64;
  for (uint32_t i = 0; i < shown; i++) {
    uint32_t k = idx[i];
    printf("td-shell: app %u id=%s name=%s\n", k, td_apps_id_at(apps, k),
           td_apps_name_at(apps, k));
  }

  td_appgrid_destroy(grid);
  td_apps_destroy(apps);
  return 0;
}

/* --mpris-panel: build the MPRIS registry, refresh player metadata and
 * controls, and print the panel state (pure model, no D-Bus). */
static void mpris_print_player(const td_mpris_player *p, uint32_t i) {
  if (p == NULL) {
    return;
  }
  char label[256];
  label[0] = '\0';
  (void)td_mpris_player_label(p, label, sizeof(label));
  const char *status = td_mpris_status_name(td_mpris_player_status(p));
  const char *loop = td_mpris_loop_name(td_mpris_player_loop(p));
  printf("td-shell: mpris player %u %s status=%s loop=%s shuffle=%d "
         "volume=%d pos=%lld/%lld label=%s\n",
         i, td_mpris_player_name(p), status != NULL ? status : "?",
         loop != NULL ? loop : "?", td_mpris_player_shuffle(p),
         td_mpris_player_volume(p), (long long)td_mpris_player_position(p),
         (long long)td_mpris_player_length(p), label);
}

static void mpris_print_active(td_mpris_registry *r) {
  td_mpris_player *a = td_mpris_registry_active(r);
  printf("td-shell: mpris active=%s\n",
         a != NULL ? td_mpris_player_name(a) : "(none)");
}

static int mpris_panel_demo(void) {
  td_mpris_registry *r = td_mpris_registry_create();
  if (r == NULL) {
    fprintf(stderr, "td-shell: cannot create MPRIS registry\n");
    return 1;
  }
  td_mpris_player *sp = td_mpris_registry_add(r, "spotify");
  td_mpris_player *fx = td_mpris_registry_add(r, "firefox");
  if (sp == NULL || fx == NULL) {
    fprintf(stderr, "td-shell: cannot add MPRIS players\n");
    td_mpris_registry_destroy(r);
    return 1;
  }

  (void)td_mpris_player_set_title(sp, "Song");
  (void)td_mpris_player_set_album(sp, "Album");
  (void)td_mpris_player_add_artist(sp, "Artist A");
  (void)td_mpris_player_add_artist(sp, "Artist B");
  (void)td_mpris_player_set_status(sp, TD_MPRIS_PLAYING);
  (void)td_mpris_player_set_loop(sp, TD_MPRIS_LOOP_TRACK);
  (void)td_mpris_player_set_shuffle(sp, 1);
  (void)td_mpris_player_set_volume(sp, 70);
  (void)td_mpris_player_set_position(sp, 30000000);  /* 30 s */
  (void)td_mpris_player_set_length(sp, 180000000);   /* 3 min */

  (void)td_mpris_player_set_title(fx, "Video");
  (void)td_mpris_player_set_status(fx, TD_MPRIS_PAUSED);

  printf("td-shell: mpris players=%u\n", td_mpris_registry_count(r));
  mpris_print_player(sp, 0);
  mpris_print_player(fx, 1);
  mpris_print_active(r);

  /* Switch the active player, then back. */
  (void)td_mpris_registry_set_active(r, "firefox");
  mpris_print_active(r);
  (void)td_mpris_registry_set_active(r, "spotify");
  mpris_print_active(r);

  /* Pause (position holds), then play + advance 5 s, then seek +10 s. */
  (void)td_mpris_player_pause(sp);
  mpris_print_player(sp, 0);
  (void)td_mpris_player_play(sp);
  (void)td_mpris_player_tick(sp, 5000000);
  mpris_print_player(sp, 0);
  (void)td_mpris_player_seek(sp, 10000000);
  mpris_print_player(sp, 0);

  td_mpris_registry_destroy(r);
  return 0;
}

/* --shell-state: drive the shell chrome/Overview model and print each step. */
static void shellstate_print(const td_shellstate *s, const char *step) {
  printf("td-shell: shell %-7s overview=%d topbar=%d blur=%d thumbs=%d\n", step,
         td_shellstate_overview_open(s), td_shellstate_topbar_visible(s),
         td_shellstate_blur_radius(s), td_shellstate_thumbnails_visible(s));
}

static int shell_state_demo(void) {
  td_shellstate *s = td_shellstate_create();
  if (s == NULL) {
    fprintf(stderr, "td-shell: cannot create shell state\n");
    return 1;
  }
  shellstate_print(s, "initial");
  (void)td_shellstate_toggle_overview(s); /* Super: open Overview */
  shellstate_print(s, "open");
  (void)td_shellstate_toggle_overview(s); /* Super: close */
  shellstate_print(s, "closed");
  (void)td_shellstate_set_overview(s, 1);
  shellstate_print(s, "set");
  td_shellstate_destroy(s);
  return 0;
}

/* --theme: print the default "apps" theme and resolved control colours. */
static void theme_print_token(const td_theme *t, td_theme_color tok) {
  const char *name = td_theme_color_name(tok);
  printf("td-shell: theme token %s=%08x\n", name != NULL ? name : "?",
         t->color[tok]);
}

static void theme_print_control(const td_theme *t, const char *cname,
                                td_control control, const char *sname,
                                td_ui_state state) {
  td_ui_colors u;
  if (td_theme_control(t, control, state, &u) != TD_OK) {
    printf("td-shell: theme control %s %s error\n", cname, sname);
    return;
  }
  printf("td-shell: theme control %s %s fill=%08x border=%08x text=%08x\n",
         cname, sname, u.fill, u.border, u.text);
}

static int theme_demo(void) {
  td_theme t = td_theme_default();
  printf("td-shell: theme flat=%d radius=%d border=%d shadows=%d animations=%d\n",
         td_theme_is_flat(&t), t.radius, t.border_width, t.shadows, t.animations);
  theme_print_token(&t, TD_THEME_PANEL);
  theme_print_token(&t, TD_THEME_MENU);
  theme_print_token(&t, TD_THEME_ACCENT);
  theme_print_token(&t, TD_THEME_TEXT);
  theme_print_token(&t, TD_THEME_MUTED);
  theme_print_token(&t, TD_THEME_ERROR);
  theme_print_token(&t, TD_THEME_ON_ACCENT);
  theme_print_control(&t, "button", TD_CONTROL_BUTTON, "normal", TD_UI_NORMAL);
  theme_print_control(&t, "button", TD_CONTROL_BUTTON, "hover", TD_UI_HOVER);
  theme_print_control(&t, "button", TD_CONTROL_BUTTON, "selected", TD_UI_SELECTED);
  theme_print_control(&t, "toggle", TD_CONTROL_TOGGLE, "selected", TD_UI_SELECTED);
  theme_print_control(&t, "power-row", TD_CONTROL_POWER_ROW, "normal",
                      TD_UI_NORMAL);
  return 0;
}

/* --wallpapers: build the wallpaper registry and exercise pick/assign/limits. */
static const char *k_wallpaper_json =
    "["
    "{\"name\":\"stills\",\"path\":\"/w/stills.png\",\"mode\":\"desktop\","
    "\"scheme\":\"dark\",\"kind\":\"still\",\"width\":1920,\"height\":1080},"
    "{\"name\":\"lock-anim\",\"path\":\"/w/lock.webm\",\"mode\":\"lock\","
    "\"scheme\":\"dark\",\"kind\":\"animated\",\"width\":1280,\"height\":720},"
    "{\"name\":\"desk-light\",\"path\":\"/w/dark.png\",\"mode\":\"desktop\","
    "\"scheme\":\"light\",\"kind\":\"still\",\"width\":2560,\"height\":1440}"
    "]";

static void wallpaper_print_one(const td_wallpapers *ws, uint32_t i) {
  const char *mode = td_wallpaper_mode_name(td_wallpapers_mode_at(ws, i));
  const char *scheme = td_wallpaper_scheme_name(td_wallpapers_scheme_at(ws, i));
  const char *kind = td_wallpaper_kind_name(td_wallpapers_kind_at(ws, i));
  printf("td-shell: wp %u name=%s path=%s mode=%s scheme=%s kind=%s %dx%d\n", i,
         td_wallpapers_name_at(ws, i), td_wallpapers_path_at(ws, i),
         mode != NULL ? mode : "?", scheme != NULL ? scheme : "?",
         kind != NULL ? kind : "?", td_wallpapers_width_at(ws, i),
         td_wallpapers_height_at(ws, i));
}

static int wallpapers_demo(void) {
  td_wallpapers *ws = td_wallpapers_create();
  if (ws == NULL) {
    fprintf(stderr, "td-shell: cannot create wallpaper registry\n");
    return 1;
  }
  if (td_wallpapers_parse(ws, k_wallpaper_json, strlen(k_wallpaper_json)) !=
      TD_OK) {
    fprintf(stderr, "td-shell: cannot parse wallpaper config\n");
    td_wallpapers_destroy(ws);
    return 1;
  }

  uint32_t n = td_wallpapers_count(ws);
  printf("td-shell: wp count=%u\n", n);
  for (uint32_t i = 0; i < n; i++) {
    wallpaper_print_one(ws, i);
  }

  printf("td-shell: wp pick desktop/dark -> %d\n",
         td_wallpapers_pick(ws, TD_WALLPAPER_DESKTOP, TD_WALLPAPER_DARK));
  printf("td-shell: wp assign monitor 0 -> index 2 rc=%d\n",
         td_wallpapers_assign(ws, 0, 2));
  printf("td-shell: wp for-monitor 0 desktop/dark -> %d\n",
         td_wallpapers_for_monitor(ws, 0, TD_WALLPAPER_DESKTOP,
                                   TD_WALLPAPER_DARK));
  printf("td-shell: wp for-monitor 1 desktop/dark -> %d\n",
         td_wallpapers_for_monitor(ws, 1, TD_WALLPAPER_DESKTOP,
                                   TD_WALLPAPER_DARK));

  /* Animated wallpapers are capped at the decode limit; stills are not. */
  int bad = td_wallpapers_add(ws, "too-big", "/w/big.webm", TD_WALLPAPER_DESKTOP,
                              TD_WALLPAPER_DARK, TD_WALLPAPER_ANIMATED, 1920,
                              1080);
  printf("td-shell: wp add animated 1920x1080 rc=%d\n", bad);
  printf("td-shell: wp limit animated 1280x720 -> %d\n",
         td_wallpaper_within_decode_limit(TD_WALLPAPER_ANIMATED, 1280, 720));
  printf("td-shell: wp limit animated 1280x721 -> %d\n",
         td_wallpaper_within_decode_limit(TD_WALLPAPER_ANIMATED, 1280, 721));
  printf("td-shell: wp limit still 3840x2160 -> %d\n",
         td_wallpaper_within_decode_limit(TD_WALLPAPER_STILL, 3840, 2160));

  td_wallpapers_destroy(ws);
  return 0;
}

/* --transition: sample the workspace-switch animation clock at fixed times. */
static void trans_sample(td_transition *t, uint64_t now_ns, int32_t width) {
  int kind = td_transition_kind_of(t);
  uint32_t pm = 0;
  int anim = td_transition_progress(t, now_ns, &pm);
  int32_t ox = 0;
  int32_t ix = 0;
  td_transition_slide_offsets((td_transition_kind)kind, pm, width, &ox, &ix);
  uint8_t oa = 0;
  uint8_t ia = 0;
  td_transition_fade_alphas(pm, &oa, &ia);
  printf("td-shell: transition t=%llu kind=%d anim=%d permille=%u "
         "x_out=%d x_in=%d a_out=%u a_in=%u\n",
         (unsigned long long)now_ns, kind, anim, pm, ox, ix, oa, ia);
}

static int transition_demo(void) {
  td_transition *t = td_transition_create();
  if (t == NULL) {
    fprintf(stderr, "td-shell: cannot create transition\n");
    return 1;
  }

  /* Horizontal slide: 200 ms, incoming enters from the right. */
  if (td_transition_start(t, TD_TRANSITION_SLIDE_LEFT, 0, 200000000) != TD_OK) {
    fprintf(stderr, "td-shell: cannot start slide transition\n");
    td_transition_destroy(t);
    return 1;
  }
  printf("td-shell: transition start kind=%d dur=200000000 active=%d\n",
         td_transition_kind_of(t), td_transition_active(t));
  trans_sample(t, 0, 1920);
  trans_sample(t, 50000000, 1920);
  trans_sample(t, 100000000, 1920);
  trans_sample(t, 200000000, 1920); /* finishes here */
  printf("td-shell: transition after-finish kind=%d active=%d\n",
         td_transition_kind_of(t), td_transition_active(t));

  /* Cross-fade: 200 ms starting at t=1 s. */
  (void)td_transition_start(t, TD_TRANSITION_FADE, 1000000000ULL, 200000000);
  trans_sample(t, 1100000000ULL, 1920); /* permille 500 */
  trans_sample(t, 1200000000ULL, 1920); /* finishes */

  /* A started transition can be stopped immediately. */
  (void)td_transition_start(t, TD_TRANSITION_SLIDE_RIGHT, 2000000000ULL,
                            200000000);
  printf("td-shell: transition before-stop kind=%d active=%d\n",
         td_transition_kind_of(t), td_transition_active(t));
  (void)td_transition_stop(t);
  printf("td-shell: transition after-stop kind=%d active=%d\n",
         td_transition_kind_of(t), td_transition_active(t));

  td_transition_destroy(t);
  return 0;
}

/* --decor: print the default decoration style and its pure geometry/hit-tests. */
static const char *decor_part_name(td_decor_part p) {
  switch (p) {
  case TD_DECOR_NONE:
    return "none";
  case TD_DECOR_CONTENT:
    return "content";
  case TD_DECOR_TITLE:
    return "title";
  case TD_DECOR_BORDER:
    return "border";
  case TD_DECOR_CLOSE:
    return "close";
  case TD_DECOR_MAXIMIZE:
    return "maximize";
  case TD_DECOR_MINIMIZE:
    return "minimize";
  default:
    return "?";
  }
}

static int decor_demo(void) {
  td_decor_style st = td_decor_default_style();
  printf("td-shell: decor default border=%d title=%d button=%d valid=%d\n",
         st.border, st.title_height, st.button,
         td_decor_style_valid(&st) == TD_OK ? 1 : 0);

  td_rect frame = {100, 50, 800, 600};
  td_rect content;
  if (td_decor_content_rect(&st, frame, &content) == TD_OK) {
    printf("td-shell: decor content x=%d y=%d w=%d h=%d\n", content.x,
           content.y, content.w, content.h);
  }
  td_rect back;
  if (td_decor_frame_rect(&st, content, &back) == TD_OK) {
    printf("td-shell: decor frame x=%d y=%d w=%d h=%d\n", back.x, back.y,
           back.w, back.h);
  }

  static const struct {
    td_decor_part part;
    const char *name;
  } btns[3] = {{TD_DECOR_CLOSE, "close"},
               {TD_DECOR_MAXIMIZE, "maximize"},
               {TD_DECOR_MINIMIZE, "minimize"}};
  for (int i = 0; i < 3; i++) {
    td_rect br;
    if (td_decor_button_rect(&st, frame, btns[i].part, &br) == TD_OK) {
      printf("td-shell: decor button %s x=%d y=%d w=%d h=%d\n", btns[i].name,
             br.x, br.y, br.w, br.h);
    }
  }

  static const struct {
    int32_t x, y;
  } hits[5] = {{110, 60}, {110, 100}, {889, 64}, {100, 640}, {0, 0}};
  for (int i = 0; i < 5; i++) {
    td_decor_part p = td_decor_hit(&st, frame, hits[i].x, hits[i].y);
    printf("td-shell: decor hit %d,%d -> %s\n", hits[i].x, hits[i].y,
           decor_part_name(p));
  }

  /* A frame too narrow for three buttons hides them (TD_ERR_NOTFOUND). */
  td_rect narrow = {0, 0, 50, 40};
  td_rect dummy;
  printf("td-shell: decor narrow buttons rc=%d\n",
         td_decor_button_rect(&st, narrow, TD_DECOR_CLOSE, &dummy));

  /* A button taller than the title bar is invalid. */
  td_decor_style bad = {1, 28, 40};
  printf("td-shell: decor invalid button-in-title rc=%d\n",
         td_decor_style_valid(&bad));
  return 0;
}

/* --grid: lay out the app grid and hit-test cells. */
static int grid_demo(void) {
  td_grid *g = td_grid_create();
  if (g == NULL) {
    fprintf(stderr, "td-shell: cannot create grid\n");
    return 1;
  }
  (void)td_grid_set_area(g, 0, 0, 1000, 700);
  (void)td_grid_set_cell(g, 100, 120, 20);
  (void)td_grid_set_count(g, 12);
  printf("td-shell: grid count=%d columns=%d rows=%d\n", td_grid_count(g),
         td_grid_columns(g), td_grid_rows(g));

  static const uint32_t cells[4] = {0, 1, 5, 8};
  for (int k = 0; k < 4; k++) {
    td_rect r;
    if (td_grid_cell_rect(g, cells[k], &r) == TD_OK) {
      printf("td-shell: grid cell %u x=%d y=%d w=%d h=%d\n", cells[k], r.x, r.y,
             r.w, r.h);
    }
  }

  printf("td-shell: grid hit 35,225 -> %d\n", td_grid_hit(g, 35, 225));
  printf("td-shell: grid hit 150,220 -> %d\n", td_grid_hit(g, 150, 220));
  printf("td-shell: grid hit 130,260 -> %d\n", td_grid_hit(g, 130, 260));
  printf("td-shell: grid hit 10,10 -> %d\n", td_grid_hit(g, 10, 10));

  /* A cell wider than the area still yields one column. */
  (void)td_grid_set_area(g, 0, 0, 50, 700);
  printf("td-shell: grid narrow columns=%d\n", td_grid_columns(g));

  td_grid_destroy(g);
  return 0;
}

/* --frame-clock: run the vsync frame-pacing clock over an injected time base. */
static int frame_clock_demo(void) {
  printf("td-shell: frame interval hz60=%llu\n",
         (unsigned long long)td_frame_clock_interval_from_hz(60));

  td_frame_clock *fc = td_frame_clock_create(td_frame_clock_interval_from_hz(60));
  if (fc == NULL) {
    fprintf(stderr, "td-shell: cannot create frame clock\n");
    return 1;
  }
  (void)td_frame_clock_start(fc, 0);
  printf("td-shell: frame start deadline=%llu\n",
         (unsigned long long)td_frame_clock_deadline(fc));

  /* Too early: wait. */
  printf("td-shell: frame draw t=0 damage=1 -> %d\n",
         td_frame_clock_should_draw(fc, 0, 1));

  /* Due with damage: draw, then present (deadline moves one interval on). */
  printf("td-shell: frame draw t=16666666 damage=1 -> %d\n",
         td_frame_clock_should_draw(fc, 16666666ull, 1));
  (void)td_frame_clock_present(fc, 16666666ull);
  printf("td-shell: frame present t=16666666 deadline=%llu presented=%llu\n",
         (unsigned long long)td_frame_clock_deadline(fc),
         (unsigned long long)td_frame_clock_presented(fc));

  /* Due with no damage: skip idle deadlines and advance past `now`. */
  int idle = td_frame_clock_should_draw(fc, 33333332ull, 0);
  printf("td-shell: frame draw t=33333332 damage=0 -> %d skipped=%llu "
         "deadline=%llu\n",
         idle, (unsigned long long)td_frame_clock_skipped(fc),
         (unsigned long long)td_frame_clock_deadline(fc));

  /* After a long stall, one present re-bases the deadline (no catch-up). */
  printf("td-shell: frame draw t=133333328 damage=1 -> %d\n",
         td_frame_clock_should_draw(fc, 133333328ull, 1));
  (void)td_frame_clock_present(fc, 133333328ull);
  printf("td-shell: frame present t=133333328 deadline=%llu presented=%llu\n",
         (unsigned long long)td_frame_clock_deadline(fc),
         (unsigned long long)td_frame_clock_presented(fc));

  printf("td-shell: frame totals presented=%llu skipped=%llu\n",
         (unsigned long long)td_frame_clock_presented(fc),
         (unsigned long long)td_frame_clock_skipped(fc));

  td_frame_clock_destroy(fc);
  return 0;
}

/* --controls: drive the button/toggle/slider/list widget models. */
static int controls_demo(void) {
  /* Button: normal → hover → press → release(activate) → disable. */
  td_button *b = td_button_create();
  if (b == NULL) {
    fprintf(stderr, "td-shell: cannot create button\n");
    return 1;
  }
  (void)td_button_set_rect(b, 10, 10, 100, 40);
  printf("td-shell: controls button normal state=%d enabled=%d\n",
         (int)td_button_state_of(b), td_button_enabled(b));
  (void)td_button_set_hover(b, 1);
  printf("td-shell: controls button hover state=%d\n",
         (int)td_button_state_of(b));
  (void)td_button_press(b, 50, 30);
  printf("td-shell: controls button press state=%d\n",
         (int)td_button_state_of(b));
  int act_in = td_button_release(b, 50, 30);
  printf("td-shell: controls button release inside activated=%d state=%d\n",
         act_in, (int)td_button_state_of(b));
  (void)td_button_press(b, 50, 30);
  int act_out = td_button_release(b, 200, 200);
  printf("td-shell: controls button release outside activated=%d state=%d\n",
         act_out, (int)td_button_state_of(b));
  (void)td_button_set_enabled(b, 0);
  (void)td_button_press(b, 50, 30);
  printf("td-shell: controls button disabled state=%d enabled=%d\n",
         (int)td_button_state_of(b), td_button_enabled(b));
  td_button_destroy(b);

  /* Toggle: half-open hit-testing, click flips, click outside is a no-op. */
  td_toggle *t = td_toggle_create();
  (void)td_toggle_set_rect(t, 0, 0, 60, 30);
  printf("td-shell: controls toggle on=%d hit-inside=%d hit-edge=%d\n",
         td_toggle_on(t), td_toggle_hit(t, 30, 15), td_toggle_hit(t, 60, 15));
  printf("td-shell: controls toggle click1 on=%d\n", td_toggle_click(t, 30, 15));
  printf("td-shell: controls toggle click2 on=%d\n", td_toggle_click(t, 30, 15));
  printf("td-shell: controls toggle click-outside on=%d\n",
         td_toggle_click(t, 100, 100));
  td_toggle_destroy(t);

  /* Slider: value clamps to 0..100, map x→value, thumb travels in w - 12. */
  td_slider *s = td_slider_create();
  (void)td_slider_set_rect(s, 0, 0, 200, 20);
  (void)td_slider_set_value(s, 200);
  printf("td-shell: controls slider clamp200 -> %d\n", td_slider_value(s));
  (void)td_slider_set_value(s, 40);
  printf("td-shell: controls slider value=%d\n", td_slider_value(s));
  printf("td-shell: controls slider value_at 0/100/200 -> %d/%d/%d\n",
         td_slider_value_at(s, 0), td_slider_value_at(s, 100),
         td_slider_value_at(s, 200));
  printf("td-shell: controls slider set_from_x 150 -> %d\n",
         td_slider_set_from_x(s, 150));
  td_rect thumb;
  (void)td_slider_thumb_rect(s, &thumb);
  printf("td-shell: controls slider thumb x=%d w=%d\n", thumb.x, thumb.w);
  printf("td-shell: controls slider hit 10,10 -> %d\n",
         td_slider_hit(s, 10, 10));
  td_slider_destroy(s);

  /* List: visible rows and clipped row rects. */
  td_list *l = td_list_create();
  (void)td_list_set_rect(l, 0, 0, 300, 100);
  (void)td_list_set_rows(l, 10, 30);
  printf("td-shell: controls list rows=%u row_h=%d visible=%d\n",
         td_list_rows(l), td_list_row_h(l), td_list_visible_rows(l));
  td_rect r0;
  td_rect r3;
  (void)td_list_row_rect(l, 0, &r0);
  (void)td_list_row_rect(l, 3, &r3);
  printf("td-shell: controls list row0 x=%d y=%d w=%d h=%d\n", r0.x, r0.y, r0.w,
         r0.h);
  printf("td-shell: controls list row3 x=%d y=%d w=%d h=%d\n", r3.x, r3.y, r3.w,
         r3.h);
  td_rect r4;
  printf("td-shell: controls list row4 -> %d\n", td_list_row_rect(l, 4, &r4));
  td_list_destroy(l);
  return 0;
}

/* --monitors: drive the monitor-layout model (add/get/find/route/re-add/remove). */
static void monitor_print(const char *tag, const td_monitor_info *m) {
  printf("td-shell: monitors %s id=%u x=%d y=%d w=%d h=%d scale=%u\n", tag, m->id,
         m->geometry.x, m->geometry.y, m->geometry.w, m->geometry.h, m->scale);
}

static int monitors_demo(void) {
  td_monitor_set *s = td_monitor_set_create();
  if (s == NULL) {
    fprintf(stderr, "td-shell: cannot create monitor set\n");
    return 1;
  }
  (void)td_monitor_add(s, 1, 0, 0, 1920, 1080, 1);
  (void)td_monitor_add(s, 2, 1920, 0, 2560, 1440, 1);
  printf("td-shell: monitors count=%d\n", td_monitor_count(s));

  td_monitor_info m;
  if (td_monitor_get(s, 0, &m) == TD_OK) {
    monitor_print("get0", &m);
  }
  if (td_monitor_get(s, 1, &m) == TD_OK) {
    monitor_print("get1", &m);
  }
  if (td_monitor_find(s, 2, &m) == TD_OK) {
    monitor_print("find2", &m);
  }
  printf("td-shell: monitors find99 -> %d\n", td_monitor_find(s, 99, &m));

  /* Route points to the owning monitor. */
  td_monitor_info hit;
  if (td_monitor_at(s, 100, 100, &hit) == TD_OK) {
    printf("td-shell: monitors at 100,100 -> id=%u\n", hit.id);
  }
  if (td_monitor_at(s, 2000, 100, &hit) == TD_OK) {
    printf("td-shell: monitors at 2000,100 -> id=%u\n", hit.id);
  }
  printf("td-shell: monitors at 5000,5000 -> %d\n",
         td_monitor_at(s, 5000, 5000, &hit));

  /* Global → local per monitor. */
  int32_t lx = 0;
  int32_t ly = 0;
  td_monitor_info m1;
  td_monitor_info m2;
  (void)td_monitor_find(s, 1, &m1);
  (void)td_monitor_find(s, 2, &m2);
  (void)td_monitor_to_local(&m1, 100, 200, &lx, &ly);
  printf("td-shell: monitors to_local id=1 100,200 -> %d,%d\n", lx, ly);
  (void)td_monitor_to_local(&m2, 2000, 300, &lx, &ly);
  printf("td-shell: monitors to_local id=2 2000,300 -> %d,%d\n", lx, ly);

  /* A re-add of a known id updates in place (hotplug re-enumeration). */
  (void)td_monitor_add(s, 1, 0, 0, 1280, 720, 2);
  printf("td-shell: monitors re-add count=%d\n", td_monitor_count(s));
  if (td_monitor_get(s, 0, &m) == TD_OK) {
    monitor_print("get0", &m);
  }

  (void)td_monitor_remove(s, 1);
  printf("td-shell: monitors remove1 count=%d\n", td_monitor_count(s));
  printf("td-shell: monitors remove1-again -> %d\n", td_monitor_remove(s, 1));
  printf("td-shell: monitors add bad-scale -> %d\n",
         td_monitor_add(s, 3, 0, 0, 800, 600, 0));

  td_monitor_set_destroy(s);
  return 0;
}

/* --entry: text-entry model (UTF-8-safe editing) + Super-tap detection. */
static int entry_demo(void) {
  td_entry *e = td_entry_create();
  if (e == NULL) {
    fprintf(stderr, "td-shell: cannot create entry\n");
    return 1;
  }
  (void)td_entry_set_rect(e, 10, 10, 200, 30);
  (void)td_entry_set_focus(e, 1);

  (void)td_entry_insert(e, "abc");
  printf("td-shell: entry insert text=%s bytes=%d cps=%d caret=%d\n",
         td_entry_text(e), td_entry_length(e), td_entry_codepoints(e),
         td_entry_caret(e));

  /* Insert a 2-byte é at caret 1; byte length grows by 2, cps by 1. */
  (void)td_entry_set_caret(e, 1);
  (void)td_entry_insert(e, "\xC3\xA9");
  printf("td-shell: entry insert-mb bytes=%d cps=%d caret=%d\n",
         td_entry_length(e), td_entry_codepoints(e), td_entry_caret(e));

  /* Backspace removes the whole é (never splits it); caret lands before "bc". */
  (void)td_entry_backspace(e);
  printf("td-shell: entry backspace text=%s bytes=%d cps=%d caret=%d\n",
         td_entry_text(e), td_entry_length(e), td_entry_codepoints(e),
         td_entry_caret(e));

  /* Delete the char after the caret ("b"). */
  (void)td_entry_delete(e);
  printf("td-shell: entry delete text=%s bytes=%d cps=%d caret=%d\n",
         td_entry_text(e), td_entry_length(e), td_entry_codepoints(e),
         td_entry_caret(e));

  (void)td_entry_move_caret(e, 1);
  printf("td-shell: entry move+1 caret=%d\n", td_entry_caret(e));

  char buf[64];
  (void)td_entry_set_password(e, 1);
  (void)td_entry_display(e, buf, sizeof(buf));
  printf("td-shell: entry password display=%s is_password=%d\n", buf,
         td_entry_is_password(e));
  (void)td_entry_set_password(e, 0);
  (void)td_entry_display(e, buf, sizeof(buf));
  printf("td-shell: entry plain display=%s is_password=%d\n", buf,
         td_entry_is_password(e));

  (void)td_entry_clear(e);
  printf("td-shell: entry clear text=%s bytes=%d cps=%d caret=%d\n",
         td_entry_text(e), td_entry_length(e), td_entry_codepoints(e),
         td_entry_caret(e));

  printf("td-shell: entry hit 20,20 -> %d\n", td_entry_hit(e, 20, 20));
  printf("td-shell: entry hit 0,0 -> %d\n", td_entry_hit(e, 0, 0));

  td_entry_destroy(e);

  /* Super-tap: a clean press/release is a tap; another key while held cancels. */
  td_super_tap *t = td_super_tap_create();
  (void)td_super_tap_press(t, 1000);
  int tap = td_super_tap_release(t, 1000);
  printf("td-shell: supertap clean tap=%d active=%d\n", tap,
         td_super_tap_active(t));
  (void)td_super_tap_press(t, 2000);
  (void)td_super_tap_other(t);
  tap = td_super_tap_release(t, 2000);
  printf("td-shell: supertap cancelled tap=%d\n", tap);
  td_super_tap_destroy(t);
  return 0;
}

/* --screenshot: drive the screenshot UI state (full/region, drag, name). */
static int screenshot_demo(void) {
  td_screenshot *s = td_screenshot_create();
  if (s == NULL) {
    fprintf(stderr, "td-shell: cannot create screenshot state\n");
    return 1;
  }
  td_rect r;

  /* Full-screen capture: the rect is the whole screen, and a region-drag is
   * ignored while in full mode. */
  (void)td_screenshot_begin(s, 1920, 1080, TD_SHOT_FULL);
  (void)td_screenshot_rect(s, &r);
  printf("td-shell: screenshot begin full active=%d mode=%d rect=%d,%d,%d,%d\n",
         td_screenshot_active(s), (int)td_screenshot_mode(s), r.x, r.y, r.w,
         r.h);
  (void)td_screenshot_drag(s, 100, 200, 500, 600);
  (void)td_screenshot_rect(s, &r);
  printf("td-shell: screenshot drag-in-full rect=%d,%d,%d,%d\n", r.x, r.y, r.w,
         r.h);
  int c1 = td_screenshot_confirm(s);
  printf("td-shell: screenshot confirm rc=%d active=%d\n", c1,
         td_screenshot_active(s));

  /* Region capture: drag selects a rect, reversed drag is normalised, and an
   * out-of-bounds drag clamps to the screen. */
  (void)td_screenshot_begin(s, 1920, 1080, TD_SHOT_REGION);
  (void)td_screenshot_rect(s, &r);
  printf("td-shell: screenshot begin region active=%d mode=%d rect=%d,%d,%d,%d\n",
         td_screenshot_active(s), (int)td_screenshot_mode(s), r.x, r.y, r.w,
         r.h);
  (void)td_screenshot_drag(s, 100, 200, 500, 600);
  (void)td_screenshot_rect(s, &r);
  printf("td-shell: screenshot drag 100,200,500,600 rect=%d,%d,%d,%d\n", r.x,
         r.y, r.w, r.h);
  (void)td_screenshot_drag(s, 500, 600, 100, 200);
  (void)td_screenshot_rect(s, &r);
  printf("td-shell: screenshot drag-rev rect=%d,%d,%d,%d\n", r.x, r.y, r.w,
         r.h);
  (void)td_screenshot_drag(s, -50, -50, 3000, 3000);
  (void)td_screenshot_rect(s, &r);
  printf("td-shell: screenshot drag-clamp rect=%d,%d,%d,%d\n", r.x, r.y, r.w,
         r.h);

  /* An empty selection cannot be confirmed (stays active to be fixed). */
  (void)td_screenshot_drag(s, 100, 100, 100, 100);
  int c2 = td_screenshot_confirm(s);
  printf("td-shell: screenshot empty confirm rc=%d active=%d\n", c2,
         td_screenshot_active(s));
  int cx = td_screenshot_cancel(s);
  printf("td-shell: screenshot cancel rc=%d active=%d\n", cx,
         td_screenshot_active(s));

  char name[128];
  (void)td_screenshot_default_name(0, name, sizeof(name));
  printf("td-shell: screenshot name=%s\n", name);

  td_screenshot_destroy(s);
  return 0;
}

/* --keymap: default bindings, unbound chord, then a parsed custom config. */
static void keymap_print(const td_keymap *m, const char *label, const char *chord,
                         uint32_t mods, uint16_t keycode) {
  td_action a = td_keymap_lookup(m, mods, keycode);
  const char *name = td_action_name(a);
  printf("td-shell: keymap %s %s -> %s\n", label, chord,
         name != NULL ? name : "?");
}

static int keymap_demo(void) {
  td_keymap *m = td_keymap_default();
  if (m == NULL) {
    fprintf(stderr, "td-shell: cannot create default keymap\n");
    return 1;
  }
  printf("td-shell: keymap default count=%llu\n",
         (unsigned long long)td_keymap_count(m));
  keymap_print(m, "default", "super+a", TD_MOD_SUPER, TD_KEY_A);
  keymap_print(m, "default", "super+c", TD_MOD_SUPER, TD_KEY_C);
  keymap_print(m, "default", "super+l", TD_MOD_SUPER, TD_KEY_L);
  keymap_print(m, "default", "print", TD_MOD_NONE, TD_KEY_PRINT);
  keymap_print(m, "default", "super+pgup", TD_MOD_SUPER, TD_KEY_PGUP);
  keymap_print(m, "default", "super+pgdn", TD_MOD_SUPER, TD_KEY_PGDN);
  keymap_print(m, "default", "super+b", TD_MOD_SUPER, 48);

  /* Rebuild from a config-style text (evdev "t" = 20). */
  static const char k_custom[] = "super+a = control-center\n"
                                 "ctrl+alt+t = launch-tmc\n"
                                 "print = screenshot\n";
  if (td_keymap_parse(m, k_custom, strlen(k_custom)) != TD_OK) {
    fprintf(stderr, "td-shell: cannot parse custom keymap\n");
    td_keymap_destroy(m);
    return 1;
  }
  printf("td-shell: keymap custom count=%llu\n",
         (unsigned long long)td_keymap_count(m));
  keymap_print(m, "custom", "super+a", TD_MOD_SUPER, TD_KEY_A);
  keymap_print(m, "custom", "ctrl+alt+t", TD_MOD_CTRL | TD_MOD_ALT, 20);
  keymap_print(m, "custom", "print", TD_MOD_NONE, TD_KEY_PRINT);
  keymap_print(m, "custom", "super+c", TD_MOD_SUPER, TD_KEY_C);

  /* A malformed line (no '=') is rejected, leaving the map untouched. */
  static const char k_bad[] = "bogus line\n";
  printf("td-shell: keymap bad rc=%d\n",
         td_keymap_parse(m, k_bad, strlen(k_bad)));

  td_keymap_destroy(m);
  return 0;
}

/* --workspace: drive the workspace-set model over a scene. */
static void ws_print_visible(const char *tag, const td_scene_node *n) {
  td_scene_node_info info;
  if (td_scene_node_get_info(n, &info) == TD_OK) {
    printf("td-shell: workspace %s visible=%d\n", tag, info.visible);
  }
}

static int workspace_demo(void) {
  td_scene *scene = td_scene_create();
  td_workspace_set *ws = td_workspace_set_create(2);
  if (scene == NULL || ws == NULL) {
    fprintf(stderr, "td-shell: cannot create scene/workspace set\n");
    td_scene_destroy(scene);
    td_workspace_set_destroy(ws);
    return 1;
  }
  printf("td-shell: workspace count=%d active=%d\n", td_workspace_count(ws),
         td_workspace_active(ws));

  td_scene_node *a = td_scene_add(scene, TD_LAYER_NORMAL);
  td_scene_node *b = td_scene_add(scene, TD_LAYER_NORMAL);
  td_scene_node *c = td_scene_add(scene, TD_LAYER_NORMAL);

  /* Two nodes in workspace 0 (the active one), one in workspace 1. */
  (void)td_workspace_assign(ws, 0, a);
  (void)td_workspace_assign(ws, 0, b);
  (void)td_workspace_assign(ws, 1, c);
  printf("td-shell: workspace ws0=%llu ws1=%llu\n",
         (unsigned long long)td_workspace_node_count(ws, 0),
         (unsigned long long)td_workspace_node_count(ws, 1));
  printf("td-shell: workspace of a=%d b=%d c=%d\n", td_workspace_of(ws, a),
         td_workspace_of(ws, b), td_workspace_of(ws, c));
  ws_print_visible("a(before)", a);
  ws_print_visible("c(before)", c);

  /* Switching to workspace 1 hides workspace 0's nodes and shows its own. */
  (void)td_workspace_switch(ws, 1);
  printf("td-shell: workspace switch1 active=%d\n", td_workspace_active(ws));
  ws_print_visible("a(after)", a);
  ws_print_visible("c(after)", c);

  /* Re-assign a node out of workspace 0 into workspace 1 (now active). */
  (void)td_workspace_assign(ws, 1, a);
  printf("td-shell: workspace ws0=%llu ws1=%llu\n",
         (unsigned long long)td_workspace_node_count(ws, 0),
         (unsigned long long)td_workspace_node_count(ws, 1));
  printf("td-shell: workspace of a=%d\n", td_workspace_of(ws, a));

  /* Unassign; a second unassign is NOTFOUND. */
  printf("td-shell: workspace unassign a=%d\n", td_workspace_unassign(ws, a));
  printf("td-shell: workspace unassign a-again=%d\n",
         td_workspace_unassign(ws, a));

  /* Switching to the active workspace is a no-op; bad index is invalid. */
  printf("td-shell: workspace switch1-again=%d\n", td_workspace_switch(ws, 1));
  printf("td-shell: workspace switch9=%d\n", td_workspace_switch(ws, 9));

  td_workspace_set_destroy(ws);
  td_scene_destroy(scene);
  return 0;
}

/* --keygrab: keyboard-grab model (begin/route/end, serial-keyed, error paths). */
static int keygrab_demo(void) {
  td_scene *scene = td_scene_create();
  td_keygrab *g = td_keygrab_create();
  if (scene == NULL || g == NULL) {
    fprintf(stderr, "td-shell: cannot create scene/keygrab\n");
    td_scene_destroy(scene);
    td_keygrab_destroy(g);
    return 1;
  }
  td_scene_node *win = td_scene_add(scene, TD_LAYER_NORMAL);
  td_scene_node *menu = td_scene_add(scene, TD_LAYER_OVERLAY);

  printf("td-shell: keygrab begin active=%d owner-null=%d serial=%u\n",
         td_keygrab_active(g), td_keygrab_owner(g) == NULL,
         td_keygrab_serial(g));
  printf("td-shell: keygrab route-before-focused=%d\n",
         td_keygrab_route(g, win) == win);

  /* Begin a grab owned by the menu, keyed by serial 5. */
  int rc_begin = td_keygrab_begin(g, menu, 5);
  printf("td-shell: keygrab begin rc=%d active=%d serial=%u owner-is-menu=%d\n",
         rc_begin, td_keygrab_active(g), td_keygrab_serial(g),
         td_keygrab_owner(g) == menu);
  printf("td-shell: keygrab route-during-owner=%d\n",
         td_keygrab_route(g, win) == menu);

  /* A stale end (wrong serial) must not drop the current grab. */
  int rc_stale = td_keygrab_end(g, 4);
  printf("td-shell: keygrab end-stale rc=%d active=%d\n", rc_stale,
         td_keygrab_active(g));

  /* The matching end clears it; a second end is NOTFOUND. */
  int rc_end = td_keygrab_end(g, 5);
  printf("td-shell: keygrab end rc=%d active=%d owner-null=%d\n", rc_end,
         td_keygrab_active(g), td_keygrab_owner(g) == NULL);
  printf("td-shell: keygrab end-again rc=%d\n", td_keygrab_end(g, 5));

  /* With no grab, routing falls back to the focused window. */
  printf("td-shell: keygrab route-after-focused=%d\n",
         td_keygrab_route(g, win) == win);

  td_keygrab_destroy(g);
  td_scene_destroy(scene);
  return 0;
}

/* --cursor: cursor state + shape->glyph theme + hide-on-typing auto-hide. */
static int cursor_demo(void) {
  /* Two tightly-packed 2x2 ARGB8888 glyphs (stride 0 = width*4). */
  static const uint8_t k_pixels[16] = {
      0xff, 0x00, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff,
      0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
  };
  td_texture *tex_ptr = td_texture_create_shm(2, 2, k_pixels, 0, 0);
  td_texture *tex_txt = td_texture_create_shm(2, 2, k_pixels, 0, 0);
  td_cursor *c = td_cursor_create();
  td_cursor_theme *th = td_cursor_theme_create();
  if (tex_ptr == NULL || tex_txt == NULL || c == NULL || th == NULL) {
    fprintf(stderr, "td-shell: cannot create cursor/texture/theme\n");
    td_cursor_destroy(c);
    td_cursor_theme_destroy(th);
    td_texture_destroy(tex_ptr);
    td_texture_destroy(tex_txt);
    return 1;
  }

  td_rect r;
  printf("td-shell: cursor fresh visible=%d shape=%s texture-null=%d\n",
         td_cursor_is_visible(c), td_cursor_shape_name(td_cursor_shape_of(c)),
         td_cursor_texture(c) == NULL);
  printf("td-shell: cursor rect-no-texture=%d\n", td_cursor_rect(c, &r));

  /* Register two glyphs (pointer hotspot 1,1; text hotspot 0,0). */
  int sp = td_cursor_theme_set(th, TD_CURSOR_POINTER, tex_ptr, 1, 1);
  int st = td_cursor_theme_set(th, TD_CURSOR_TEXT, tex_txt, 0, 0);
  printf("td-shell: cursor theme set-pointer=%d set-text=%d count=%d\n", sp, st,
         td_cursor_theme_count(th));

  const td_texture *got = NULL;
  int32_t hx = -1;
  int32_t hy = -1;
  int lk = td_cursor_theme_lookup(th, TD_CURSOR_POINTER, &got, &hx, &hy);
  printf("td-shell: cursor lookup pointer rc=%d tex-nonnull=%d hx=%d hy=%d\n", lk,
         got != NULL, hx, hy);
  printf("td-shell: cursor lookup grab rc=%d\n",
         td_cursor_theme_lookup(th, TD_CURSOR_GRAB, &got, &hx, &hy));

  /* Apply the pointer glyph, then a position; rect = pos - hotspot, sized 2x2. */
  (void)td_cursor_set_shape(c, TD_CURSOR_POINTER);
  int ap = td_cursor_apply_theme(c, th);
  printf("td-shell: cursor apply pointer rc=%d tex-is-pointer=%d\n", ap,
         td_cursor_texture(c) == tex_ptr);
  (void)td_cursor_set_position(c, 100, 200);
  int rr = td_cursor_rect(c, &r);
  printf("td-shell: cursor rect rc=%d pos=100,200 rect=%d,%d,%d,%d\n", rr, r.x,
         r.y, r.w, r.h);

  /* A shape with no glyph cannot be applied. */
  (void)td_cursor_set_shape(c, TD_CURSOR_GRAB);
  printf("td-shell: cursor apply grab rc=%d\n", td_cursor_apply_theme(c, th));

  printf("td-shell: cursor shape-name pointer=%s valid(count)=%d\n",
         td_cursor_shape_name(TD_CURSOR_POINTER),
         td_cursor_shape_valid(TD_CURSOR_SHAPE_COUNT));

  /* Hide-on-typing: activity shows + arms; the cursor hides after the delay. */
  (void)td_cursor_set_hide_delay(c, 1000);
  printf("td-shell: cursor hide-delay=%llu\n",
         (unsigned long long)td_cursor_hide_delay(c));
  (void)td_cursor_activity(c, 0);
  printf("td-shell: cursor activity visible=%d\n", td_cursor_is_visible(c));
  (void)td_cursor_tick(c, 500);
  printf("td-shell: cursor tick500 visible=%d\n", td_cursor_is_visible(c));
  (void)td_cursor_tick(c, 1000);
  printf("td-shell: cursor tick1000 hidden=%d visible=%d\n",
         td_cursor_is_hidden(c), td_cursor_is_visible(c));
  (void)td_cursor_activity(c, 2000);
  printf("td-shell: cursor activity2 visible=%d\n", td_cursor_is_visible(c));
  (void)td_cursor_set_hide_delay(c, 0);
  printf("td-shell: cursor hide-off visible=%d delay=%llu\n",
         td_cursor_is_visible(c), (unsigned long long)td_cursor_hide_delay(c));

  td_cursor_theme_destroy(th);
  td_cursor_destroy(c);
  td_texture_destroy(tex_ptr);
  td_texture_destroy(tex_txt);
  return 0;
}

/* --wm: window-management policy (focus/MRU, maximize/snap, tile, clamps). */
static void wm_print_node(const char *tag, const td_scene_node *n) {
  td_scene_node_info info;
  if (td_scene_node_get_info(n, &info) == TD_OK) {
    printf("td-shell: wm %s geom=%d,%d,%d,%d visible=%d\n", tag, info.x, info.y,
           info.w, info.h, info.visible);
  }
}

static int wm_demo(void) {
  td_scene *scene = td_scene_create();
  td_wm *wm = td_wm_create();
  if (scene == NULL || wm == NULL) {
    fprintf(stderr, "td-shell: cannot create scene/wm\n");
    td_scene_destroy(scene);
    td_wm_destroy(wm);
    return 1;
  }
  td_scene_node *a = td_scene_add(scene, TD_LAYER_NORMAL);
  td_scene_node *b = td_scene_add(scene, TD_LAYER_NORMAL);
  td_scene_node *c = td_scene_add(scene, TD_LAYER_NORMAL);
  (void)td_scene_node_set_geometry(a, 100, 100, 800, 600);
  (void)td_scene_node_set_geometry(b, 300, 300, 600, 400);
  (void)td_scene_node_set_geometry(c, 200, 200, 700, 500);

  td_rect wa;
  (void)td_wm_work_area(wm, &wa);
  printf("td-shell: wm work-area=%d,%d,%d,%d gap=%d\n", wa.x, wa.y, wa.w, wa.h,
         td_wm_gap(wm));

  int m1 = td_wm_manage(wm, a);
  int m2 = td_wm_manage(wm, b);
  int m3 = td_wm_manage(wm, c);
  int m4 = td_wm_manage(wm, a); /* idempotent */
  printf("td-shell: wm manage a=%d b=%d c=%d again=%d count=%llu\n", m1, m2, m3,
         m4, (unsigned long long)td_wm_window_count(wm));

  (void)td_wm_focus(wm, a);
  (void)td_wm_focus(wm, b);
  (void)td_wm_focus(wm, c);
  printf("td-shell: wm focused-c=%d\n", td_wm_focused(wm) == c);
  td_scene_node *fn1 = td_wm_focus_next(wm);
  printf("td-shell: wm focus-next1=b %d stack=%llu\n", fn1 == b,
         (unsigned long long)td_wm_stack_count(wm));
  td_scene_node *fn2 = td_wm_focus_next(wm);
  printf("td-shell: wm focus-next2=a %d\n", fn2 == a);

  (void)td_wm_set_gap(wm, 10);
  (void)td_wm_set_reserve(wm, TD_WM_EDGE_TOP, 32);
  printf("td-shell: wm gap=%d reserve-top=%d\n", td_wm_gap(wm),
         td_wm_reserve(wm, TD_WM_EDGE_TOP));

  int mx = td_wm_maximize(wm, c);
  printf("td-shell: wm maximize rc=%d snap=%d is-max=%d\n", mx,
         (int)td_wm_snap_state(wm, c), td_wm_is_maximized(wm, c));
  wm_print_node("max(c)", c);

  (void)td_wm_snap_to(wm, c, TD_WM_SNAP_LEFT);
  wm_print_node("snap-left(c)", c);
  (void)td_wm_snap_to(wm, c, TD_WM_SNAP_RIGHT);
  wm_print_node("snap-right(c)", c);
  (void)td_wm_restore(wm, c);
  wm_print_node("restore(c)", c);
  printf("td-shell: wm restore snap=%d is-max=%d\n",
         (int)td_wm_snap_state(wm, c), td_wm_is_maximized(wm, c));

  int mn = td_wm_minimize(wm, b);
  printf("td-shell: wm minimize rc=%d is-min=%d stack=%llu\n", mn,
         td_wm_is_minimized(wm, b),
         (unsigned long long)td_wm_stack_count(wm));
  wm_print_node("min(b)", b);
  (void)td_wm_restore(wm, b);
  printf("td-shell: wm unminimize is-min=%d stack=%llu focused-b=%d\n",
         td_wm_is_minimized(wm, b),
         (unsigned long long)td_wm_stack_count(wm), td_wm_focused(wm) == b);

  int mv = td_wm_move(wm, a, 5000, 5000);
  printf("td-shell: wm move-clamp rc=%d\n", mv);
  wm_print_node("move(a)", a);
  int rs = td_wm_resize(wm, a, 5000, 5000);
  printf("td-shell: wm resize-clamp rc=%d\n", rs);
  wm_print_node("resize(a)", a);

  int um1 = td_wm_unmanage(wm, a);
  int um2 = td_wm_unmanage(wm, a);
  printf("td-shell: wm unmanage a=%d again=%d count=%llu\n", um1, um2,
         (unsigned long long)td_wm_window_count(wm));

  int placed = -1;
  int tr = td_wm_tile(wm, 2, &placed);
  printf("td-shell: wm tile rc=%d placed=%d\n", tr, placed);
  wm_print_node("tile(b)", b);
  wm_print_node("tile(c)", c);

  td_wm_destroy(wm);
  td_scene_destroy(scene);
  return 0;
}

/* --switcher: alt-tab switcher over the WM (snapshot, step, commit/cancel). */
static int switcher_demo(void) {
  td_scene *scene = td_scene_create();
  td_wm *wm = td_wm_create();
  if (scene == NULL || wm == NULL) {
    fprintf(stderr, "td-shell: cannot create scene/wm\n");
    td_scene_destroy(scene);
    td_wm_destroy(wm);
    return 1;
  }
  td_scene_node *a = td_scene_add(scene, TD_LAYER_NORMAL);
  td_scene_node *b = td_scene_add(scene, TD_LAYER_NORMAL);
  td_scene_node *c = td_scene_add(scene, TD_LAYER_NORMAL);
  (void)td_wm_manage(wm, a);
  (void)td_wm_manage(wm, b);
  (void)td_wm_manage(wm, c);
  (void)td_wm_focus(wm, a);
  (void)td_wm_focus(wm, b);
  (void)td_wm_focus(wm, c); /* MRU = [c, b, a] */

  td_switcher *s = td_switcher_create(wm);
  if (s == NULL) {
    fprintf(stderr, "td-shell: cannot create switcher\n");
    td_wm_destroy(wm);
    td_scene_destroy(scene);
    return 1;
  }

  printf("td-shell: switcher before active=%d count=%d selection=%d "
         "selected-null=%d\n",
         td_switcher_is_active(s), td_switcher_count(s),
         td_switcher_selection(s), td_switcher_selected(s) == NULL);

  int bg = td_switcher_begin(s);
  printf("td-shell: switcher begin rc=%d active=%d count=%d selection=%d "
         "selected-b=%d\n",
         bg, td_switcher_is_active(s), td_switcher_count(s),
         td_switcher_selection(s), td_switcher_selected(s) == b);

  (void)td_switcher_next(s);
  printf("td-shell: switcher next selection=%d\n", td_switcher_selection(s));
  (void)td_switcher_next(s);
  printf("td-shell: switcher next-wrap selection=%d\n",
         td_switcher_selection(s));
  (void)td_switcher_prev(s);
  printf("td-shell: switcher prev selection=%d\n", td_switcher_selection(s));

  printf("td-shell: switcher at0=c %d at1=b %d at2=a %d\n",
         td_switcher_at(s, 0) == c, td_switcher_at(s, 1) == b,
         td_switcher_at(s, 2) == a);

  /* Commit focuses the selected window (index 2 = a) and ends the session. */
  td_scene_node *cn = td_switcher_commit(s);
  printf("td-shell: switcher commit returns-a %d active=%d count=%d "
         "wm-focused-a=%d\n",
         cn == a, td_switcher_is_active(s), td_switcher_count(s),
         td_wm_focused(wm) == a);

  /* A new session starts on the previously-focused window; cancel leaves focus
   * unchanged. */
  (void)td_switcher_begin(s);
  printf("td-shell: switcher begin2 active=%d selection=%d\n",
         td_switcher_is_active(s), td_switcher_selection(s));
  (void)td_switcher_prev(s);
  printf("td-shell: switcher prev2 selection=%d\n", td_switcher_selection(s));
  td_switcher_cancel(s);
  printf("td-shell: switcher cancel active=%d wm-focused-a=%d\n",
         td_switcher_is_active(s), td_wm_focused(wm) == a);

  /* An empty WM cannot begin a session. */
  td_wm *wm2 = td_wm_create();
  td_switcher *s2 = wm2 != NULL ? td_switcher_create(wm2) : NULL;
  if (s2 != NULL) {
    int eb = td_switcher_begin(s2);
    printf("td-shell: switcher empty-begin rc=%d active=%d\n", eb,
           td_switcher_is_active(s2));
    td_switcher_destroy(s2);
  }
  td_wm_destroy(wm2);

  td_switcher_destroy(s);
  td_wm_destroy(wm);
  td_scene_destroy(scene);
  return 0;
}

/* --grab: interactive pointer grab (move/resize from the press point). */
static void grab_print_geom(const char *tag, const td_scene_node *n) {
  td_scene_node_info info;
  if (td_scene_node_get_info(n, &info) == TD_OK) {
    printf("td-shell: grab %s geom=%d,%d,%d,%d\n", tag, info.x, info.y, info.w,
           info.h);
  }
}

static int grab_demo(void) {
  td_scene *scene = td_scene_create();
  td_wm *wm = td_wm_create();
  if (scene == NULL || wm == NULL) {
    fprintf(stderr, "td-shell: cannot create scene/wm\n");
    td_scene_destroy(scene);
    td_wm_destroy(wm);
    return 1;
  }
  td_scene_node *w = td_scene_add(scene, TD_LAYER_NORMAL);
  (void)td_scene_node_set_geometry(w, 100, 100, 800, 600);
  (void)td_wm_manage(wm, w);

  td_grab *g = td_grab_create(wm);
  if (g == NULL) {
    fprintf(stderr, "td-shell: cannot create grab\n");
    td_wm_destroy(wm);
    td_scene_destroy(scene);
    return 1;
  }

  printf("td-shell: grab before active=%d kind=%d node-null=%d\n",
         td_grab_active(g), td_grab_kind_of(g), td_grab_node(g) == NULL);

  /* Move grab from press point (200,200). */
  int bm = td_grab_begin(g, w, TD_GRAB_MOVE, 200, 200);
  printf("td-shell: grab begin-move rc=%d active=%d kind=%d node-w=%d\n", bm,
         td_grab_active(g), td_grab_kind_of(g), td_grab_node(g) == w);
  int m1 = td_grab_motion(g, 300, 250); /* dx=100 dy=50 */
  printf("td-shell: grab motion1 rc=%d\n", m1);
  grab_print_geom("motion1", w);
  int m2 = td_grab_motion(g, 400, 350); /* dx=200 dy=150 from the press point */
  printf("td-shell: grab motion2 rc=%d\n", m2);
  grab_print_geom("motion2", w);

  int en = td_grab_end(g);
  printf("td-shell: grab end rc=%d active=%d node-null=%d\n", en,
         td_grab_active(g), td_grab_node(g) == NULL);
  printf("td-shell: grab motion-after-end rc=%d\n", td_grab_motion(g, 500, 500));

  /* Resize grab from the same press point. */
  int br = td_grab_begin(g, w, TD_GRAB_RESIZE, 200, 200);
  printf("td-shell: grab begin-resize rc=%d active=%d kind=%d\n", br,
         td_grab_active(g), td_grab_kind_of(g));
  int rm = td_grab_motion(g, 400, 300); /* dw=200 dh=100 */
  printf("td-shell: grab resize-motion rc=%d\n", rm);
  grab_print_geom("resize", w);
  (void)td_grab_end(g);

  /* Errors: unmanaged node is NOTFOUND, bad kind is INVALID. */
  td_scene_node *u = td_scene_add(scene, TD_LAYER_NORMAL);
  printf("td-shell: grab unmanaged-begin rc=%d\n",
         td_grab_begin(g, u, TD_GRAB_MOVE, 0, 0));
  printf("td-shell: grab bad-kind rc=%d\n",
         td_grab_begin(g, w, (td_grab_kind)99, 0, 0));

  td_grab_destroy(g);
  td_wm_destroy(wm);
  td_scene_destroy(scene);
  return 0;
}

/* --osd: volume/brightness OSD model (show/step/tick/hide/delay/levels). */
static int osd_demo(void) {
  td_osd *o = td_osd_create();
  if (o == NULL) {
    fprintf(stderr, "td-shell: cannot create osd\n");
    return 1;
  }

  printf("td-shell: osd before visible=%d kind=%s level=%d vol=%d bright=%d "
         "delay=%llu name-volume=%s\n",
         td_osd_visible(o), td_osd_kind_name(td_osd_kind_of(o)), td_osd_level(o),
         td_osd_level_of(o, TD_OSD_VOLUME),
         td_osd_level_of(o, TD_OSD_BRIGHTNESS),
         (unsigned long long)td_osd_delay(o),
         td_osd_kind_name(TD_OSD_VOLUME));

  int sh = td_osd_show(o, TD_OSD_BRIGHTNESS, 80, 1000);
  printf("td-shell: osd show-brightness rc=%d visible=%d kind=%s level=%d\n", sh,
         td_osd_visible(o), td_osd_kind_name(td_osd_kind_of(o)), td_osd_level(o));

  /* Auto-hide: still visible one nanosecond before the 2s delay, hidden at it. */
  (void)td_osd_tick(o, 2000000999);
  printf("td-shell: osd tick-before visible=%d\n", td_osd_visible(o));
  (void)td_osd_tick(o, 2000001000);
  printf("td-shell: osd tick-after visible=%d\n", td_osd_visible(o));

  /* Stepping clamps at 0 and 100; each step re-shows the OSD. */
  int s1 = td_osd_step(o, TD_OSD_VOLUME, 10, 3000000000);
  printf("td-shell: osd step+10 level=%d visible=%d\n", s1, td_osd_visible(o));
  int s2 = td_osd_step(o, TD_OSD_VOLUME, -100, 3000000000);
  printf("td-shell: osd step-clamp-low level=%d\n", s2);
  int s3 = td_osd_step(o, TD_OSD_VOLUME, 500, 3000000000);
  printf("td-shell: osd step-clamp-high level=%d\n", s3);

  int hd = td_osd_hide(o);
  printf("td-shell: osd hide rc=%d visible=%d\n", hd, td_osd_visible(o));

  /* Per-kind stored levels survive hiding. */
  printf("td-shell: osd levels vol=%d bright=%d\n",
         td_osd_level_of(o, TD_OSD_VOLUME),
         td_osd_level_of(o, TD_OSD_BRIGHTNESS));

  /* A zero delay hides on the very next tick. */
  (void)td_osd_set_delay(o, 0);
  (void)td_osd_show(o, TD_OSD_VOLUME, 80, 5000);
  (void)td_osd_tick(o, 5000);
  printf("td-shell: osd delay0-tick visible=%d\n", td_osd_visible(o));

  /* Kind names + invalid-kind level. */
  printf("td-shell: osd kind-name brightness=%s bad-null=%d\n",
         td_osd_kind_name(TD_OSD_BRIGHTNESS),
         td_osd_kind_name(TD_OSD_KIND_COUNT) == NULL);
  printf("td-shell: osd level-of-bad=%d\n",
         td_osd_level_of(o, TD_OSD_KIND_COUNT));

  td_osd_destroy(o);
  return 0;
}

/* --mpris: MPRIS media-player model + registry (metadata, controls, ticks). */
static int mpris_demo(void) {
  td_mpris_player *p = td_mpris_player_create();
  if (p == NULL) {
    fprintf(stderr, "td-shell: cannot create mpris player\n");
    return 1;
  }

  printf("td-shell: mpris defaults name='%s' status=%s loop=%s shuffle=%d "
         "volume=%d length=%lld position=%lld\n",
         td_mpris_player_name(p),
         td_mpris_status_name(td_mpris_player_status(p)),
         td_mpris_loop_name(td_mpris_player_loop(p)),
         td_mpris_player_shuffle(p), td_mpris_player_volume(p),
         (long long)td_mpris_player_length(p),
         (long long)td_mpris_player_position(p));

  /* A player without a name cannot be controlled. */
  printf("td-shell: mpris play-unnamed rc=%d\n", td_mpris_player_play(p));

  /* An empty player's label is the empty string. */
  td_mpris_player *e = td_mpris_player_create();
  char elabel[64];
  int elw = td_mpris_player_label(e, elabel, sizeof(elabel));
  printf("td-shell: mpris empty-label written=%d label='%s'\n", elw, elabel);
  td_mpris_player_destroy(e);

  /* Identity + metadata; a duplicate artist is ignored. */
  (void)td_mpris_player_set_name(p, "org.mpris.MediaPlayer2.vlc");
  (void)td_mpris_player_set_title(p, "Song");
  (void)td_mpris_player_set_album(p, "Album");
  (void)td_mpris_player_add_artist(p, "Artist1");
  (void)td_mpris_player_add_artist(p, "Artist2");
  (void)td_mpris_player_add_artist(p, "Artist1");
  uint32_t ac = td_mpris_player_artist_count(p);
  char label[128];
  (void)td_mpris_player_label(p, label, sizeof(label));
  printf("td-shell: mpris meta name='%s' title='%s' album='%s' artists=%u "
         "a0='%s' a1='%s' label='%s' a2-null=%d\n",
         td_mpris_player_name(p), td_mpris_player_title(p),
         td_mpris_player_album(p), ac, td_mpris_player_artist(p, 0),
         td_mpris_player_artist(p, 1), label,
         td_mpris_player_artist(p, 2) == NULL);

  /* Status/loop names + case-insensitive parse + bad input. */
  int v = -1;
  int rc1 = td_mpris_status_parse("PLAYING", &v);
  int playing = v;
  int lv = -1;
  int rc2 = td_mpris_loop_parse("Track", &lv);
  int badv = -1;
  int rc3 = td_mpris_status_parse("bogus", &badv);
  printf("td-shell: mpris parse playing rc=%d val=%d loop rc=%d val=%d "
         "bad-rc=%d\n",
         rc1, playing, rc2, lv, rc3);
  printf("td-shell: mpris names status-bad-null=%d loop-bad-null=%d\n",
         td_mpris_status_name(99) == NULL, td_mpris_loop_name(99) == NULL);

  /* Playback: tick advances only while playing; end-of-track stops at length. */
  (void)td_mpris_player_set_length(p, 1000000);
  (void)td_mpris_player_set_position(p, 0);
  int pl = td_mpris_player_play(p);
  printf("td-shell: mpris play rc=%d status=%s\n", pl,
         td_mpris_status_name(td_mpris_player_status(p)));
  (void)td_mpris_player_tick(p, 400000);
  printf("td-shell: mpris tick-play pos=%lld status=%s\n",
         (long long)td_mpris_player_position(p),
         td_mpris_status_name(td_mpris_player_status(p)));
  (void)td_mpris_player_pause(p);
  (void)td_mpris_player_tick(p, 400000);
  printf("td-shell: mpris tick-paused pos=%lld status=%s\n",
         (long long)td_mpris_player_position(p),
         td_mpris_status_name(td_mpris_player_status(p)));
  (void)td_mpris_player_play(p);
  (void)td_mpris_player_tick(p, 700000);
  printf("td-shell: mpris tick-eot pos=%lld status=%s\n",
         (long long)td_mpris_player_position(p),
         td_mpris_status_name(td_mpris_player_status(p)));

  /* Volume clamps to 0..100. */
  (void)td_mpris_player_set_volume(p, 150);
  int v1 = td_mpris_player_volume(p);
  (void)td_mpris_player_set_volume(p, -5);
  int v2 = td_mpris_player_volume(p);
  (void)td_mpris_player_set_volume(p, 80);
  int v3 = td_mpris_player_volume(p);
  printf("td-shell: mpris volume hi=%d lo=%d set=%d\n", v1, v2, v3);

  /* Capability-gated controls: master gate and per-control gate. */
  int cbad = td_mpris_player_cap(p, TD_MPRIS_CAP_COUNT);
  (void)td_mpris_player_set_cap(p, TD_MPRIS_CAP_CONTROL, 0);
  int cm = td_mpris_player_play(p);
  (void)td_mpris_player_set_cap(p, TD_MPRIS_CAP_CONTROL, 1);
  (void)td_mpris_player_set_cap(p, TD_MPRIS_CAP_PLAY, 0);
  int cp = td_mpris_player_play(p);
  (void)td_mpris_player_set_cap(p, TD_MPRIS_CAP_PLAY, 1);
  printf("td-shell: mpris caps master-off=%d play-off=%d bad-cap=%d\n", cm, cp,
         cbad);

  /* Seek, clamped at 0; disabled seek capability refuses. */
  (void)td_mpris_player_set_position(p, 500000);
  int sk1 = td_mpris_player_seek(p, 200000);
  int64_t spos1 = td_mpris_player_position(p);
  int sk2 = td_mpris_player_seek(p, -900000);
  int64_t spos2 = td_mpris_player_position(p);
  printf("td-shell: mpris seek rc1=%d pos1=%lld rc2=%d pos2=%lld\n", sk1,
         (long long)spos1, sk2, (long long)spos2);
  (void)td_mpris_player_set_cap(p, TD_MPRIS_CAP_SEEK, 0);
  int sk3 = td_mpris_player_seek(p, 1000);
  (void)td_mpris_player_set_cap(p, TD_MPRIS_CAP_SEEK, 1);
  printf("td-shell: mpris seek-cap-off rc=%d\n", sk3);

  /* Stop rewinds; play_pause toggles. */
  (void)td_mpris_player_set_position(p, 300000);
  int stoprc = td_mpris_player_stop(p);
  printf("td-shell: mpris stop rc=%d status=%s pos=%lld\n", stoprc,
         td_mpris_status_name(td_mpris_player_status(p)),
         (long long)td_mpris_player_position(p));
  int pp1 = td_mpris_player_play_pause(p);
  printf("td-shell: mpris play-pause1 rc=%d status=%s\n", pp1,
         td_mpris_status_name(td_mpris_player_status(p)));
  int pp2 = td_mpris_player_play_pause(p);
  printf("td-shell: mpris play-pause2 rc=%d status=%s\n", pp2,
         td_mpris_status_name(td_mpris_player_status(p)));

  /* Registry: add is idempotent by name; active falls back to first on removal. */
  td_mpris_registry *r = td_mpris_registry_create();
  td_mpris_player *vlc = td_mpris_registry_add(r, "vlc");
  td_mpris_player *mpv = td_mpris_registry_add(r, "mpv");
  td_mpris_player *vlc2 = td_mpris_registry_add(r, "vlc");
  printf("td-shell: mpris registry count=%u add-same=%d\n",
         td_mpris_registry_count(r), vlc == vlc2);
  int sa = td_mpris_registry_set_active(r, "mpv");
  printf("td-shell: mpris registry set-active rc=%d active-mpv=%d\n", sa,
         td_mpris_registry_active(r) == mpv);
  int rm = td_mpris_registry_remove(r, "mpv");
  printf("td-shell: mpris registry remove rc=%d count=%u active-vlc=%d\n", rm,
         td_mpris_registry_count(r), td_mpris_registry_active(r) == vlc);
  int sm = td_mpris_registry_set_active(r, "nope");
  int rmm = td_mpris_registry_remove(r, "nope");
  printf("td-shell: mpris registry set-missing=%d remove-missing=%d "
         "find-null=%d\n",
         sm, rmm, td_mpris_registry_find(r, "nope") == NULL);
  td_mpris_registry_destroy(r);

  td_mpris_player_destroy(p);
  return 0;
}

/* --i18n: en/th UI-string model (default lang, code/parse, full tables). */
static int i18n_demo(void) {
  printf("td-shell: i18n default=%s code-en=%s code-th=%s code-bad-null=%d\n",
         td_lang_code(td_lang_default()), td_lang_code(TD_LANG_EN),
         td_lang_code(TD_LANG_TH), td_lang_code((td_lang)99) == NULL);

  /* Parse locales/codes (primary subtag); bad input is INVALID. */
  static const char *const codes[] = {"en",      "th-TH", "TH", "en_US",
                                      "th",      "fr",    "",   "e",
                                      "eng"};
  for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
    td_lang lv = TD_LANG_EN;
    int rc = td_lang_parse(codes[i], &lv);
    printf("td-shell: i18n parse '%s' rc=%d val=%d\n", codes[i], rc,
           rc == TD_OK ? (int)lv : -1);
  }

  /* Spot-check a few strings in each language. */
  printf("td-shell: i18n en overview='%s' control-center='%s' power-off='%s'\n",
         td_tr(TD_LANG_EN, TD_STR_OVERVIEW),
         td_tr(TD_LANG_EN, TD_STR_CONTROL_CENTER),
         td_tr(TD_LANG_EN, TD_STR_POWER_OFF));
  printf("td-shell: i18n th overview='%s' power-off='%s'\n",
         td_tr(TD_LANG_TH, TD_STR_OVERVIEW),
         td_tr(TD_LANG_TH, TD_STR_POWER_OFF));

  /* Dump both full tables and count non-NULL entries. */
  int nonnull_en = 0;
  int nonnull_th = 0;
  printf("td-shell: i18n en-table:");
  for (int i = 0; i < TD_STR_COUNT; i++) {
    const char *s = td_tr(TD_LANG_EN, (td_string)i);
    if (s != NULL) {
      nonnull_en++;
    }
    printf(" %s", s != NULL ? s : "(null)");
  }
  printf("\n");
  printf("td-shell: i18n th-table:");
  for (int i = 0; i < TD_STR_COUNT; i++) {
    const char *s = td_tr(TD_LANG_TH, (td_string)i);
    if (s != NULL) {
      nonnull_th++;
    }
    printf(" %s", s != NULL ? s : "(null)");
  }
  printf("\n");
  printf("td-shell: i18n nonnull en=%d th=%d count=%d\n", nonnull_en, nonnull_th,
         TD_STR_COUNT);

  /* Out-of-range id and language are NULL. */
  printf("td-shell: i18n out-of-range id-null=%d lang-null=%d\n",
         td_tr(TD_LANG_EN, (td_string)TD_STR_COUNT) == NULL,
         td_tr((td_lang)99, TD_STR_OVERVIEW) == NULL);

  return 0;
}

/* --layout: screen-anchored overlay geometry (popup / OSD / power modal). */
static void layout_print(const char *tag, int rc, const td_rect *r) {
  if (rc == TD_OK) {
    printf("td-shell: layout %s rc=%d rect=%d,%d,%d,%d\n", tag, rc, r->x, r->y,
           r->w, r->h);
  } else {
    printf("td-shell: layout %s rc=%d\n", tag, rc);
  }
}

static int layout_demo(void) {
  td_rect r;
  int rc;

  /* Control Center: top-right, below the panel. */
  rc = td_layout_top_right(1920, 32, 8, 360, 480, &r);
  layout_print("top-right", rc, &r);
  rc = td_layout_top_right(1920, 32, 8, 2000, 480, &r); /* x clamps to 0 */
  layout_print("top-right-clamp", rc, &r);
  rc = td_layout_top_right(1920, 32, 8, 0, 480, &r); /* w <= 0 */
  layout_print("top-right-bad-w", rc, &r);
  rc = td_layout_top_right(0, 32, 8, 360, 480, &r); /* screen_w <= 0 */
  layout_print("top-right-bad-screen", rc, &r);

  /* OSD: bottom-centre. */
  rc = td_layout_bottom_center(1920, 1080, 48, 320, 96, &r);
  layout_print("bottom-center", rc, &r);
  rc = td_layout_bottom_center(1920, 1080, 48, 320, 2000, &r); /* y clamps to 0 */
  layout_print("bottom-center-clamp", rc, &r);
  rc = td_layout_bottom_center(1920, 1080, -1, 320, 96, &r); /* margin < 0 */
  layout_print("bottom-center-bad-margin", rc, &r);

  /* Power modal: fixed 380px wide, centred, height = rows*56 + 2*12. */
  rc = td_layout_power_modal(1920, 1080, 3, &r);
  layout_print("power-modal-3", rc, &r);
  rc = td_layout_power_modal(1920, 1080, 0, &r);
  layout_print("power-modal-0", rc, &r);
  rc = td_layout_power_modal(1920, 1080, -1, &r); /* rows < 0 */
  layout_print("power-modal-bad-rows", rc, &r);
  rc = td_layout_power_modal(0, 1080, 3, &r); /* screen_w <= 0 */
  layout_print("power-modal-bad-screen", rc, &r);

  return 0;
}

/* --tray: StatusNotifier tray model (register/replace, status, menu, activate). */
static void tray_print_item(const td_tray *t, uint32_t i) {
  printf("td-shell: tray item%u id=%s icon=%s title=%s status=%s\n", i,
         td_tray_id_at(t, i), td_tray_icon_at(t, i), td_tray_title_at(t, i),
         td_tray_status_name(td_tray_status_at(t, i)));
}

static void tray_print_menu(const char *tag, const td_tray_menu *m) {
  uint32_t n = td_tray_menu_count(m);
  printf("td-shell: tray %s count=%u\n", tag, n);
  for (uint32_t k = 0; k < n; k++) {
    if (td_tray_menu_kind_at(m, k) == TD_TRAY_ENTRY_SEPARATOR) {
      printf("td-shell: tray %s [%u] separator\n", tag, k);
    } else {
      printf("td-shell: tray %s [%u] label=%s id=%d toggle=%d/%d\n", tag, k,
             td_tray_menu_label_at(m, k), td_tray_menu_id_at(m, k),
             td_tray_menu_toggle_type_at(m, k),
             td_tray_menu_toggle_state_at(m, k));
    }
  }
}

static int tray_demo(void) {
  td_tray *t = td_tray_create();
  if (t == NULL) {
    fprintf(stderr, "td-shell: cannot create tray\n");
    return 1;
  }

  (void)td_tray_register(t, "app1", "App One", "app1-icon", TD_TRAY_ACTIVE);
  (void)td_tray_register(t, "app2", "App Two", "app2-icon", TD_TRAY_PASSIVE);
  (void)td_tray_register(t, "app3", "Chat", "chat", TD_TRAY_NEEDS_ATTENTION);
  printf("td-shell: tray count=%u\n", td_tray_count(t));
  for (uint32_t i = 0; i < td_tray_count(t); i++) {
    tray_print_item(t, i);
  }
  printf("td-shell: tray index app1=%d app2=%d app3=%d missing=%d\n",
         td_tray_index(t, "app1"), td_tray_index(t, "app2"),
         td_tray_index(t, "app3"), td_tray_index(t, "nope"));
  printf("td-shell: tray counts active=%u passive=%u needs=%u\n",
         td_tray_count_status(t, TD_TRAY_ACTIVE),
         td_tray_count_status(t, TD_TRAY_PASSIVE),
         td_tray_count_status(t, TD_TRAY_NEEDS_ATTENTION));

  /* app1's own menu: a normal entry, a checked-menu entry with a source id, and
   * a separator. */
  (void)td_tray_menu_add(t, "app1", "Open", TD_TRAY_ENTRY_NORMAL);
  (void)td_tray_menu_add_full(t, "app1", "Mute", TD_TRAY_ENTRY_NORMAL, 42,
                              /*checkmark*/ 1, /*state*/ 0);
  (void)td_tray_menu_add(t, "app1", NULL, TD_TRAY_ENTRY_SEPARATOR);

  /* Re-registering app1 replaces in place (same slot) and keeps its menu. */
  int dup = td_tray_register(t, "app1", "App One v2", "app1-icon",
                             TD_TRAY_ACTIVE);
  printf("td-shell: tray dup rc=%d count=%u\n", dup, td_tray_count(t));
  tray_print_item(t, 0);
  tray_print_menu("menu-app1", td_tray_item_menu(t, "app1"));

  /* Right-click context menu appends the TMOS "Close app" entry. */
  td_tray_menu *ctx = td_tray_menu_create();
  if (ctx == NULL) {
    fprintf(stderr, "td-shell: cannot create menu\n");
    td_tray_destroy(t);
    return 1;
  }
  int crc = td_tray_context_menu(t, 0, ctx);
  printf("td-shell: tray context rc=%d\n", crc);
  tray_print_menu("context-app1", ctx);

  /* Status updates move an item between the status buckets. */
  int su1 = td_tray_set_status(t, "app2", TD_TRAY_NEEDS_ATTENTION);
  int su2 = td_tray_set_status(t, "nope", TD_TRAY_ACTIVE);
  int su3 = td_tray_set_status(t, "app1", 99);
  printf("td-shell: tray set-status app2=%d missing=%d bad=%d\n", su1, su2, su3);
  printf("td-shell: tray counts2 active=%u passive=%u needs=%u\n",
         td_tray_count_status(t, TD_TRAY_ACTIVE),
         td_tray_count_status(t, TD_TRAY_PASSIVE),
         td_tray_count_status(t, TD_TRAY_NEEDS_ATTENTION));

  /* Left-click activates an item, returning its id. */
  const char *act = td_tray_activate(t, 0);
  printf("td-shell: tray activate0=%s oob-null=%d\n",
         act != NULL ? act : "(null)", td_tray_activate(t, 9) == NULL);

  /* Remove works once; a second try is NOTFOUND. */
  int rm1 = td_tray_remove(t, "app2");
  int rm2 = td_tray_remove(t, "app2");
  printf("td-shell: tray remove app2=%d again=%d count=%u\n", rm1, rm2,
         td_tray_count(t));

  /* A removed item has no menu; adding to an absent item is NOTFOUND; a bad
   * context index is NOTFOUND. */
  int add_missing =
      td_tray_menu_add(t, "nope", "X", TD_TRAY_ENTRY_NORMAL);
  int ctx_oob = td_tray_context_menu(t, 99, ctx);
  printf("td-shell: tray item-menu-removed-null=%d add-missing=%d "
         "context-oob=%d\n",
         td_tray_item_menu(t, "app2") == NULL, add_missing, ctx_oob);

  /* Status names + case-insensitive parse. */
  int parsed = -1;
  int prc = td_tray_status_parse("NEEDS-ATTENTION", &parsed);
  int badp = TD_TRAY_ACTIVE;
  int prc2 = td_tray_status_parse("bogus", &badp);
  printf("td-shell: tray status-name active=%s needs=%s name-bad-null=%d "
         "parse-needs=%d/%d parse-bad=%d\n",
         td_tray_status_name(TD_TRAY_ACTIVE),
         td_tray_status_name(TD_TRAY_NEEDS_ATTENTION),
         td_tray_status_name(99) == NULL, prc, parsed, prc2);

  td_tray_menu_destroy(ctx);
  td_tray_destroy(t);
  return 0;
}

int td_shell_run_panel(const char *socket_name, int height, uint32_t rgba,
                       int open_calendar, int open_cc, int open_overview,
                       int launch_first, int lock_at_start);

int main(int argc, char **argv) {
  if (argc > 1 && strcmp(argv[1], "--panel") == 0) {
    const char *sock = getenv("WAYLAND_DISPLAY");
    int height = 24;
    int open_calendar = 0;
    int open_cc = 0;
    int open_overview = 0;
    int launch_first = 0;
    int lock_at_start = 0;
    uint32_t rgba = 0xFF1E1E28u; /* theme 4.6.1 top-bar surface */
    for (int i = 2; i < argc; i++) {
      if (strcmp(argv[i], "--socket") == 0 && i + 1 < argc) {
        sock = argv[++i];
      } else if (strcmp(argv[i], "--height") == 0 && i + 1 < argc) {
        height = atoi(argv[++i]);
      } else if (strcmp(argv[i], "--color") == 0 && i + 1 < argc) {
        rgba = (uint32_t)strtoul(argv[++i], NULL, 0);
      } else if (strcmp(argv[i], "--open-calendar") == 0) {
        open_calendar = 1;
      } else if (strcmp(argv[i], "--open-cc") == 0) {
        open_cc = 1;
      } else if (strcmp(argv[i], "--open-overview") == 0) {
        open_overview = 1;
      } else if (strcmp(argv[i], "--launch-first") == 0) {
        launch_first = 1;
      } else if (strcmp(argv[i], "--lock-at-start") == 0) {
        lock_at_start = 1;
      } else {
        fprintf(stderr, "usage: td-shell --panel [--socket NAME] "
                        "[--height N] [--color 0xAARRGGBB]\n");
        return 2;
      }
    }
    return td_shell_run_panel(sock, height, rgba, open_calendar, open_cc,
                              open_overview, launch_first, lock_at_start);
  }
  const char *config = NULL;
  int want_dump = 0;
  int want_polkit = 0;
  int want_serve = 0;
  int bus_fd = -1;
  int max_calls = 1;
  int want_media = 0;
  uint16_t media_key = 0;
  const char *media_ctl = NULL;
  int media_step = 1;
  int want_clipboard = 0;
  int want_cc = 0;
  int want_calendar = 0;
  int cal_year = 0;
  int cal_month = 0;
  int want_apps = 0;
  const char *apps_query = NULL;
  const char *apps_allow = NULL;
  int want_mpris = 0;
  int want_shellstate = 0;
  int want_theme = 0;
  int want_wallpapers = 0;
  int want_transition = 0;
  int want_decor = 0;
  int want_grid = 0;
  int want_frame = 0;
  int want_controls = 0;
  int want_monitors = 0;
  int want_entry = 0;
  int want_screenshot = 0;
  int want_keymap = 0;
  int want_workspace = 0;
  int want_keygrab = 0;
  int want_cursor = 0;
  int want_wm = 0;
  int want_switcher = 0;
  int want_grab = 0;
  int want_osd = 0;
  int want_mpris_model = 0;
  int want_i18n = 0;
  int want_layout = 0;
  int want_tray = 0;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--version") == 0) {
      printf("%s %s\n", TD_MODULE_NAME, TD_MODULE_VERSION);
      return 0;
    }
    if (strcmp(argv[i], "--dump") == 0) {
      want_dump = 1;
    } else if (strcmp(argv[i], "--polkit-dump") == 0) {
      want_polkit = 1;
    } else if (strcmp(argv[i], "--serve") == 0) {
      want_serve = 1;
    } else if (strcmp(argv[i], "--bus-fd") == 0 && i + 1 < argc) {
      bus_fd = atoi(argv[++i]);
    } else if (strcmp(argv[i], "--max-calls") == 0 && i + 1 < argc) {
      max_calls = atoi(argv[++i]);
      if (max_calls < 1) {
        max_calls = 1;
      }
    } else if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
      config = argv[++i];
    } else if (strcmp(argv[i], "--media-key") == 0 && i + 1 < argc) {
      want_media = 1;
      media_key = (uint16_t)strtoul(argv[++i], NULL, 0);
    } else if (strcmp(argv[i], "--ctl") == 0 && i + 1 < argc) {
      media_ctl = argv[++i];
    } else if (strcmp(argv[i], "--step") == 0 && i + 1 < argc) {
      media_step = atoi(argv[++i]);
    } else if (strcmp(argv[i], "--clipboard-dump") == 0) {
      want_clipboard = 1;
    } else if (strcmp(argv[i], "--control-center") == 0) {
      want_cc = 1;
    } else if (strcmp(argv[i], "--calendar") == 0) {
      want_calendar = 1;
    } else if (strcmp(argv[i], "--year") == 0 && i + 1 < argc) {
      cal_year = atoi(argv[++i]);
    } else if (strcmp(argv[i], "--month") == 0 && i + 1 < argc) {
      cal_month = atoi(argv[++i]);
    } else if (strcmp(argv[i], "--apps-search") == 0 && i + 1 < argc) {
      want_apps = 1;
      apps_query = argv[++i];
    } else if (strcmp(argv[i], "--allowlist") == 0 && i + 1 < argc) {
      apps_allow = argv[++i];
    } else if (strcmp(argv[i], "--mpris-panel") == 0) {
      want_mpris = 1;
    } else if (strcmp(argv[i], "--shell-state") == 0) {
      want_shellstate = 1;
    } else if (strcmp(argv[i], "--theme") == 0) {
      want_theme = 1;
    } else if (strcmp(argv[i], "--wallpapers") == 0) {
      want_wallpapers = 1;
    } else if (strcmp(argv[i], "--transition") == 0) {
      want_transition = 1;
    } else if (strcmp(argv[i], "--decor") == 0) {
      want_decor = 1;
    } else if (strcmp(argv[i], "--grid") == 0) {
      want_grid = 1;
    } else if (strcmp(argv[i], "--frame-clock") == 0) {
      want_frame = 1;
    } else if (strcmp(argv[i], "--controls") == 0) {
      want_controls = 1;
    } else if (strcmp(argv[i], "--monitors") == 0) {
      want_monitors = 1;
    } else if (strcmp(argv[i], "--entry") == 0) {
      want_entry = 1;
    } else if (strcmp(argv[i], "--screenshot") == 0) {
      want_screenshot = 1;
    } else if (strcmp(argv[i], "--keymap") == 0) {
      want_keymap = 1;
    } else if (strcmp(argv[i], "--workspace") == 0) {
      want_workspace = 1;
    } else if (strcmp(argv[i], "--keygrab") == 0) {
      want_keygrab = 1;
    } else if (strcmp(argv[i], "--cursor") == 0) {
      want_cursor = 1;
    } else if (strcmp(argv[i], "--wm") == 0) {
      want_wm = 1;
    } else if (strcmp(argv[i], "--switcher") == 0) {
      want_switcher = 1;
    } else if (strcmp(argv[i], "--grab") == 0) {
      want_grab = 1;
    } else if (strcmp(argv[i], "--osd") == 0) {
      want_osd = 1;
    } else if (strcmp(argv[i], "--mpris") == 0) {
      want_mpris_model = 1;
    } else if (strcmp(argv[i], "--i18n") == 0) {
      want_i18n = 1;
    } else if (strcmp(argv[i], "--layout") == 0) {
      want_layout = 1;
    } else if (strcmp(argv[i], "--tray") == 0) {
      want_tray = 1;
    }
  }

  /* Force-link every declared dependency (proves the dep chain links). */
  (void)td_core_module_info();
  (void)td_widget_module_info();
  (void)td_config_module_info();
  (void)td_dbus_module_info();
  (void)td_audio_module_info();

  if (want_clipboard) {
    return clipboard_dump();
  }
  if (want_cc) {
    return control_center_demo();
  }
  if (want_calendar) {
    return calendar_demo(cal_year, cal_month);
  }
  if (want_apps) {
    return apps_search_demo(apps_query, apps_allow);
  }
  if (want_mpris) {
    return mpris_panel_demo();
  }
  if (want_shellstate) {
    return shell_state_demo();
  }
  if (want_theme) {
    return theme_demo();
  }
  if (want_wallpapers) {
    return wallpapers_demo();
  }
  if (want_transition) {
    return transition_demo();
  }
  if (want_decor) {
    return decor_demo();
  }
  if (want_grid) {
    return grid_demo();
  }
  if (want_frame) {
    return frame_clock_demo();
  }
  if (want_controls) {
    return controls_demo();
  }
  if (want_monitors) {
    return monitors_demo();
  }
  if (want_entry) {
    return entry_demo();
  }
  if (want_screenshot) {
    return screenshot_demo();
  }
  if (want_keymap) {
    return keymap_demo();
  }
  if (want_workspace) {
    return workspace_demo();
  }
  if (want_keygrab) {
    return keygrab_demo();
  }
  if (want_cursor) {
    return cursor_demo();
  }
  if (want_wm) {
    return wm_demo();
  }
  if (want_switcher) {
    return switcher_demo();
  }
  if (want_grab) {
    return grab_demo();
  }
  if (want_osd) {
    return osd_demo();
  }
  if (want_mpris_model) {
    return mpris_demo();
  }
  if (want_i18n) {
    return i18n_demo();
  }
  if (want_layout) {
    return layout_demo();
  }
  if (want_tray) {
    return tray_demo();
  }
  if (want_media) {
    return media_demo(media_key, media_ctl, media_step);
  }
  if (want_serve) {
    if (bus_fd < 0) {
      fprintf(stderr, "td-shell: --serve needs --bus-fd N\n");
      return 1;
    }
    return serve(bus_fd, max_calls);
  }
  if (want_polkit) {
    return polkit_dump();
  }
  if (want_dump) {
    return dump(config);
  }
  printf("%s: stub (phase M5)\n", TD_MODULE_NAME);
  return 0;
}
