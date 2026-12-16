/* main.c — td-tmc entry point (phase M0.5: TMC models → native C).
 *
 * Modes:
 *   --version                     print the module version
 *   --desktop-catalog DIR         scan DIR recursively for .desktop entries,
 *                                 apply the App Center filters and print the
 *                                 visible catalog (id/name/categories/terminal)
 *   --mirror                      print the embedded DNF mirror presets
 *   --mirror-plan PRESET          print the fedora-direct.repo content that
 *                                 `PRESET` would install
 *   --classify urls               classify comma-separated [fedora] baseurls
 *                                 (prints the preset id, or `none`)
 *   (default)                     stub, prints a line
 */
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <signal.h>

#include "td-core.h"
#include "td-tmc.h"

#define MAX_APPS 512

typedef struct {
  td_tmc_app *items;
  size_t count;
  size_t cap;
} app_list;

static int read_file(const char *path, char **out, size_t *out_len) {
  FILE *f = fopen(path, "r");
  if (f == NULL) {
    return TD_ERR_IO;
  }
  if (fseek(f, 0, SEEK_END) != 0) {
    fclose(f);
    return TD_ERR_IO;
  }
  long end = ftell(f);
  if (end < 0 || end > 65536) {
    fclose(f);
    return TD_ERR_INVALID;
  }
  rewind(f);
  char *buf = malloc((size_t)end + 1);
  if (buf == NULL) {
    fclose(f);
    return TD_ERR_NOMEM;
  }
  size_t n = fread(buf, 1, (size_t)end, f);
  buf[n] = '\0';
  fclose(f);
  *out = buf;
  *out_len = n;
  return TD_OK;
}

static int app_list_push(app_list *list, const td_tmc_app *app) {
  if (list->count == list->cap) {
    size_t cap = list->cap == 0 ? 16 : list->cap * 2;
    td_tmc_app *items = realloc(list->items, cap * sizeof(*items));
    if (items == NULL) {
      return TD_ERR_NOMEM;
    }
    list->items = items;
    list->cap = cap;
  }
  list->items[list->count++] = *app;
  return TD_OK;
}

static const char *desktop_locale(void) {
  const char *loc = getenv("LC_MESSAGES");
  if (loc == NULL || loc[0] == '\0') {
    loc = getenv("LANG");
  }
  return loc != NULL ? loc : "en";
}

static int scan_dir(const char *root, const char *dir, int depth,
                    app_list *apps) {
  if (depth > 12) {
    return TD_OK;
  }
  DIR *d = opendir(dir);
  if (d == NULL) {
    return TD_OK;
  }
  struct dirent *ent;
  while ((ent = readdir(d)) != NULL) {
    if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
      continue;
    }
    char path[4096];
    int n = snprintf(path, sizeof(path), "%s/%s", dir, ent->d_name);
    if (n < 0 || (size_t)n >= sizeof(path)) {
      continue;
    }
    struct stat st;
    if (stat(path, &st) != 0) {
      continue;
    }
    if (S_ISDIR(st.st_mode)) {
      int rc = scan_dir(root, path, depth + 1, apps);
      if (rc != TD_OK) {
        closedir(d);
        return rc;
      }
      continue;
    }
    if (!S_ISREG(st.st_mode)) {
      continue;
    }
    size_t len = strlen(ent->d_name);
    if (len < 8 || strcmp(ent->d_name + len - 8, ".desktop") != 0) {
      continue;
    }

    char id[192];
    if (td_tmc_desktop_id(root, path, id, sizeof(id)) != TD_OK) {
      continue;
    }
    char *text = NULL;
    size_t text_len = 0;
    if (read_file(path, &text, &text_len) != TD_OK) {
      continue;
    }
    td_tmc_app app;
    int rc = td_tmc_desktop_parse(text, text_len, id, desktop_locale(),
                                  getenv("XDG_CURRENT_DESKTOP"), &app);
    free(text);
    if (rc != TD_OK) {
      continue;
    }
    if (app_list_push(apps, &app) != TD_OK) {
      closedir(d);
      return TD_ERR_NOMEM;
    }
  }
  closedir(d);
  return TD_OK;
}

static int cmp_app(const void *a, const void *b) {
  const td_tmc_app *aa = a;
  const td_tmc_app *bb = b;
  return strcmp(aa->id, bb->id);
}

