/* test-wallpaper.c — wallpaper player model (phase M6, plan 4.6.5). */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "test.h"
#include "td-widget.h"
#include "td-error.h"

int main(void) {
  /* Constants. */
  CHECK_EQ_INT(TD_WALLPAPER_FPS, 30);
  CHECK_EQ_INT(TD_WALLPAPER_DECODE_W, 1280);
  CHECK_EQ_INT(TD_WALLPAPER_DECODE_H, 720);

  /* Names. */
  CHECK(strcmp(td_wallpaper_kind_name(TD_WALLPAPER_STILL), "still") == 0);
  CHECK(strcmp(td_wallpaper_kind_name(TD_WALLPAPER_ANIMATED), "animated") == 0);
  CHECK(strcmp(td_wallpaper_mode_name(TD_WALLPAPER_GDM), "gdm") == 0);
  CHECK(strcmp(td_wallpaper_mode_name(TD_WALLPAPER_LOCK), "lock") == 0);
  CHECK(strcmp(td_wallpaper_mode_name(TD_WALLPAPER_DESKTOP), "desktop") == 0);
  CHECK(strcmp(td_wallpaper_scheme_name(TD_WALLPAPER_DARK), "dark") == 0);
  CHECK(strcmp(td_wallpaper_scheme_name(TD_WALLPAPER_LIGHT), "light") == 0);
  CHECK(td_wallpaper_kind_name(-1) == NULL);
  CHECK(td_wallpaper_mode_name(99) == NULL);
  CHECK(td_wallpaper_scheme_name(2) == NULL);

  /* Parse (case-insensitive). */
  int v = -1;
  CHECK_EQ_INT(td_wallpaper_kind_parse("Animated", &v), TD_OK);
  CHECK_EQ_INT(v, TD_WALLPAPER_ANIMATED);
  CHECK_EQ_INT(td_wallpaper_mode_parse("desktop", &v), TD_OK);
  CHECK_EQ_INT(v, TD_WALLPAPER_DESKTOP);
  CHECK_EQ_INT(td_wallpaper_scheme_parse("LIGHT", &v), TD_OK);
  CHECK_EQ_INT(v, TD_WALLPAPER_LIGHT);
  CHECK_EQ_INT(td_wallpaper_mode_parse("bogus", &v), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wallpaper_mode_parse(NULL, &v), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wallpaper_mode_parse("gdm", NULL), TD_ERR_INVALID);

  /* Decode limit: stills always, animated <= 1280x720. */
  CHECK_EQ_INT(td_wallpaper_within_decode_limit(TD_WALLPAPER_STILL, 3840, 2160),
               1);
  CHECK_EQ_INT(
      td_wallpaper_within_decode_limit(TD_WALLPAPER_ANIMATED, 1280, 720), 1);
  CHECK_EQ_INT(
      td_wallpaper_within_decode_limit(TD_WALLPAPER_ANIMATED, 1281, 720), 0);
  CHECK_EQ_INT(
      td_wallpaper_within_decode_limit(TD_WALLPAPER_ANIMATED, 1280, 721), 0);
  CHECK_EQ_INT(td_wallpaper_within_decode_limit(TD_WALLPAPER_ANIMATED, 0, 0),
               0);
  CHECK_EQ_INT(td_wallpaper_within_decode_limit(99, 10, 10), 0);

  /* Registry. */
  td_wallpapers *ws = td_wallpapers_create();
  CHECK(ws != NULL);
  CHECK_EQ_INT(td_wallpapers_count(ws), 0);
  CHECK_EQ_INT(td_wallpapers_pick(ws, TD_WALLPAPER_GDM, TD_WALLPAPER_DARK), -1);

  CHECK_EQ_INT(td_wallpapers_add(ws, "gdm-dark", "/w/gdm-dark.png",
                                TD_WALLPAPER_GDM, TD_WALLPAPER_DARK,
                                TD_WALLPAPER_STILL, 1920, 1080),
               TD_OK);
  CHECK_EQ_INT(td_wallpapers_add(ws, "desk-dark", "/w/desk-dark.png",
                                TD_WALLPAPER_DESKTOP, TD_WALLPAPER_DARK,
                                TD_WALLPAPER_STILL, 3840, 2160),
               TD_OK);
  CHECK_EQ_INT(td_wallpapers_add(ws, "desk-light", "/w/desk-light.png",
                                TD_WALLPAPER_DESKTOP, TD_WALLPAPER_LIGHT,
                                TD_WALLPAPER_ANIMATED, 1280, 720),
               TD_OK);
  CHECK_EQ_INT(td_wallpapers_count(ws), 3);
  CHECK(strcmp(td_wallpapers_name_at(ws, 0), "gdm-dark") == 0);
  CHECK(strcmp(td_wallpapers_path_at(ws, 1), "/w/desk-dark.png") == 0);
  CHECK_EQ_INT(td_wallpapers_mode_at(ws, 2), TD_WALLPAPER_DESKTOP);
  CHECK_EQ_INT(td_wallpapers_scheme_at(ws, 2), TD_WALLPAPER_LIGHT);
  CHECK_EQ_INT(td_wallpapers_kind_at(ws, 2), TD_WALLPAPER_ANIMATED);
  CHECK_EQ_INT(td_wallpapers_width_at(ws, 2), 1280);
  CHECK_EQ_INT(td_wallpapers_height_at(ws, 2), 720);
  CHECK(td_wallpapers_name_at(ws, 9) == NULL);
  CHECK_EQ_INT(td_wallpapers_mode_at(ws, 9), -1);

  /* Pick: exact then mode fallback. */
  CHECK_EQ_INT(td_wallpapers_pick(ws, TD_WALLPAPER_DESKTOP, TD_WALLPAPER_LIGHT),
               2);
  CHECK_EQ_INT(td_wallpapers_pick(ws, TD_WALLPAPER_DESKTOP, TD_WALLPAPER_DARK),
               1);
  /* No exact gdm-light -> fallback to the first gdm entry (dark). */
  CHECK_EQ_INT(td_wallpapers_pick(ws, TD_WALLPAPER_GDM, TD_WALLPAPER_LIGHT), 0);
  /* No lock entries at all. */
  CHECK_EQ_INT(td_wallpapers_pick(ws, TD_WALLPAPER_LOCK, TD_WALLPAPER_DARK), -1);
  CHECK_EQ_INT(td_wallpapers_pick(NULL, TD_WALLPAPER_GDM, TD_WALLPAPER_DARK),
               -1);
  CHECK_EQ_INT(td_wallpapers_pick(ws, 99, TD_WALLPAPER_DARK), -1);

  /* Reject an animated wallpaper beyond the decode budget. */
  CHECK_EQ_INT(td_wallpapers_add(ws, "too-big", "/w/big.mp4",
                                TD_WALLPAPER_DESKTOP, TD_WALLPAPER_DARK,
                                TD_WALLPAPER_ANIMATED, 1920, 1080),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_wallpapers_count(ws), 3); /* unchanged */

  /* Duplicate name replaces in place. */
  CHECK_EQ_INT(td_wallpapers_add(ws, "gdm-dark", "/w/gdm2.png",
                                TD_WALLPAPER_LOCK, TD_WALLPAPER_DARK,
                                TD_WALLPAPER_STILL, 800, 600),
               TD_OK);
  CHECK_EQ_INT(td_wallpapers_count(ws), 3);
  CHECK(strcmp(td_wallpapers_path_at(ws, 0), "/w/gdm2.png") == 0);
  CHECK_EQ_INT(td_wallpapers_mode_at(ws, 0), TD_WALLPAPER_LOCK);

  /* Per-monitor assignment. */
  CHECK_EQ_INT(td_wallpapers_assigned(ws, 5), -1);
  CHECK_EQ_INT(td_wallpapers_for_monitor(ws, 5, TD_WALLPAPER_DESKTOP,
                                         TD_WALLPAPER_LIGHT),
               2); /* falls back to pick */
  CHECK_EQ_INT(td_wallpapers_assign(ws, 5, 1), TD_OK);
  CHECK_EQ_INT(td_wallpapers_assigned(ws, 5), 1);
  CHECK_EQ_INT(td_wallpapers_for_monitor(ws, 5, TD_WALLPAPER_DESKTOP,
                                         TD_WALLPAPER_LIGHT),
               1); /* override wins */
  /* Replace + clear. */
  CHECK_EQ_INT(td_wallpapers_assign(ws, 5, 2), TD_OK);
  CHECK_EQ_INT(td_wallpapers_assigned(ws, 5), 2);
  CHECK_EQ_INT(td_wallpapers_assign(ws, 5, -1), TD_OK);
  CHECK_EQ_INT(td_wallpapers_assigned(ws, 5), -1);
  CHECK_EQ_INT(td_wallpapers_assign(ws, 5, -1), TD_OK); /* clearing twice ok */
  CHECK_EQ_INT(td_wallpapers_assign(ws, 7, 99), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_wallpapers_assign(ws, 7, -2), TD_ERR_INVALID);

  /* Validation / NULL safety. */
  CHECK_EQ_INT(td_wallpapers_add(ws, "", "/p", TD_WALLPAPER_GDM,
                                 TD_WALLPAPER_DARK, TD_WALLPAPER_STILL, 1, 1),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_wallpapers_add(ws, "x", "", TD_WALLPAPER_GDM,
                                 TD_WALLPAPER_DARK, TD_WALLPAPER_STILL, 1, 1),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_wallpapers_add(NULL, "x", "/p", TD_WALLPAPER_GDM,
                                 TD_WALLPAPER_DARK, TD_WALLPAPER_STILL, 1, 1),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_wallpapers_add(ws, "x", "/p", 99, TD_WALLPAPER_DARK,
                                 TD_WALLPAPER_STILL, 1, 1),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_wallpapers_assign(NULL, 1, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wallpapers_assigned(NULL, 1), -1);
  CHECK_EQ_INT(td_wallpapers_for_monitor(NULL, 1, TD_WALLPAPER_GDM,
                                         TD_WALLPAPER_DARK),
               -1);
  CHECK_EQ_INT(td_wallpapers_count(NULL), 0);
  CHECK(td_wallpapers_name_at(NULL, 0) == NULL);
  td_wallpapers_destroy(NULL); /* NULL-safe */

  /* --- config parsing (/etc/tmos/wallpapers/<name>.json) --- */
  td_wallpapers *cfg = td_wallpapers_create();
  CHECK(cfg != NULL);

  /* Top-level array with an unknown key + string escapes. */
  const char *arr =
      "[\n"
      "  {\"name\":\"gdm-dark\",\"path\":\"/w/gdm\\/dark.png\","
      "\"mode\":\"gdm\",\"scheme\":\"dark\",\"kind\":\"still\","
      "\"width\":1920,\"height\":1080,\"extra\":true},\n"
      "  {\"name\":\"desk-light\",\"path\":\"/w/d.png\","
      "\"mode\":\"desktop\",\"scheme\":\"light\",\"kind\":\"animated\","
      "\"width\":1280,\"height\":720}\n"
      "]";
  CHECK_EQ_INT(td_wallpapers_parse(cfg, arr, strlen(arr)), TD_OK);
  CHECK_EQ_INT(td_wallpapers_count(cfg), 2);
  CHECK(strcmp(td_wallpapers_name_at(cfg, 0), "gdm-dark") == 0);
  CHECK(strcmp(td_wallpapers_path_at(cfg, 0), "/w/gdm/dark.png") == 0);
  CHECK_EQ_INT(td_wallpapers_mode_at(cfg, 0), TD_WALLPAPER_GDM);
  CHECK_EQ_INT(td_wallpapers_kind_at(cfg, 1), TD_WALLPAPER_ANIMATED);
  CHECK_EQ_INT(td_wallpapers_scheme_at(cfg, 1), TD_WALLPAPER_LIGHT);
  CHECK_EQ_INT(td_wallpapers_width_at(cfg, 1), 1280);

  /* Defaults: mode=desktop, scheme=dark, kind=still. */
  const char *mins = "[{\"name\":\"min\",\"path\":\"/w/min.png\"}]";
  CHECK_EQ_INT(td_wallpapers_parse(cfg, mins, strlen(mins)), TD_OK);
  CHECK_EQ_INT(td_wallpapers_count(cfg), 3);
  CHECK_EQ_INT(td_wallpapers_mode_at(cfg, 2), TD_WALLPAPER_DESKTOP);
  CHECK_EQ_INT(td_wallpapers_scheme_at(cfg, 2), TD_WALLPAPER_DARK);
  CHECK_EQ_INT(td_wallpapers_kind_at(cfg, 2), TD_WALLPAPER_STILL);

  /* An object wrapper. */
  td_wallpapers *wrap = td_wallpapers_create();
  CHECK(wrap != NULL);
  const char *obj = "{\"wallpapers\":[{\"name\":\"a\",\"path\":\"/a\"}]}";
  CHECK_EQ_INT(td_wallpapers_parse(wrap, obj, strlen(obj)), TD_OK);
  CHECK_EQ_INT(td_wallpapers_count(wrap), 1);
  /* A bare single object is also accepted. */
  const char *single = "{\"name\":\"b\",\"path\":\"/b\",\"mode\":\"lock\"}";
  CHECK_EQ_INT(td_wallpapers_parse(wrap, single, strlen(single)), TD_OK);
  CHECK_EQ_INT(td_wallpapers_count(wrap), 2);
  CHECK_EQ_INT(td_wallpapers_mode_at(wrap, 1), TD_WALLPAPER_LOCK);

  /* Empty array + empty object are valid (no entries). */
  CHECK_EQ_INT(td_wallpapers_parse(wrap, "[]", 2), TD_OK);
  CHECK_EQ_INT(td_wallpapers_parse(wrap, "{}", 2), TD_OK);
  CHECK_EQ_INT(td_wallpapers_count(wrap), 2); /* unchanged */

  /* Errors: syntax, schema, decode budget. */
  CHECK_EQ_INT(td_wallpapers_parse(cfg, "[", 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wallpapers_parse(cfg, "[{}]", 4), TD_ERR_INVALID); /* no name */
  CHECK_EQ_INT(td_wallpapers_parse(cfg, "[{\"name\":\"x\"}]", 15),
               TD_ERR_INVALID); /* no path */
  const char *badmode = "[{\"name\":\"x\",\"path\":\"/x\",\"mode\":\"nope\"}]";
  CHECK_EQ_INT(td_wallpapers_parse(cfg, badmode, strlen(badmode)),
               TD_ERR_INVALID);
  const char *big =
      "[{\"name\":\"x\",\"path\":\"/x\",\"kind\":\"animated\","
      "\"width\":1920,\"height\":1080}]";
  CHECK_EQ_INT(td_wallpapers_parse(cfg, big, strlen(big)), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wallpapers_parse(cfg, "42", 2), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wallpapers_parse(cfg, "[]x", 3), TD_ERR_INVALID); /* trailing */
  CHECK_EQ_INT(td_wallpapers_parse(cfg, "", 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wallpapers_parse(NULL, "[]", 2), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wallpapers_parse(cfg, NULL, 0), TD_ERR_INVALID);
  td_wallpapers_destroy(wrap);
  td_wallpapers_destroy(cfg);

  /* --- config file loader --- */
  char tmpl[] = "/tmp/td-wp-XXXXXX";
  int fd = mkstemp(tmpl);
  CHECK(fd >= 0);
  if (fd >= 0) {
    const char *body =
        "[{\"name\":\"desk\",\"path\":\"/w/desk.png\",\"mode\":\"desktop\"}]";
    CHECK(write(fd, body, strlen(body)) == (ssize_t)strlen(body));
    close(fd);

    td_wallpapers *fromfile = td_wallpapers_create();
    CHECK(fromfile != NULL);
    CHECK_EQ_INT(td_wallpapers_load_file(fromfile, tmpl), TD_OK);
    CHECK_EQ_INT(td_wallpapers_count(fromfile), 1);
    CHECK(strcmp(td_wallpapers_name_at(fromfile, 0), "desk") == 0);
    CHECK_EQ_INT(td_wallpapers_mode_at(fromfile, 0), TD_WALLPAPER_DESKTOP);
    td_wallpapers_destroy(fromfile);

    /* A malformed file reports a parse error. */
    int fd2 = open(tmpl, O_WRONLY | O_TRUNC);
    if (fd2 >= 0) {
      const char *bad = "[{oops";
      CHECK(write(fd2, bad, strlen(bad)) == (ssize_t)strlen(bad));
      close(fd2);
    }
    td_wallpapers *badws = td_wallpapers_create();
    CHECK_EQ_INT(td_wallpapers_load_file(badws, tmpl), TD_ERR_INVALID);
    td_wallpapers_destroy(badws);
    unlink(tmpl);
  }

  /* Missing file / bad args. */
  td_wallpapers *nofile = td_wallpapers_create();
  CHECK_EQ_INT(td_wallpapers_load_file(nofile, "/tmp/td-wp-does-not-exist.json"),
               TD_ERR_IO);
  CHECK_EQ_INT(td_wallpapers_load_file(NULL, "x"), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wallpapers_load_file(nofile, NULL), TD_ERR_INVALID);
  td_wallpapers_destroy(nofile);

  td_wallpapers_destroy(ws);
  if (g_failures != 0) {
    fprintf(stderr, "test-wallpaper: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
