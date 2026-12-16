/* td-tmg.c — TMG path/command models. */
#include "td-tmg.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static void copy_bounded(char *dst, size_t cap, const char *src) {
  if (cap == 0) {
    return;
  }
  size_t n = strlen(src);
  if (n >= cap) {
    n = cap - 1;
  }
  memcpy(dst, src, n);
  dst[n] = '\0';
}

static int normalize_abs(const char *in, char *out, size_t cap) {
  size_t stack[128];
  size_t depth = 0;
  size_t o = 0;
  if (in[0] != '/') {
    return TD_ERR_INVALID;
  }
  out[0] = '\0';
  const char *p = in;
  while (*p != '\0') {
    while (*p == '/') {
      p++;
    }
    if (*p == '\0') {
      break;
    }
    const char *s = p;
    while (*p != '\0' && *p != '/') {
      p++;
    }
    size_t n = (size_t)(p - s);
    if (n == 1 && s[0] == '.') {
      continue;
    }
    if (n == 2 && s[0] == '.' && s[1] == '.') {
      if (depth > 0) {
        o = stack[--depth];
        out[o] = '\0';
      }
      continue;
    }
    if (o + 1 + n >= cap || depth >= sizeof(stack) / sizeof(stack[0])) {
      return TD_ERR_NOMEM;
    }
    stack[depth++] = o;
    out[o++] = '/';
    memcpy(out + o, s, n);
    o += n;
    out[o] = '\0';
  }
  if (o == 0) {
    copy_bounded(out, cap, "/");
  }
  return TD_OK;
}

static int inside_root(const char *root, const char *path) {
  size_t rl = strlen(root);
  while (rl > 1 && root[rl - 1] == '/') {
    rl--;
  }
  if (rl == 1 && root[0] == '/') {
    return path[0] == '/';
  }
  if (strncmp(path, root, rl) != 0) {
    return 0;
  }
  return path[rl] == '\0' || path[rl] == '/';
}

int td_tmg_resolve_safe(const char *root, const char *rel, char *out,
                        size_t cap) {
  if (root == NULL || rel == NULL || out == NULL || cap == 0 ||
      root[0] != '/') {
    return TD_ERR_INVALID;
  }
  char root_norm[2048];
  if (normalize_abs(root, root_norm, sizeof(root_norm)) != TD_OK) {
    return TD_ERR_INVALID;
  }
  char joined[4096];
  int n;
  if (rel[0] == '/') {
    n = snprintf(joined, sizeof(joined), "%s", rel);
  } else {
    n = snprintf(joined, sizeof(joined), "%s/%s", root_norm, rel);
  }
  if (n < 0 || (size_t)n >= sizeof(joined)) {
    return TD_ERR_INVALID;
  }
  char resolved[4096];
  int rc = normalize_abs(joined, resolved, sizeof(resolved));
  if (rc != TD_OK) {
    return rc;
  }
  if (!inside_root(root_norm, resolved)) {
    return TD_ERR_INVALID;
  }
  if (strlen(resolved) >= cap) {
    return TD_ERR_NOMEM;
  }
  copy_bounded(out, cap, resolved);
  return TD_OK;
}

int td_tmg_rename_name_valid(const char *name) {
  if (name == NULL) {
    return 0;
  }
  size_t n = strlen(name);
  if (n == 0 || (n == 1 && name[0] == '.') ||
      (n == 2 && name[0] == '.' && name[1] == '.')) {
    return 0;
  }
  return strchr(name, '/') == NULL && strchr(name, '\\') == NULL;
}