static int cmd_desktop_catalog(const char *dir) {
  struct stat st;
  if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
    fprintf(stderr, "td-tmc: not a directory: %s\n", dir);
    return 3;
  }
  app_list apps = {0};
  int rc = scan_dir(dir, dir, 0, &apps);
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmc: scan failed (%d)\n", rc);
    free(apps.items);
    return 3;
  }
  qsort(apps.items, apps.count, sizeof(*apps.items), cmp_app);
  printf("apps=%zu\n", apps.count);
  for (size_t i = 0; i < apps.count; i++) {
    const td_tmc_app *a = &apps.items[i];
    printf("app id=%s name=%s categories=%s terminal=%d\n", a->id, a->name,
           a->categories, a->terminal);
  }
  free(apps.items);
  return 0;
}

static int cmd_mirror(void) {
  printf("mirrors=%zu\n", td_tmc_mirror_count());
  printf("default=%s\n", td_tmc_mirror_default());
  for (size_t i = 0; i < td_tmc_mirror_count(); i++) {
    const td_tmc_mirror *m = td_tmc_mirror_at(i);
    printf("mirror id=%s label=%s\n", m->id, m->label);
  }
  return 0;
}

static int cmd_mirror_plan(const char *preset) {
  static char out[16384];
  int rc = td_tmc_mirror_render(preset, out, sizeof(out));
  if (rc == TD_ERR_NOTFOUND) {
    fprintf(stderr, "td-tmc: unknown mirror preset: %s\n", preset);
    return 3;
  }
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmc: render failed (%d)\n", rc);
    return 3;
  }
  fputs(out, stdout);
  return 0;
}

static int cmd_classify(char *urls) {
  const char *items[64];
  size_t count = 0;
  char *p = urls;
  while (*p != '\0' && count < 64) {
    while (*p == ',') {
      p++;
    }
    if (*p == '\0') {
      break;
    }
    items[count++] = p;
    char *comma = strchr(p, ',');
    if (comma == NULL) {
      break;
    }
    *comma = '\0';
    p = comma + 1;
  }
  const char *id = td_tmc_mirror_classify(items, count);
  printf("preset=%s\n", id != NULL ? id : "none");
  return 0;
}

static int cmd_launch_plan(const char *file) {
  char *text = NULL;
  size_t text_len = 0;
  if (read_file(file, &text, &text_len) != TD_OK) {
    fprintf(stderr, "td-tmc: cannot read %s\n", file);
    return 3;
  }
  td_tmc_app app;
  int rc = td_tmc_desktop_parse(text, text_len, file, "en", NULL, &app);
  free(text);
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmc: not a launchable desktop entry (%d)\n", rc);
    return 3;
  }
  td_tmc_launch plan;
  rc = td_tmc_launch_plan(&app, file, getenv("TERMINAL"), &plan);
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmc: launch plan failed (%d)\n", rc);
    return 3;
  }
  printf("command=%s\n", plan.command);
  printf("argc=%zu\n", plan.argc);
  for (size_t i = 0; i < plan.argc; i++) {
    printf("arg%zu=%s\n", i, plan.args[i]);
  }
  printf("cwd=%s\n", plan.cwd[0] != '\0' ? plan.cwd : "-");
  printf("managed=%s\n", plan.managed_id[0] != '\0' ? plan.managed_id : "-");
  return 0;
}

static int cmd_blacklist(const char *file) {
  char *text = NULL;
  size_t text_len = 0;
  if (read_file(file, &text, &text_len) != TD_OK) {
    fprintf(stderr, "td-tmc: cannot read %s\n", file);
    return 3;
  }
  char ids[64][TD_TMC_ID_MAX];
  size_t count = 0;
  int rc = td_tmc_blacklist_parse(text, ids, 64, &count);
  free(text);
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmc: invalid blacklist (%d)\n", rc);
    return 3;
  }
  printf("blacklist=%zu\n", count);
  for (size_t i = 0; i < count; i++) {
    printf("id=%s\n", ids[i]);
  }
  if (td_tmc_blacklist_contains((const char(*)[TD_TMC_ID_MAX])ids, count,
                                "tms")) {
    printf("contains-tms=1\n");
  } else {
    printf("contains-tms=0\n");
  }
  return 0;
}

