/* td-tmc.h — TMC (Time Mini Control Center) native models.
 *
 * Pure, testable ports of the web backend pieces that do not need a display:
 *   - the `.desktop` application catalog (App Center)
 *   - the DNF mirror presets and fedora-direct.repo rendering
 *
 * The UI/service slices build on these; no I/O is performed here.
 */
#ifndef TD_TMC_H
#define TD_TMC_H

#include <stddef.h>
#include <stdint.h>

#include "td-error.h"

/* One visible application entry parsed from a .desktop file. */
typedef struct {
  char id[192];
  char name[128];
  char comment[256];
  char icon[192];
  char exec[512];
  char working_directory[256];
  char categories[256];
  int terminal;
} td_tmc_app;

/* Parse one .desktop file's text.
 *
 * text/len     — file contents
 * file         — path used for the default id (basename without `.desktop`)
 * locale       — e.g. "th" or "en"; may be NULL
 * current_desktop — e.g. "TMOS:GNOME"; may be NULL
 * out          — filled on success (id set from `file`)
 *
 * Returns TD_OK when the entry is an Application that should be shown,
 * TD_ERR_NOTFOUND when it is filtered out (Hidden/NoDisplay/Type/OnlyShowIn/
 * NotShowIn), and TD_ERR_INVALID on malformed input.
 */
int td_tmc_desktop_parse(const char *text, size_t len, const char *file,
                         const char *locale, const char *current_desktop,
                         td_tmc_app *out);

/* The id of a .desktop path relative to the catalog root ("a/b.desktop"
 * becomes "a/b"). Writes a bounded string and returns TD_OK. */
int td_tmc_desktop_id(const char *root, const char *file, char *out,
                      size_t cap);

/* DNF mirror presets (embedded fallback, same values as config/mirrors.json). */
typedef struct {
  const char *id;
  const char *label;
  const char *releases;
  const char *updates;
  const char *cloud;
} td_tmc_mirror;

size_t td_tmc_mirror_count(void);
const td_tmc_mirror *td_tmc_mirror_at(size_t index);
const td_tmc_mirror *td_tmc_mirror_find(const char *id);
const char *td_tmc_mirror_default(void);

/* Classify the current [fedora] baseurls against the presets.
 * `urls` has `count` entries (unsorted). Returns the preset id or NULL when the
 * list matches no preset. */
const char *td_tmc_mirror_classify(const char *const *urls, size_t count);

/* Render the canonical fedora-direct.repo content for a preset.
 * `official` lists three failover sources; other presets list one.
 * Returns TD_OK, TD_ERR_NOTFOUND for an unknown preset, or TD_ERR_NOMEM if the
 * output buffer is too small. */
int td_tmc_mirror_render(const char *preset, char *out, size_t cap);

/* ------------------------------------------------------------------ */
/* launch planning (App Center "Launch" + terminal wrapping)          */

#define TD_TMC_ARGV_MAX 32
#define TD_TMC_ARG_MAX 512
#define TD_TMC_ID_MAX 192

typedef struct {
  char argv[TD_TMC_ARGV_MAX][TD_TMC_ARG_MAX];
  size_t argc;
} td_tmc_argv;

/* Parse a Desktop Entry Exec line (argv, not a shell command): quotes,
 * backslash escapes inside quotes, `%%` -> `%`, `%i` -> `--icon <icon>`,
 * drop tokens starting with `%f %F %u %U %d %D %n %N %c %k %v`, and expand
 * embedded `%c`/`%k`. Returns TD_OK, TD_ERR_INVALID for bad quoting or an
 * empty executable, TD_ERR_NOMEM when the argv buffers overflow. */
int td_tmc_exec_parse(const char *exec, const td_tmc_app *app,
                      const char *file, td_tmc_argv *out);

/* Match the TMC-managed launchers (`.../app(s)/<id>/run-<id>.sh`).
 * Returns the managed id or NULL. */
const char *td_tmc_managed_id(const char *executable);

typedef struct {
  char command[TD_TMC_ARG_MAX];
  char args[TD_TMC_ARGV_MAX][TD_TMC_ARG_MAX];
  size_t argc;
  char cwd[TD_TMC_ARG_MAX];        /* "" when the entry has no Path */
  char managed_id[32];             /* "" when this is not a managed app */
} td_tmc_launch;

/* Build the spawn plan: terminal apps wrap with `-e`, non-terminal apps use
 * argv[0]; `working_directory` resolves against dirname(file); managed ids are
 * detected only for non-terminal entries. */