int td_tmg_project_name(const char *path, char *out, size_t cap) {
  if (path == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  size_t n = strlen(path);
  while (n > 1 && path[n - 1] == '/') {
    n--;
  }
  if (n == 0) {
    return TD_ERR_INVALID;
  }
  const char *start = path;
  for (size_t i = 0; i < n; i++) {
    if (path[i] == '/') {
      start = path + i + 1;
    }
  }
  size_t len = (size_t)(path + n - start);
  if (len == 0 || len >= cap) {
    return len == 0 ? TD_ERR_INVALID : TD_ERR_NOMEM;
  }
  memcpy(out, start, len);
  out[len] = '\0';
  return TD_OK;
}

int td_tmg_is_project_root(int has_tme_dir, int has_tme, int has_tsl) {
  return has_tme_dir && (has_tme || has_tsl);
}

int td_tmg_tme_path(const char *project_path, int index, char *out,
                    size_t cap) {
  static const char *candidates[] = {
      "TME/tme/bin/tme", "TME/tme/bin/tme.cmd", "tme/bin/tme",
      "tme/bin/tme.cmd"};
  if (project_path == NULL || out == NULL || cap == 0 || index < 0 ||
      index > 3) {
    return TD_ERR_INVALID;
  }
  size_t pl = strlen(project_path);
  while (pl > 1 && project_path[pl - 1] == '/') {
    pl--;
  }
  int n = snprintf(out, cap, "%.*s/%s", (int)pl, project_path,
                   candidates[index]);
  if (n < 0 || (size_t)n >= cap) {
    return TD_ERR_NOMEM;
  }
  return TD_OK;
}

int td_tmg_build_output(const char *project_path, int index, char *out,
                        size_t cap) {
  static const char *candidates[] = {"build/index.html", "dist/index.html",
                                     "out/index.html"};
  if (project_path == NULL || out == NULL || cap == 0 || index < 0 ||
      index > 2) {
    return TD_ERR_INVALID;
  }
  size_t pl = strlen(project_path);
  while (pl > 1 && project_path[pl - 1] == '/') {
    pl--;
  }
  int n = snprintf(out, cap, "%.*s/%s", (int)pl, project_path,
                   candidates[index]);
  if (n < 0 || (size_t)n >= cap) {
    return TD_ERR_NOMEM;
  }
  return TD_OK;
}

static int push(td_tmg_argv *out, const char *arg) {
  if (out->argc >= TD_TMG_ARGV_MAX) {
    return TD_ERR_NOMEM;
  }
  size_t n = strlen(arg);
  if (n >= TD_TMG_ARG_MAX) {
    return TD_ERR_NOMEM;
  }
  memcpy(out->argv[out->argc], arg, n + 1);
  out->argc++;
  return TD_OK;
}

int td_tmg_build_args(td_tmg_argv *out, const char *cli) {
  if (out == NULL || cli == NULL || cli[0] == '\0') {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc = push(out, cli);
  if (rc == TD_OK) {
    rc = push(out, "build");
  }
  return rc;
}

int td_tmg_run_args(td_tmg_argv *out, const char *cli) {
  if (out == NULL || cli == NULL || cli[0] == '\0') {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc = push(out, cli);
  if (rc == TD_OK) {
    rc = push(out, "run");
  }
  return rc;
}

static int has_tsl_suffix(const char *file) {
  size_t n = strlen(file);
  if (n < 4) {
    return 0;
  }
  const char *tail = file + n - 4;
  return tail[0] == '.' &&
         tolower((unsigned char)tail[1]) == 't' &&
         tolower((unsigned char)tail[2]) == 's' &&
         tolower((unsigned char)tail[3]) == 'l';
}

int td_tmg_tsl_args(td_tmg_argv *out, const char *command, const char *file,
                    const char *output) {
  if (out == NULL || command == NULL || file == NULL ||
      !has_tsl_suffix(file)) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc = push(out, command);
  if (rc == TD_OK) {
    rc = push(out, file);
  }
  if (rc != TD_OK) {
    return rc;
  }
  if (strcmp(command, "build") == 0 && output != NULL && output[0] != '\0') {
    rc = push(out, "-o");
    if (rc == TD_OK) {
      rc = push(out, output);
    }
  }
  return rc;
}

int td_tmg_tool_valid(const char *tool) {
  if (tool == NULL) {
    return 0;
  }
  return strcmp(tool, "pixel") == 0 || strcmp(tool, "map") == 0 ||
         strcmp(tool, "tileset") == 0;
}