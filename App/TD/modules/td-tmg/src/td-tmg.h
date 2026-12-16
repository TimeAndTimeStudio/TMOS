/* td-tmg.h — TMG (game IDE) native core models. */
#ifndef TD_TMG_H
#define TD_TMG_H

#include <stddef.h>

#include "td-error.h"

#define TD_TMG_ARGV_MAX 8
#define TD_TMG_ARG_MAX 1024

typedef struct {
  char argv[TD_TMG_ARGV_MAX][TD_TMG_ARG_MAX];
  size_t argc;
} td_tmg_argv;

/* file-system.js resolveSafe (lexical part): normalize `<root>/<rel>` and
 * reject results outside root. Root must be absolute. */
int td_tmg_resolve_safe(const char *root, const char *rel, char *out,
                        size_t cap);

/* rename() new name: non-empty, not "."/"..", no '/' or '\\'. */
int td_tmg_rename_name_valid(const char *name);

/* Basename of a normalized path (trailing slashes stripped). */
int td_tmg_project_name(const char *path, char *out, size_t cap);

/* findProjectRoot rule: `<dir>/TME` exists and contains `tme` or `TSL`. */
int td_tmg_is_project_root(int has_tme_dir, int has_tme, int has_tsl);

/* findTmeCli candidates, in order:
 *   TME/tme/bin/tme, TME/tme/bin/tme.cmd, tme/bin/tme, tme/bin/tme.cmd */
int td_tmg_tme_path(const char *project_path, int index, char *out,
                    size_t cap);

/* findBuildOutput candidates: build/index.html, dist/index.html,
 * out/index.html. */
int td_tmg_build_output(const char *project_path, int index, char *out,
                        size_t cap);

/* `<cli> build` / `<cli> run` argv. */
int td_tmg_build_args(td_tmg_argv *out, const char *cli);
int td_tmg_run_args(td_tmg_argv *out, const char *cli);

/* TSL CLI argv:
 *   build <file.tsl> [-o <out.js>]
 *   check <file.tsl>
 *   run   <file.tsl>
 * Files must end in .tsl. */
int td_tmg_tsl_args(td_tmg_argv *out, const char *command, const char *file,
                    const char *output);

/* Tool whitelist: pixel | map | tileset. */
int td_tmg_tool_valid(const char *tool);

#define TD_TMG_CLI_MAX 1024
#define TD_TMG_BUILD_OUTPUT_MAX (64u * 1024u)

/* Result of `<tme> build` in a project (build.js runBuild). Text buffers are
 * NUL-terminated and owned by the result; `*_total` counts the bytes the
 * child actually produced, `*_len` what was kept. */
typedef struct {
  int success;      /* exited with status 0 */
  int exit_code;    /* exit status, or 128 + signal */
  char cli[TD_TMG_CLI_MAX];
  char *stdout_text;
  size_t stdout_len;
  size_t stdout_total;
  char *stderr_text;
  size_t stderr_len;
  size_t stderr_total;
} td_tmg_build_result;

void td_tmg_build_result_free(td_tmg_build_result *r);

int td_tmg_find_tme_cli(const char *project_path, char *out, size_t cap);

/* Run the project's TME CLI `build` with cwd = project path, no shell, a
 * bounded 64 KiB capture per stream and a 300 s alarm. Returns TD_OK when the
 * child ran (check `success`), TD_ERR_NOTFOUND when no CLI exists,
 * TD_ERR_INVALID for a bad project path and TD_ERR_IO when it cannot start. */
int td_tmg_build_run(const char *project_path, td_tmg_build_result *result,
                     char *err, size_t errcap);

/* Loopback JSON API for the native IDE UI. It exposes the path/argv rules and
 * the TME/TSL command lines only: this image ships no TME and no TSL compiler,
 * so no route here spawns a process (`td_tmg_build_run` stays CLI-only).
 * Returns the listening fd, or -1; `*bound` receives the ephemeral port. */
int td_tmg_http_open(unsigned port, unsigned *bound);
/* Serve until SIGINT/SIGTERM. */
int td_tmg_http_run(int listen_fd);

#endif /* TD_TMG_H */