static int cmd_wayland(const char *dir) {
  char name[64];
  int rc = td_tmc_pick_wayland(dir, name, sizeof(name));
  if (rc == TD_ERR_NOTFOUND) {
    printf("wayland=none\n");
    return 0;
  }
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmc: wayland probe failed (%d)\n", rc);
    return 3;
  }
  printf("wayland=%s\n", name);
  return 0;
}

static int cmd_wallpaper_name(const char *value) {
  char name[256];
  int rc = td_tmc_safe_name(value, name, sizeof(name));
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmc: safe name failed (%d)\n", rc);
    return 3;
  }
  printf("safe=%s\n", name);
  return 0;
}

static int cmd_wallpaper_kind(const char *ext) {
  const char *kind = td_tmc_wallpaper_ext_kind(ext);
  printf("kind=%s\n", kind != NULL ? kind : "none");
  return 0;
}

static int cmd_wallpaper_id(const char *id) {
  printf("valid=%d\n", td_tmc_wallpaper_id_valid(id));
  return 0;
}

static int cmd_display_id(const char *id) {
  printf("valid=%d\n", td_tmc_display_id_valid(id));
  return 0;
}

/* Split `text` on `sep` into at most `max` fields (destructive). */
static size_t split_fields(char *text, char sep, char **fields, size_t max) {
  size_t n = 0;
  char *p = text;
  while (n < max) {
    fields[n++] = p;
    char *next = strchr(p, sep);
    if (next == NULL) {
      break;
    }
    *next = '\0';
    p = next + 1;
  }
  return n;
}

static int parse_wallpaper_model(int argc, char **argv, int cat_index,
                                 td_tmc_wallpaper *catalog,
                                 size_t *catalog_count,
                                 td_tmc_assignment_input *inputs,
                                 size_t *input_count) {
  if (argc <= cat_index) {
    fprintf(stderr, "td-tmc: missing wallpaper catalog\n");
    return 3;
  }
  *catalog_count = 0;
  char *items[TD_TMC_WP_MAX];
  size_t item_count =
      split_fields(argv[cat_index], ';', items, TD_TMC_WP_MAX);
  for (size_t i = 0; i < item_count; i++) {
    if (items[i][0] == '\0') {
      continue;
    }
    char *f[4];
    size_t nf = split_fields(items[i], '|', f, 4);
    if (nf != 4) {
      fprintf(stderr, "td-tmc: bad catalog item\n");
      return 3;
    }
    td_tmc_wallpaper *w = &catalog[(*catalog_count)++];
    snprintf(w->id, sizeof(w->id), "%s", f[0]);
    snprintf(w->name, sizeof(w->name), "%s", f[1]);
    snprintf(w->file, sizeof(w->file), "%s", f[2]);
    snprintf(w->kind, sizeof(w->kind), "%s", f[3]);
  }
  *input_count = 0;
  for (int a = cat_index + 1; a < argc && *input_count < TD_TMC_WP_MAX; a++) {
    char *f[3];
    size_t nf = split_fields(argv[a], '|', f, 3);
    if (nf < 2) {
      fprintf(stderr, "td-tmc: bad assignment\n");
      return 3;
    }
    inputs[*input_count].display_id = f[0];
    inputs[*input_count].id = f[1];
    inputs[*input_count].fit = nf >= 3 ? f[2] : NULL;
    (*input_count)++;
  }
  return 0;
}

static int cmd_wallpaper_plan(int argc, char **argv) {
  td_tmc_wallpaper catalog[TD_TMC_WP_MAX];
  td_tmc_assignment_input inputs[TD_TMC_WP_MAX];
  size_t catalog_count = 0;
  size_t input_count = 0;
  int rc = parse_wallpaper_model(argc, argv, 2, catalog, &catalog_count, inputs,
                                 &input_count);
  if (rc != 0) {
    return rc;
  }
  td_tmc_wallpaper_config config;
  rc = td_tmc_wallpaper_normalize(catalog, catalog_count, inputs, input_count,
                                  &config);
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmc: wallpaper config rejected (%d)\n", rc);
    return 3;
  }
  printf("version=1\n");
  printf("assignments=%zu\n", config.count);
  for (size_t i = 0; i < config.count; i++) {
    const td_tmc_assignment *a = &config.items[i];
    printf("assignment display=%s id=%s name=%s kind=%s fit=%s file=%s\n",
           a->display_id, a->id, a->name, a->kind, a->fit, a->file);
  }
  return 0;
}

