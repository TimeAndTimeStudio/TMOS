/* td-tmgit.h — TMGit (git server) native core models.
 *
 * Pure ports of the server's validation and git command construction:
 *   - repository names / resolved paths (SPEC §9.1)
 *   - upload file paths (SPEC §12-style path safety)
 *   - upload size/count/message limits
 *   - argv for the git CLI (init/status/add/commit/log/rev-parse/tags/archive)
 *
 * No process or filesystem access happens here.
 */
#ifndef TD_TMGIT_H
#define TD_TMGIT_H

#include <stddef.h>

#include "td-error.h"

#define TD_TMGIT_NAME_MAX 64
#define TD_TMGIT_PATH_MAX 1024
#define TD_TMGIT_ARGV_MAX 16
#define TD_TMGIT_ARG_MAX 512

typedef struct {
  char argv[TD_TMGIT_ARGV_MAX][TD_TMGIT_ARG_MAX];
  size_t argc;
} td_tmgit_argv;

/* SPEC §9.1: trim; `^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$`; no trailing '.', no
 * `.git` suffix; not a Windows reserved device name; printable ASCII only.
 * Writes the trimmed name. Returns TD_OK or TD_ERR_INVALID. */
int td_tmgit_validate_name(const char *name, char *out, size_t cap);

/* Resolve `<root>/<name>` after validate_name and reject anything that would
 * escape the root (absolute/`..`). Returns TD_OK/INVALID/NOMEM. */
int td_tmgit_resolve_repo(const char *root, const char *name, char *out,
                          size_t cap);

/* Upload/tracked path: 1..1024 bytes, no control chars or backslash, not
 * absolute, no drive prefix, no empty/"."/".."/".git" segment, and each
 * segment <= 255 bytes. Returns TD_OK or TD_ERR_INVALID. */
int td_tmgit_validate_path(const char *path);

/* Server defaults (config.js). */
typedef struct {
  unsigned port;
  char host[64];
  unsigned max_file_mb;
  unsigned max_total_mb;
  unsigned max_release_asset_gb;
  unsigned max_files;
  unsigned max_message_length;
  unsigned git_timeout_ms;
  char repo_name_pattern[80];
  char commit_name[64];
  char commit_email[128];
} td_tmgit_config;

void td_tmgit_config_defaults(td_tmgit_config *out);

/* Upload limits: count in 1..max_files, each file <= max_file_mb, total <=
 * max_total_mb. `file_bytes` may be NULL when file_count is 0. */
int td_tmgit_check_upload(const td_tmgit_config *cfg, size_t file_count,
                          unsigned long long total_bytes,
                          const unsigned long long *file_bytes);

/* Normalize the commit/upload message: NULL/blank -> "Upload: N file(s)";
 * CRLF -> LF; trim; reject longer than max_message_length bytes. */
int td_tmgit_upload_message(const char *message, size_t file_count,
                            unsigned max_length, char *out, size_t cap);

/* git argv builders. All return TD_OK or TD_ERR_NOMEM. Commit-producing
 * builders inject the TMGit identity and `core.hooksPath=/dev/null`. */
int td_tmgit_args_init(td_tmgit_argv *out);
int td_tmgit_args_status(td_tmgit_argv *out);
int td_tmgit_args_add(td_tmgit_argv *out);
int td_tmgit_args_commit(td_tmgit_argv *out);
int td_tmgit_args_commit_empty(td_tmgit_argv *out);
int td_tmgit_args_log(td_tmgit_argv *out, unsigned limit, unsigned skip);
int td_tmgit_args_rev_parse(td_tmgit_argv *out, const char *rev);
int td_tmgit_args_tag_create(td_tmgit_argv *out, const char *tag,
                             const char *sha);
int td_tmgit_args_tag_delete(td_tmgit_argv *out, const char *tag);
int td_tmgit_args_archive(td_tmgit_argv *out, const char *format,
                          const char *prefix, const char *tree);

/* ------------------------------------------------------------------ */
/* repository operations (git CLI)                                    */