int td_tmc_launch_plan(const td_tmc_app *app, const char *file,
                       const char *terminal_env, td_tmc_launch *out);

/* Parse a JSON array of strings (the TMC blacklist). Non-array JSON is
 * rejected; non-string elements are ignored. Returns TD_OK or TD_ERR_INVALID. */
int td_tmc_blacklist_parse(const char *json, char ids[][TD_TMC_ID_MAX],
                           size_t max, size_t *count);
int td_tmc_blacklist_contains(const char ids[][TD_TMC_ID_MAX], size_t count,
                              const char *id);

/* Pick the first `wayland-<digits>` socket name in runtime_dir (lexicographic,
 * matching the TMC server). Returns TD_OK with `out` filled, or
 * TD_ERR_NOTFOUND. */
int td_tmc_pick_wayland(const char *runtime_dir, char *out, size_t cap);

/* ------------------------------------------------------------------ */
/* wallpaper library model                                            */

#define TD_TMC_WP_ID_MAX 65        /* 64 lowercase hex + NUL */
#define TD_TMC_WP_NAME_MAX 192
#define TD_TMC_WP_FILE_MAX 512
#define TD_TMC_WP_KIND_MAX 16
#define TD_TMC_DISPLAY_ID_MAX 221  /* 220 chars + NUL */
#define TD_TMC_WP_MAX 64

typedef struct {
  char id[TD_TMC_WP_ID_MAX];
  char name[TD_TMC_WP_NAME_MAX];
  char file[TD_TMC_WP_FILE_MAX];
  char kind[TD_TMC_WP_KIND_MAX]; /* "image" | "video" | "animated" */
} td_tmc_wallpaper;

typedef struct {
  const char *display_id;
  const char *id;
  const char *fit; /* NULL/unknown -> "cover" */
} td_tmc_assignment_input;

typedef struct {
  char display_id[TD_TMC_DISPLAY_ID_MAX];
  char id[TD_TMC_WP_ID_MAX];
  char name[TD_TMC_WP_NAME_MAX];
  char file[TD_TMC_WP_FILE_MAX];
  char kind[TD_TMC_WP_KIND_MAX];
  char fit[8]; /* cover | contain | stretch */
} td_tmc_assignment;

typedef struct {
  td_tmc_assignment items[TD_TMC_WP_MAX];
  size_t count;
} td_tmc_wallpaper_config;

/* TMC `safeName`: basename, keep ASCII letters/digits and `._ -`, replace the
 * rest with `_`, drop leading dots, truncate to 128 bytes (not splitting a
 * UTF-8 sequence), fall back to "wallpaper" when empty. NFKC normalization is
 * approximated by passing UTF-8 bytes >= 0x80 through unchanged. */
int td_tmc_safe_name(const char *value, char *out, size_t cap);

/* Map a file extension (with or without the dot) to the TMC media kind:
 * "image", "video", "animated" (GIF) or NULL for unsupported formats. */
const char *td_tmc_wallpaper_ext_kind(const char *ext);

/* 64 lowercase hex characters (the sha256 wallpaper id). */
int td_tmc_wallpaper_id_valid(const char *id);

/* `^[a-zA-Z0-9:._-]{1,220}$` (the connector display id). */
int td_tmc_display_id_valid(const char *id);

/* Validate assignments against the catalog (TMC `normalizeConfig`): unique
 * display ids, known wallpaper ids, fit in cover/contain/stretch (default
 * cover). Returns TD_OK, TD_ERR_INVALID, TD_ERR_NOTFOUND (unknown id) or
 * TD_ERR_NOMEM (more than TD_TMC_WP_MAX assignments). */
int td_tmc_wallpaper_normalize(const td_tmc_wallpaper *catalog,
                               size_t catalog_count,
                               const td_tmc_assignment_input *inputs,
                               size_t input_count,
                               td_tmc_wallpaper_config *out);

/* Lexical `path == root || path starts with root + "/"` (TMC
 * `isAllowedAsset` root check). Returns 0/1. */
int td_tmc_path_within(const char *root, const char *path);

/* ------------------------------------------------------------------ */
/* desktop environment (TMC desktopEnvironment)                       */

#define TD_TMC_ENV_VARS 4
#define TD_TMC_ENV_KEY_MAX 40
#define TD_TMC_ENV_VALUE_MAX 1024

typedef struct {
  char key[TD_TMC_ENV_KEY_MAX];
  char value[TD_TMC_ENV_VALUE_MAX];
} td_tmc_env_var;