static int cmd_wallpaper_save(int argc, char **argv) {
  if (argc < 5) {
    fprintf(stderr, "td-tmc: --wallpaper-save needs PATH FALLBACK CATALOG "
                    "[ASSIGN...]\n");
    return 3;
  }
  const char *path = argv[2];
  char *end = NULL;
  unsigned long long fallback = strtoull(argv[3], &end, 10);
  if (end == argv[3] || *end != '\0') {
    fprintf(stderr, "td-tmc: bad fallback revision\n");
    return 3;
  }
  td_tmc_wallpaper catalog[TD_TMC_WP_MAX];
  td_tmc_assignment_input inputs[TD_TMC_WP_MAX];
  size_t catalog_count = 0;
  size_t input_count = 0;
  int rc = parse_wallpaper_model(argc, argv, 4, catalog, &catalog_count, inputs,
                                 &input_count);
  if (rc != 0) {
    return rc;
  }
  td_tmc_wallpaper_config config;
  rc = td_tmc_wallpaper_normalize(catalog, catalog_count, inputs, input_count,
                                  &config);
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmc: wallpaper config rejected (%d)\n", rc);
    return 3;
  }
  unsigned long long revision = 0;
  rc = td_tmc_wallpaper_save(&config, path, fallback, &revision);
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmc: wallpaper save failed (%d)\n", rc);
    return 3;
  }
  printf("revision=%llu\n", revision);
  printf("saved=%s\n", path);
  return 0;
}

static int cmd_path_within(const char *root, const char *path) {
  printf("within=%d\n", td_tmc_path_within(root, path));
  return 0;
}

static const char *opt_env(const char *arg) {
  return (arg == NULL || strcmp(arg, "-") == 0) ? NULL : arg;
}

static int cmd_apps(void) {
  printf("apps=%zu\n", td_tmc_app_count());
  for (size_t i = 0; i < td_tmc_app_count(); i++) {
    const td_tmc_app_def *a = td_tmc_app_at(i);
    printf("app id=%s name=%s entry=%s launch=%s timeout=%u\n", a->id, a->name,
           a->entry, a->launch, a->timeout_ms);
  }
  return 0;
}

static int cmd_app_def(const char *id) {
  const td_tmc_app_def *a = td_tmc_app_find(id);
  if (a == NULL) {
    fprintf(stderr, "td-tmc: unknown app: %s\n", id);
    return 3;
  }
  printf("id=%s\nname=%s\nentry=%s\nlaunch=%s\ntimeout=%u\n", a->id, a->name,
         a->entry, a->launch, a->timeout_ms);
  return 0;
}

static int cmd_proc_identify(int argc, char **argv) {
  if (argc < 5) {
    fprintf(stderr, "td-tmc: --proc-identify needs APP EXE CWD [ARG...]\n");
    return 3;
  }
  const td_tmc_app_def *app = td_tmc_app_find(argv[2]);
  if (app == NULL) {
    fprintf(stderr, "td-tmc: unknown app: %s\n", argv[2]);
    return 3;
  }
  td_tmc_proc_info info;
  memset(&info, 0, sizeof(info));
  snprintf(info.exe, sizeof(info.exe), "%s", argv[3]);
  snprintf(info.cwd, sizeof(info.cwd), "%s", argv[4]);
  info.args = (const char *const *)(argv + 5);
  info.argc = (size_t)(argc - 5);

  const char *kind = td_tmc_identify(&info, app);
  printf("app=%s\n", app->id);
  printf("node=%d\n", td_tmc_is_node_runtime(info.exe));
  printf("path-match=%d\n", td_tmc_app_path_matches(info.exe, app->id));
  printf("kind=%s\n", kind != NULL ? kind : "none");
  return 0;
}