typedef struct {
  char path[TD_TMGIT_PATH_MAX];
  unsigned long long size;
  char sha[41];
} td_tmgit_file;

int td_tmgit_args_config(td_tmgit_argv *out, const char *key,
                         const char *value);

/* 1 when `<dir>/.git` is a directory. */
int td_tmgit_is_repo(const char *dir);

/* Run `git <args>` in `dir`; `input` (when non-NULL) is written to stdin.
 * Captures stdout/stderr (bounded) and the exit code, killing the child after
 * 30 s. Returns TD_OK when the process ran, TD_ERR_IO when it could not. */
int td_tmgit_run_git(const char *dir, const td_tmgit_argv *args,
                     const char *input, char *out, size_t outcap, char *err,
                     size_t errcap, int *exit_code, size_t *out_len);

/* init --initial-branch=main + core.autocrlf=false + remove .git/hooks. */
int td_tmgit_init_repo(const char *dir, char *err, size_t errcap);

/* Stage the whole working tree (`git add -A`). */
int td_tmgit_add_all(const char *dir, char *err, size_t errcap);

/* Commit with the TMGit identity, message on stdin (`-F -`). */
int td_tmgit_commit(const char *dir, const char *message, char *err,
                    size_t errcap);

/* Blobs of HEAD from `git ls-tree -r -l -z HEAD`, sorted by path. */
int td_tmgit_head_files(const char *dir, td_tmgit_file *out, size_t max,
                        size_t *count, char *err, size_t errcap);

/* Create `<root>/<name>` with an initial empty commit; writes the path. */
int td_tmgit_create_repo(const char *root, const char *name, char *out,
                         size_t cap, char *err, size_t errcap);

/* ------------------------------------------------------------------ */
/* repository summaries / history / file writes                       */

typedef struct {
  char name[TD_TMGIT_NAME_MAX + 1];
  unsigned commits;
  int has_last;
  char hash[41];
  char short_hash[16];
  char subject[256];
  char date[40];
} td_tmgit_repo;

typedef struct {
  char hash[41];
  char short_hash[16];
  char author[128];
  char date[64];
  char parents[256];
  char subject[512];
} td_tmgit_commit_record;

/* Summary of one repository (commit count + newest commit). */
int td_tmgit_repo_summary(const char *data_dir, const char *name,
                          td_tmgit_repo *out, char *err,
                          size_t errcap);

/* Every `<data_dir>/repos/<name>` with a `.git` directory, sorted by name. */
int td_tmgit_list_repos(const char *data_dir, td_tmgit_repo *out,
                        size_t max, size_t *count, char *err, size_t errcap);

/* `git log -n limit --skip skip` parsed into commit records. */
int td_tmgit_history(const char *dir, unsigned limit, unsigned skip,
                     td_tmgit_commit_record *out, size_t max, size_t *count, char *err,
                     size_t errcap);

/* Write `data` to `<repo_dir>/<rel>` after validating the path and refusing
 * symlinked parent directories; creates parent directories. */
int td_tmgit_write_file(const char *repo_dir, const char *rel, const char *data,
                        size_t len, char *err, size_t errcap);

/* HTTP server (127.0.0.1); serves the JSON API until SIGINT/SIGTERM. Prints
 * nothing itself: `*bound_port` receives the actual port (0 = ephemeral). */
int td_tmgit_http_serve(const char *data_dir, unsigned port,
                        unsigned *bound_port);
/* Split form: bind now (so the caller can print the ephemeral port), then run
 * the blocking accept loop on the returned fd (`http_run` does not close). */
int td_tmgit_http_open(const char *data_dir, unsigned port,
                       unsigned *bound_port);
int td_tmgit_http_run(int fd, const char *data_dir);

/* Embedded single-page UI (no node, no external files): GET / and
 * /index.html serve the page, /assets/app.css and /assets/app.js the assets.
 * The strings are static and never NULL. */
const char *td_tmgit_ui_index(void);
const char *td_tmgit_ui_css(void);
const char *td_tmgit_ui_js(void);

#endif /* TD_TMGIT_H */