typedef struct {
  td_tmc_env_var items[TD_TMC_ENV_VARS];
  size_t count;
} td_tmc_desktop_env;

/* Build the launch-environment overrides TMC applies to desktop apps:
 *   XDG_RUNTIME_DIR          = runtime_env, else `/run/user/<uid>`
 *   XDG_SESSION_TYPE         = session_type_env, else "wayland"
 *   WAYLAND_DISPLAY          = wayland_env, else first `wayland-<digits>` in
 *                              the runtime dir
 *   DBUS_SESSION_BUS_ADDRESS = dbus_env, else `unix:path=<runtime>/bus` when a
 *                              Wayland display is known
 * NULL/empty arguments mean "unset". Returns TD_OK or TD_ERR_INVALID. */
int td_tmc_build_desktop_env(const char *runtime_env, unsigned long uid,
                             const char *session_type_env,
                             const char *wayland_env, const char *dbus_env,
                             td_tmc_desktop_env *out);

/* ------------------------------------------------------------------ */
/* native loopback JSON API                                           */

/* Bind 127.0.0.1:port; `*bound_port` receives the ephemeral port. */
int td_tmc_http_open(const char *apps_dir, const char *state_dir,
                     unsigned port, unsigned *bound_port);
/* Serve until SIGINT/SIGTERM (does not close `fd`). */
int td_tmc_http_run(int fd, const char *apps_dir, const char *state_dir);

/* Optional static root (the app bundle's web/ directory).  When set, GET
 * requests outside /api are served from it with traversal-safe resolution;
 * NULL keeps the JSON-only behaviour. */
void td_tmc_http_set_web_root(const char *dir);
int td_tmc_http_serve(const char *apps_dir, const char *state_dir,
                      unsigned port, unsigned *bound_port);

/* ------------------------------------------------------------------ */
/* managed app process identity / stop plans (TMC app-process.cjs)    */

typedef struct {
  const char *id;          /* tmc */
  const char *name;        /* TMC */
  const char *entry;       /* src/index.js */
  const char *launch;      /* run-tmc.sh */
  unsigned timeout_ms;     /* 10000 (TML 40000) */
} td_tmc_app_def;

size_t td_tmc_app_count(void);
const td_tmc_app_def *td_tmc_app_at(size_t index);
const td_tmc_app_def *td_tmc_app_find(const char *id);

typedef struct {
  char exe[512];           /* resolved /proc/<pid>/exe */
  char cwd[512];           /* resolved /proc/<pid>/cwd */
  const char *const *args; /* /proc/<pid>/cmdline */
  size_t argc;
} td_tmc_proc_info;

/* Fedora reports `/usr/bin/node-22`; accept `node`, `nodejs`, `node-22`,
 * `node-22.3.1` (case-insensitive basename). */
int td_tmc_is_node_runtime(const char *exe_basename);

/* Path component `<app>` preceded by `app`/`apps` (case-insensitive). */
int td_tmc_app_path_matches(const char *candidate, const char *app_id);

/* Classify a process as "server", "ui" or "launcher" for `app` (TMC's
 * identify order: server, then UI, then launcher). Returns NULL otherwise. */
const char *td_tmc_identify(const td_tmc_proc_info *info,
                            const td_tmc_app_def *app);

typedef struct {
  const char *kind;
  int pid;
} td_tmc_stop_entry;

/* TMC planCloseWindow: keep launcher/UI entries and drop server roots, in the
 * input order. Returns the number written (may exceed out_cap). */
size_t td_tmc_close_window_plan(const td_tmc_stop_entry *in, size_t count,
                                td_tmc_stop_entry *out, size_t out_cap);

/* ------------------------------------------------------------------ */
/* SHA-256 (wallpaper ids)                                            */

typedef struct {
  uint32_t state[8];
  uint64_t bitlen;
  unsigned char data[64];
  size_t datalen;
} td_tmc_sha256;

void td_tmc_sha256_init(td_tmc_sha256 *ctx);
void td_tmc_sha256_update(td_tmc_sha256 *ctx, const void *data, size_t len);
void td_tmc_sha256_final(td_tmc_sha256 *ctx, char hex[65]);
int td_tmc_sha256_file(const char *path, char hex[65]);

/* ------------------------------------------------------------------ */
/* /proc snapshot and service state                                   */