static int cmd_close_plan(int argc, char **argv) {
  td_tmc_stop_entry entries[64];
  size_t count = 0;
  for (int i = 2; i < argc && count < 64; i++) {
    char *colon = strrchr(argv[i], ':');
    if (colon == NULL || colon == argv[i]) {
      fprintf(stderr, "td-tmc: bad stop entry: %s\n", argv[i]);
      return 3;
    }
    *colon = '\0';
    entries[count].kind = argv[i];
    entries[count].pid = atoi(colon + 1);
    count++;
  }
  td_tmc_stop_entry out[64];
  size_t n = td_tmc_close_window_plan(entries, count, out, 64);
  printf("plan=%zu\n", n);
  for (size_t i = 0; i < n && i < 64; i++) {
    printf("entry kind=%s pid=%d\n", out[i].kind, out[i].pid);
  }
  return 0;
}

static int cmd_desktop_env(int argc, char **argv) {
  if (argc < 4) {
    fprintf(stderr, "td-tmc: --desktop-env needs RUNTIME UID [SESSION] "
                    "[WAYLAND] [DBUS]\n");
    return 3;
  }
  const char *runtime = opt_env(argv[2]);
  char *end = NULL;
  unsigned long uid = strtoul(argv[3], &end, 10);
  if (end == argv[3] || *end != '\0') {
    fprintf(stderr, "td-tmc: bad uid\n");
    return 3;
  }
  const char *session = argc > 4 ? opt_env(argv[4]) : NULL;
  const char *wayland = argc > 5 ? opt_env(argv[5]) : NULL;
  const char *dbus = argc > 6 ? opt_env(argv[6]) : NULL;

  td_tmc_desktop_env env;
  int rc = td_tmc_build_desktop_env(runtime, uid, session, wayland, dbus, &env);
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmc: desktop env failed (%d)\n", rc);
    return 3;
  }
  printf("env count=%zu\n", env.count);
  for (size_t i = 0; i < env.count; i++) {
    printf("env %s=%s\n", env.items[i].key, env.items[i].value);
  }
  return 0;
}

static int cmd_sha256(const char *text) {
  td_tmc_sha256 ctx;
  char hex[65];
  td_tmc_sha256_init(&ctx);
  td_tmc_sha256_update(&ctx, text, strlen(text));
  td_tmc_sha256_final(&ctx, hex);
  printf("sha256=%s\n", hex);
  return 0;
}

static int cmd_sha256_file(const char *path) {
  char hex[65];
  int rc = td_tmc_sha256_file(path, hex);
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmc: cannot hash %s\n", path);
    return 3;
  }
  printf("sha256=%s\n", hex);
  return 0;
}

static int cmd_proc_self(void) {
  td_tmc_proc proc;
  int rc = td_tmc_read_proc((int)getpid(), (unsigned long)getuid(), &proc);
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmc: cannot read own /proc entry (%d)\n", rc);
    return 3;
  }
  printf("pid=%d\n", proc.pid);
  printf("ppid=%d\n", proc.ppid);
  printf("uid=%lu\n", proc.uid);
  printf("argc=%zu\n", proc.argc);
  printf("exe=%s\n", proc.exe);
  printf("cwd=%s\n", proc.cwd);
  return 0;
}

static int cmd_services(void) {
  size_t max = 256;
  td_tmc_proc *procs = calloc(max, sizeof(*procs));
  if (procs == NULL) {
    return 3;
  }
  size_t count = 0;
  int rc = td_tmc_proc_snapshot((unsigned long)getuid(), procs, max, &count);
  if (rc != TD_OK) {
    free(procs);
    fprintf(stderr, "td-tmc: /proc snapshot failed (%d)\n", rc);
    return 3;
  }
  td_tmc_service services[TD_TMC_SERVICE_MAX];
  rc = td_tmc_services_snapshot(procs, count, services, TD_TMC_SERVICE_MAX);
  free(procs);
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmc: service grouping failed (%d)\n", rc);
    return 3;
  }
  size_t apps = td_tmc_app_count();
  if (apps > TD_TMC_SERVICE_MAX) {
    apps = TD_TMC_SERVICE_MAX;
  }
  printf("procs=%zu\n", count);
  printf("services=%zu\n", apps);
  for (size_t i = 0; i < apps; i++) {
    printf("service id=%s server=%zu ui=%zu launcher=%zu running=%d\n",
           services[i].id, services[i].server_count, services[i].ui_count,
           services[i].launcher_count, services[i].running);
  }
  return 0;
}

