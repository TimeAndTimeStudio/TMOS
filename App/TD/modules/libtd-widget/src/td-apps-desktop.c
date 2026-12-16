/* td-apps-desktop.c — load real .desktop entries + app-grid allowlist (M4).
 *
 * Minimal INI reader for `[Desktop Entry]` files: takes Name, Exec, Type and
 * skips NoDisplay/Hidden entries.  The shell Overview uses this so the app grid
 * is not hard-coded; the unit/fixture tests feed it a temporary directory.
 */
#include "td-widget.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-error.h"

static char *trim(char *s) {
  while (*s != '\0' && isspace((unsigned char)*s)) {
    s++;
  }
  char *end = s + strlen(s);
  while (end > s && isspace((unsigned char)end[-1])) {
    end--;
  }
  *end = '\0';
  return s;
}

/* Parse one .desktop file.  Returns 1 when an app was added, 0 to skip. */
static int parse_desktop_file(td_apps *a, const char *path) {
  FILE *f = fopen(path, "r");
  if (f == NULL) {
    return 0;
  }
  char line[512];
  int in_entry = 0;
  int skip = 0;
  int is_app = 0;
  char name[128] = "";
  char exec[256] = "";
  while (fgets(line, sizeof(line), f) != NULL) {
    char *t = trim(line);
    if (t[0] == '\0' || t[0] == '#') {
      continue;
    }
    if (t[0] == '[') {
      in_entry = strcmp(t, "[Desktop Entry]") == 0;
      continue;
    }
    if (!in_entry) {
      continue;
    }
    char *eq = strchr(t, '=');
    if (eq == NULL) {
      continue;
    }
    *eq = '\0';
    char *key = trim(t);
    char *val = trim(eq + 1);
    if (strcmp(key, "Type") == 0) {
      is_app = strcmp(val, "Application") == 0;
    } else if (strcmp(key, "Name") == 0) {
      snprintf(name, sizeof(name), "%s", val);
    } else if (strcmp(key, "Exec") == 0) {
      snprintf(exec, sizeof(exec), "%s", val);
    } else if (strcmp(key, "NoDisplay") == 0 || strcmp(key, "Hidden") == 0) {
      if (strcmp(val, "true") == 0 || strcmp(val, "1") == 0) {
        skip = 1;
      }
    }
  }
  fclose(f);
  if (!is_app || skip || name[0] == '\0') {
    return 0;
  }
  const char *base = strrchr(path, '/');
  base = base != NULL ? base + 1 : path;
  char id[128];
  snprintf(id, sizeof(id), "%.120s", base);
  char *dot = strstr(id, ".desktop");
  if (dot != NULL) {
    *dot = '\0';
  }
  return td_apps_add(a, id, name, exec[0] != '\0' ? exec : NULL) == TD_OK ? 1 : 0;
}

int td_apps_load_dir(td_apps *a, const char *dir) {
  if (a == NULL || dir == NULL) {
    return TD_ERR_INVALID;
  }
  DIR *d = opendir(dir);
  if (d == NULL) {
    return TD_ERR_NOTFOUND;
  }
  int added = 0;
  struct dirent *e;
  while ((e = readdir(d)) != NULL) {
    size_t n = strlen(e->d_name);
    if (n < 9 || strcmp(e->d_name + n - 8, ".desktop") != 0) {
      continue;
    }
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
    added += parse_desktop_file(a, path);
  }
  closedir(d);
  return added >= 0 ? TD_OK : TD_ERR_IO;
}

int td_appgrid_load_file(td_appgrid *g, const char *path) {
  if (g == NULL || path == NULL) {
    return TD_ERR_INVALID;
  }
  FILE *f = fopen(path, "r");
  if (f == NULL) {
    return TD_ERR_NOTFOUND;
  }
  char *buf = NULL;
  size_t len = 0;
  size_t cap = 0;
  char chunk[4096];
  size_t n;
  while ((n = fread(chunk, 1, sizeof(chunk), f)) > 0) {
    if (len + n + 1 > cap) {
      size_t ncap = (cap == 0 ? 4096 : cap * 2);
      while (ncap < len + n + 1) {
        ncap *= 2;
      }
      char *nb = realloc(buf, ncap);
      if (nb == NULL) {
        free(buf);
        fclose(f);
        return TD_ERR_NOMEM;
      }
      buf = nb;
      cap = ncap;
    }
    memcpy(buf + len, chunk, n);
    len += n;
  }
  fclose(f);
  if (buf == NULL) {
    return TD_ERR_INVALID;
  }
  buf[len] = '\0';
  int rc = td_appgrid_parse(g, buf, len);
  free(buf);
  return rc;
}