#define TD_TMC_PROC_ARGS 64
#define TD_TMC_PROC_ARG_MAX 512
#define TD_TMC_PROC_PATH_MAX 512
#define TD_TMC_SERVICE_MAX 16

typedef struct {
  int pid;
  int ppid;
  unsigned long long start_time;
  unsigned long uid;
  char exe[TD_TMC_PROC_PATH_MAX];
  char cwd[TD_TMC_PROC_PATH_MAX];
  char args[TD_TMC_PROC_ARGS][TD_TMC_PROC_ARG_MAX];
  const char *arg_ptrs[TD_TMC_PROC_ARGS];
  size_t argc;
} td_tmc_proc;

/* Read /proc/<pid> (stat/status/cmdline/exe/cwd) for `uid`. Returns TD_OK,
 * TD_ERR_NOTFOUND (gone or another uid) or TD_ERR_INVALID. */
int td_tmc_read_proc(int pid, unsigned long uid, td_tmc_proc *out);

/* Snapshot every numeric /proc entry owned by `uid`. Returns TD_OK,
 * TD_ERR_NOMEM when more than `max` processes exist, or TD_ERR_IO. */
int td_tmc_proc_snapshot(unsigned long uid, td_tmc_proc *out, size_t max,
                         size_t *count);

typedef struct {
  const char *id;
  int server_pids[TD_TMC_SERVICE_MAX];
  size_t server_count;
  int ui_pids[TD_TMC_SERVICE_MAX];
  size_t ui_count;
  int launcher_pids[TD_TMC_SERVICE_MAX];
  size_t launcher_count;
  int running;
} td_tmc_service;

/* Group a snapshot into per-app server/UI/launcher pids (app order). */
int td_tmc_services_snapshot(const td_tmc_proc *procs, size_t count,
                             td_tmc_service *out, size_t max);

/* stopPids order: launcher, UI, server, de-duplicated by pid. Returns the
 * number written (may exceed cap). */
size_t td_tmc_stop_plan(const td_tmc_service *svc, td_tmc_stop_entry *out,
                        size_t cap);

/* 1 when `path` has a live FLOCK entry in /proc/locks, 0 when not, <0 on a
 * filesystem error. */
int td_tmc_lock_held(const char *path);

/* ------------------------------------------------------------------ */
/* wallpaper catalog JSON / SVG scan                                  */

/* Parse a JSON array of objects; string fields id/name/file/kind are read and
 * entries without a string id are ignored. Returns TD_OK or TD_ERR_INVALID. */
int td_tmc_wallpaper_catalog_parse(const char *json, td_tmc_wallpaper *items,
                                   size_t max, size_t *count);

/* Serialize a normalized config as JSON (2-space indent, trailing newline). */
int td_tmc_wallpaper_config_json(const td_tmc_wallpaper_config *config,
                                 unsigned long long revision, char *out,
                                 size_t cap);

/* Save atomically (temp + rename, mode 0600) after creating the parent
 * directory (mode 0700). The revision is the existing file's revision + 1, or
 * `fallback_revision` when the file is absent/unreadable. */
int td_tmc_wallpaper_save(const td_tmc_wallpaper_config *config,
                          const char *path,
                          unsigned long long fallback_revision,
                          unsigned long long *out_revision);

/* TMC SVG safety scan: `<svg...` in the first 4096 bytes and none of the
 * script/foreignObject/inline-event/javascript/@import/cross-origin url()/
 * href forms. Returns 1 when safe, 0 otherwise. */
int td_tmc_svg_safe(const char *svg, size_t len);

/* ------------------------------------------------------------------ */
/* spawn                                                              */

/* Spawn `plan->command` with `plan->args`, applying env overrides and the
 * plan cwd. Captures stderr (bounded into `err`) and waits up to `timeout_ms`
 * (0 = 5000 ms) before SIGKILL. Returns TD_OK when the child was spawned;
 * `*exit_status` is its exit code (or -1 when killed/failed). */
int td_tmc_spawn(const td_tmc_launch *plan, const td_tmc_desktop_env *env,
                 unsigned timeout_ms, char *err, size_t errcap,
                 int *exit_status, int *pid_out);

/* Fork/exec without waiting (new session, stdio -> /dev/null, env overrides,
 * plan cwd). Returns TD_OK and the child pid; SIGCHLD should be ignored by the
 * server so children are reaped automatically. */
int td_tmc_spawn_detached(const td_tmc_launch *plan,
                          const td_tmc_desktop_env *env, int *pid_out);

#endif /* TD_TMC_H */