static int cmd_stop_plan(int argc, char **argv) {
  td_tmc_service svc;
  memset(&svc, 0, sizeof(svc));
  svc.id = "test";
  for (int i = 2; i < argc; i++) {
    char *colon = strrchr(argv[i], ':');
    if (colon == NULL || colon == argv[i]) {
      fprintf(stderr, "td-tmc: bad stop entry: %s\n", argv[i]);
      return 3;
    }
    *colon = '\0';
    int pid = atoi(colon + 1);
    if (strcmp(argv[i], "launcher") == 0 &&
        svc.launcher_count < TD_TMC_SERVICE_MAX) {
      svc.launcher_pids[svc.launcher_count++] = pid;
    } else if (strcmp(argv[i], "ui") == 0 &&
               svc.ui_count < TD_TMC_SERVICE_MAX) {
      svc.ui_pids[svc.ui_count++] = pid;
    } else if (strcmp(argv[i], "server") == 0 &&
               svc.server_count < TD_TMC_SERVICE_MAX) {
      svc.server_pids[svc.server_count++] = pid;
    }
  }
  td_tmc_stop_entry out[64];
  size_t n = td_tmc_stop_plan(&svc, out, 64);
  printf("plan=%zu\n", n);
  for (size_t i = 0; i < n && i < 64; i++) {
    printf("entry kind=%s pid=%d\n", out[i].kind, out[i].pid);
  }
  return 0;
}

static int cmd_lock_held(const char *path) {
  int held = td_tmc_lock_held(path);
  printf("held=%d\n", held);
  return 0;
}

static int cmd_catalog_json(const char *file) {
  char *text = NULL;
  size_t text_len = 0;
  if (read_file(file, &text, &text_len) != TD_OK) {
    fprintf(stderr, "td-tmc: cannot read %s\n", file);
    return 3;
  }
  td_tmc_wallpaper items[64];
  size_t count = 0;
  int rc = td_tmc_wallpaper_catalog_parse(text, items, 64, &count);
  free(text);
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmc: invalid wallpaper catalog (%d)\n", rc);
    return 3;
  }
  printf("items=%zu\n", count);
  for (size_t i = 0; i < count; i++) {
    printf("item id=%s name=%s file=%s kind=%s\n", items[i].id, items[i].name,
           items[i].file, items[i].kind);
  }
  return 0;
}

static int cmd_svg_safe(const char *file) {
  char *text = NULL;
  size_t text_len = 0;
  if (read_file(file, &text, &text_len) != TD_OK) {
    fprintf(stderr, "td-tmc: cannot read %s\n", file);
    return 3;
  }
  int safe = td_tmc_svg_safe(text, text_len);
  free(text);
  printf("safe=%d\n", safe);
  return 0;
}

static int cmd_spawn(int argc, char **argv) {
  if (argc < 4) {
    fprintf(stderr, "td-tmc: --spawn needs TIMEOUT_MS COMMAND [ARG...]\n");
    return 3;
  }
  unsigned timeout = (unsigned)strtoul(argv[2], NULL, 10);
  td_tmc_launch plan;
  memset(&plan, 0, sizeof(plan));
  snprintf(plan.command, sizeof(plan.command), "%s", argv[3]);
  for (int i = 4; i < argc && plan.argc < TD_TMC_ARGV_MAX; i++) {
    snprintf(plan.args[plan.argc], TD_TMC_ARG_MAX, "%s", argv[i]);
    plan.argc++;
  }
  char err[1024];
  int exit_status = -1;
  int pid = -1;
  int rc = td_tmc_spawn(&plan, NULL, timeout, err, sizeof(err), &exit_status,
                        &pid);
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmc: spawn failed (%d)\n", rc);
    return 3;
  }
  for (char *q = err; *q != '\0'; q++) {
    if (*q == '\n') {
      *q = '|';
    }
  }
  printf("exit=%d\n", exit_status);
  printf("stderr=%s\n", err);
  return 0;
}

