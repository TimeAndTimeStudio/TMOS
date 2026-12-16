/* test-apps-desktop.c — .desktop catalog + app-grid allowlist loading (M4). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/stat.h>

#include "test.h"
#include "td-error.h"
#include "td-widget.h"

static void write_file(const char *dir, const char *name, const char *text) {
  char path[512];
  snprintf(path, sizeof(path), "%s/%s", dir, name);
  FILE *f = fopen(path, "w");
  CHECK(f != NULL);
  if (f != NULL) {
    fputs(text, f);
    fclose(f);
  }
}

int main(void) {
  char dir[] = "/tmp/td-apps-XXXXXX";
  CHECK(mkdtemp(dir) != NULL);

  write_file(dir, "alpha.desktop",
             "[Desktop Entry]\nType=Application\nName=ALPHA\nExec=alpha --run\n");
  write_file(dir, "hidden.desktop",
             "[Desktop Entry]\nType=Application\nName=HIDDEN\nNoDisplay=true\n"
             "Exec=hidden\n");
  write_file(dir, "link.desktop",
             "[Desktop Entry]\nType=Link\nName=LINK\nURL=https://x\n");
  /* A file outside [Desktop Entry] must be ignored. */
  write_file(dir, "extra.desktop",
             "[Other]\nType=Application\nName=NOPE\n");

  td_apps *apps = td_apps_create();
  CHECK(apps != NULL);
  CHECK_EQ_INT(td_apps_load_dir(NULL, dir), TD_ERR_INVALID);
  CHECK_EQ_INT(td_apps_load_dir(apps, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_apps_load_dir(apps, "/nonexistent/td-apps"), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_apps_load_dir(apps, dir), TD_OK);
  CHECK_EQ_INT(td_apps_count(apps), 1);
  CHECK(strcmp(td_apps_id_at(apps, 0), "alpha") == 0);
  CHECK(strcmp(td_apps_name_at(apps, 0), "ALPHA") == 0);
  CHECK(strcmp(td_apps_exec_at(apps, 0), "alpha --run") == 0);
  CHECK_EQ_INT(td_apps_find(apps, "hidden"), -1);
  td_apps_destroy(apps);

  /* Allowlist config file. */
  write_file(dir, "app-grid.conf",
             "# comment\nmode = allowlist\nallow = alpha\nallow = beta\n");
  td_appgrid *g = td_appgrid_create();
  CHECK(g != NULL);
  CHECK_EQ_INT(td_appgrid_load_file(NULL, "x"), TD_ERR_INVALID);
  CHECK_EQ_INT(td_appgrid_load_file(g, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_appgrid_load_file(g, "/nonexistent/grid.conf"),
               TD_ERR_NOTFOUND);
  char path[512];
  snprintf(path, sizeof(path), "%s/app-grid.conf", dir);
  CHECK_EQ_INT(td_appgrid_load_file(g, path), TD_OK);
  CHECK_EQ_INT(td_appgrid_mode_of(g), TD_APPGRID_MODE_ALLOWLIST);
  CHECK(td_appgrid_allows(g, "alpha"));
  CHECK(td_appgrid_allows(g, "beta"));
  CHECK(!td_appgrid_allows(g, "gamma"));
  td_appgrid_destroy(g);

  write_file(dir, "bad.conf", "mode = sometimes\n");
  snprintf(path, sizeof(path), "%s/bad.conf", dir);
  td_appgrid *bad = td_appgrid_create();
  CHECK(bad != NULL);
  CHECK_EQ_INT(td_appgrid_load_file(bad, path), TD_ERR_INVALID);
  td_appgrid_destroy(bad);

  /* Guarded spawn: detached /bin/sh command writes a marker. */
  CHECK_EQ_INT(td_apps_spawn(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_apps_spawn(""), TD_ERR_INVALID);
  /* Exec is validated before forking: a missing binary is reported instead of
   * a child that exits 127 (the Overview shows "failed: <app>"). */
  CHECK_EQ_INT(td_apps_spawn("td-no-such-binary-xyz"), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_apps_spawn("/nonexistent/td-binary"), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_apps_spawn("/bin/true"), TD_OK);
  /* Bare names resolve through PATH (Desktop Entry Exec without a path). */
  char bare[600];
  snprintf(bare, sizeof(bare), "%s/beta", dir);
  FILE *bf = fopen(bare, "w");
  CHECK(bf != NULL);
  if (bf != NULL) {
    fputs("#!/bin/sh\nprintf beta >/dev/null\n", bf);
    fclose(bf);
  }
  CHECK_EQ_INT(chmod(bare, 0755), 0);
  char pathbuf[700];
  snprintf(pathbuf, sizeof(pathbuf), "PATH=%s:/usr/bin:/bin", dir);
  CHECK_EQ_INT(putenv(pathbuf), 0);
  CHECK_EQ_INT(td_apps_spawn("beta"), TD_OK);
  CHECK_EQ_INT(td_apps_spawn("no-such-tool-xyz"), TD_ERR_NOTFOUND);
  char spawn_marker[512];
  snprintf(spawn_marker, sizeof(spawn_marker), "%s/spawned", dir);
  char cmd[700];
  snprintf(cmd, sizeof(cmd), "printf ok > '%s'", spawn_marker);
  CHECK_EQ_INT(td_apps_spawn(cmd), TD_OK);
  int seen = 0;
  for (int i = 0; i < 200; i++) {
    if (access(spawn_marker, F_OK) == 0) {
      seen = 1;
      break;
    }
    usleep(10000);
  }
  CHECK(seen && "spawned command did not run");

  if (g_failures != 0) {
    fprintf(stderr, "test-apps-desktop: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-apps-desktop: ok\n");
  return 0;
}