static int cmd_serve(const char *apps_dir, const char *state_dir,
                    const char *port_text) {
  char *end = NULL;
  unsigned long port = strtoul(port_text, &end, 10);
  if (end == port_text || *end != '\0' || port > 65535) {
    fprintf(stderr, "td-tmc: bad port\n");
    return 3;
  }
  unsigned bound = 0;
  td_tmc_http_set_web_root(getenv("TD_TMC_WEB_DIR"));
  int fd = td_tmc_http_open(apps_dir, state_dir, (unsigned)port, &bound);
  if (fd < 0) {
    fprintf(stderr, "td-tmc: cannot bind 127.0.0.1:%lu\n", port);
    return 3;
  }
  printf("listening=%u\n", bound);
  fflush(stdout);
  int rc = td_tmc_http_run(fd, apps_dir, state_dir);
  close(fd);
  return rc == TD_OK ? 0 : 3;
}

int main(int argc, char **argv) {
  (void)td_core_module_info();

  if (argc >= 2 && strcmp(argv[1], "--version") == 0) {
    printf("td-tmc %s\n", TD_MODULE_VERSION);
    return 0;
  }
  if (argc >= 3 && strcmp(argv[1], "--desktop-catalog") == 0) {
    return cmd_desktop_catalog(argv[2]);
  }
  if (argc >= 2 && strcmp(argv[1], "--mirror") == 0) {
    return cmd_mirror();
  }
  if (argc >= 3 && strcmp(argv[1], "--mirror-plan") == 0) {
    return cmd_mirror_plan(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--classify") == 0) {
    return cmd_classify(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--launch-plan") == 0) {
    return cmd_launch_plan(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--blacklist") == 0) {
    return cmd_blacklist(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--wayland") == 0) {
    return cmd_wayland(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--wallpaper-name") == 0) {
    return cmd_wallpaper_name(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--wallpaper-kind") == 0) {
    return cmd_wallpaper_kind(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--wallpaper-id") == 0) {
    return cmd_wallpaper_id(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--display-id") == 0) {
    return cmd_display_id(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--wallpaper-plan") == 0) {
    return cmd_wallpaper_plan(argc, argv);
  }
  if (argc >= 5 && strcmp(argv[1], "--wallpaper-save") == 0) {
    return cmd_wallpaper_save(argc, argv);
  }
  if (argc >= 4 && strcmp(argv[1], "--path-within") == 0) {
    return cmd_path_within(argv[2], argv[3]);
  }
  if (argc >= 4 && strcmp(argv[1], "--desktop-env") == 0) {
    return cmd_desktop_env(argc, argv);
  }
  if (argc >= 5 && strcmp(argv[1], "--serve") == 0) {
    return cmd_serve(argv[2], argv[3], argv[4]);
  }
  if (argc >= 2 && strcmp(argv[1], "--apps") == 0) {
    return cmd_apps();
  }
  if (argc >= 3 && strcmp(argv[1], "--app-def") == 0) {
    return cmd_app_def(argv[2]);
  }
  if (argc >= 5 && strcmp(argv[1], "--proc-identify") == 0) {
    return cmd_proc_identify(argc, argv);
  }
  if (argc >= 2 && strcmp(argv[1], "--close-plan") == 0) {
    return cmd_close_plan(argc, argv);
  }
  if (argc >= 3 && strcmp(argv[1], "--sha256") == 0) {
    return cmd_sha256(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--sha256-file") == 0) {
    return cmd_sha256_file(argv[2]);
  }
  if (argc >= 2 && strcmp(argv[1], "--proc-self") == 0) {
    return cmd_proc_self();
  }
  if (argc >= 2 && strcmp(argv[1], "--services") == 0) {
    return cmd_services();
  }
  if (argc >= 2 && strcmp(argv[1], "--stop-plan") == 0) {
    return cmd_stop_plan(argc, argv);
  }
  if (argc >= 3 && strcmp(argv[1], "--lock-held") == 0) {
    return cmd_lock_held(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--catalog-json") == 0) {
    return cmd_catalog_json(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--svg-safe") == 0) {
    return cmd_svg_safe(argv[2]);
  }
  if (argc >= 4 && strcmp(argv[1], "--spawn") == 0) {
    return cmd_spawn(argc, argv);
  }
  printf("td-tmc %s: stub (models available via --desktop-catalog/--mirror/"
         "--mirror-plan/--classify/--launch-plan/--blacklist/--wayland/"
         "--wallpaper-name/--wallpaper-kind/--wallpaper-plan/--path-within)\n",
         TD_MODULE_VERSION);
  return 0;
}
