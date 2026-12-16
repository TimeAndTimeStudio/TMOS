/* td-session.c — session plan + lifecycle model (phase M6, plan 4.5.1/4.6.4).
 *
 * The session manager starts the desktop components in a fixed order, exports
 * the session environment and tears everything down in reverse.  This is the
 * pure plan + lifecycle model (no process spawning, D-Bus or systemd).  Pure
 * and testable.
 */
#include "td-core.h"

#include <stdlib.h>
#include <string.h>

struct td_component {
  char *name;
  char *exec;
  int required;
};

struct td_env_var {
  char *key;
  char *value;
};

struct td_session_plan {
  struct td_component *comps;
  uint32_t count;
  uint32_t cap;

  struct td_env_var *env;
  uint32_t env_count;
  uint32_t env_cap;

  td_session_state state;
};

static const char *const k_state_names[] = {
    [TD_SESSION_INACTIVE] = "inactive",
    [TD_SESSION_STARTING] = "starting",
    [TD_SESSION_RUNNING] = "running",
    [TD_SESSION_STOPPING] = "stopping",
    [TD_SESSION_STOPPED] = "stopped",
};

/* The default desktop session, in start order. */
static const struct {
  const char *name;
  const char *exec;
} k_default_plan[] = {
    {"compositor", "td-compositor"},
    {"shell", "td-shell"},
    {"settingsd", "td-settingsd"},
    {"tray", "td-trayd"},
    {"portal", "td-portal"},
};

td_session_plan *td_session_plan_create(void) {
  td_session_plan *p = calloc(1, sizeof(*p));
  if (p == NULL) {
    return NULL;
  }
  p->state = TD_SESSION_INACTIVE;
  return p;
}

static void comp_clear(struct td_component *c) {
  free(c->name);
  free(c->exec);
}

void td_session_plan_destroy(td_session_plan *p) {
  if (p == NULL) {
    return;
  }
  for (uint32_t i = 0; i < p->count; i++) {
    comp_clear(&p->comps[i]);
  }
  free(p->comps);
  for (uint32_t i = 0; i < p->env_count; i++) {
    free(p->env[i].key);
    free(p->env[i].value);
  }
  free(p->env);
  free(p);
}

static char *dup_str(const char *s) {
  size_t n = strlen(s);
  char *copy = malloc(n + 1);
  if (copy != NULL) {
    memcpy(copy, s, n + 1);
  }
  return copy;
}

int td_session_plan_add(td_session_plan *p, const char *name, const char *exec,
                        int required) {
  if (p == NULL || name == NULL || name[0] == '\0' || exec == NULL ||
      exec[0] == '\0') {
    return TD_ERR_INVALID;
  }
  char *nn = dup_str(name);
  char *ne = dup_str(exec);
  if (nn == NULL || ne == NULL) {
    free(nn);
    free(ne);
    return TD_ERR_NOMEM;
  }

  for (uint32_t i = 0; i < p->count; i++) {
    if (strcmp(p->comps[i].name, name) == 0) {
      comp_clear(&p->comps[i]);
      p->comps[i].name = nn;
      p->comps[i].exec = ne;
      p->comps[i].required = required ? 1 : 0;
      return TD_OK;
    }
  }

  if (p->count == p->cap) {
    uint32_t ncap = p->cap == 0 ? 8 : p->cap * 2;
    struct td_component *nc = realloc(p->comps, ncap * sizeof(*nc));
    if (nc == NULL) {
      free(nn);
      free(ne);
      return TD_ERR_NOMEM;
    }
    p->comps = nc;
    p->cap = ncap;
  }
  p->comps[p->count].name = nn;
  p->comps[p->count].exec = ne;
  p->comps[p->count].required = required ? 1 : 0;
  p->count++;
  return TD_OK;
}

int td_session_plan_default(td_session_plan *p) {
  if (p == NULL) {
    return TD_ERR_INVALID;
  }
  for (uint32_t i = 0; i < p->count; i++) {
    comp_clear(&p->comps[i]);
  }
  p->count = 0;
  for (size_t i = 0; i < sizeof(k_default_plan) / sizeof(k_default_plan[0]); i++) {
    int rc = td_session_plan_add(p, k_default_plan[i].name,
                                 k_default_plan[i].exec, 1);
    if (rc != TD_OK) {
      return rc;
    }
  }
  return TD_OK;
}

uint32_t td_session_plan_count(const td_session_plan *p) {
  return p != NULL ? p->count : 0;
}

static const char *comp_field(const td_session_plan *p, uint32_t i, int which) {
  if (p == NULL || i >= p->count) {
    return NULL;
  }
  return which == 0 ? p->comps[i].name : p->comps[i].exec;
}

const char *td_session_plan_name_at(const td_session_plan *p, uint32_t i) {
  return comp_field(p, i, 0);
}
const char *td_session_plan_exec_at(const td_session_plan *p, uint32_t i) {
  return comp_field(p, i, 1);
}

int td_session_plan_required_at(const td_session_plan *p, uint32_t i) {
  if (p == NULL || i >= p->count) {
    return -1;
  }
  return p->comps[i].required ? 1 : 0;
}

uint32_t td_session_plan_stop_pos(const td_session_plan *p, uint32_t start_pos) {
  uint32_t count = p != NULL ? p->count : 0;
  if (count == 0 || start_pos >= count) {
    return 0;
  }
  return count - 1 - start_pos;
}

int td_session_plan_set_env(td_session_plan *p, const char *key,
                            const char *value) {
  if (p == NULL || key == NULL || key[0] == '\0' || value == NULL) {
    return TD_ERR_INVALID;
  }
  char *nk = dup_str(key);
  char *nv = dup_str(value);
  if (nk == NULL || nv == NULL) {
    free(nk);
    free(nv);
    return TD_ERR_NOMEM;
  }
  for (uint32_t i = 0; i < p->env_count; i++) {
    if (strcmp(p->env[i].key, key) == 0) {
      free(p->env[i].value);
      p->env[i].value = nv;
      free(nk);
      return TD_OK;
    }
  }
  if (p->env_count == p->env_cap) {
    uint32_t ncap = p->env_cap == 0 ? 8 : p->env_cap * 2;
    struct td_env_var *ne = realloc(p->env, ncap * sizeof(*ne));
    if (ne == NULL) {
      free(nk);
      free(nv);
      return TD_ERR_NOMEM;
    }
    p->env = ne;
    p->env_cap = ncap;
  }
  p->env[p->env_count].key = nk;
  p->env[p->env_count].value = nv;
  p->env_count++;
  return TD_OK;
}

const char *td_session_plan_env(const td_session_plan *p, const char *key) {
  if (p == NULL || key == NULL) {
    return NULL;
  }
  for (uint32_t i = 0; i < p->env_count; i++) {
    if (strcmp(p->env[i].key, key) == 0) {
      return p->env[i].value;
    }
  }
  return NULL;
}

uint32_t td_session_plan_env_count(const td_session_plan *p) {
  return p != NULL ? p->env_count : 0;
}

const char *td_session_plan_env_key_at(const td_session_plan *p, uint32_t i) {
  if (p == NULL || i >= p->env_count) {
    return NULL;
  }
  return p->env[i].key;
}

const char *td_session_plan_env_value_at(const td_session_plan *p, uint32_t i) {
  if (p == NULL || i >= p->env_count) {
    return NULL;
  }
  return p->env[i].value;
}

int td_session_plan_default_env(td_session_plan *p) {
  if (p == NULL) {
    return TD_ERR_INVALID;
  }
  int rc = td_session_plan_set_env(p, "XDG_CURRENT_DESKTOP", "TD");
  if (rc == TD_OK) {
    rc = td_session_plan_set_env(p, "XDG_SESSION_TYPE", "wayland");
  }
  if (rc == TD_OK) {
    rc = td_session_plan_set_env(p, "XDG_SESSION_DESKTOP", "td");
  }
  if (rc == TD_OK) {
    rc = td_session_plan_set_env(p, "XDG_SESSION_CLASS", "user");
  }
  /* The desktop session's compositor listens on this name; children launched
   * from the shell (Settings, apps) inherit it instead of guessing wayland-0. */
  if (rc == TD_OK) {
    rc = td_session_plan_set_env(p, "WAYLAND_DISPLAY", "wayland-td");
  }
  return rc;
}

int td_session_plan_state(const td_session_plan *p) {
  return p != NULL ? (int)p->state : -1;
}

const char *td_session_state_name(int state) {
  if (state < 0 || state > TD_SESSION_STOPPED) {
    return NULL;
  }
  return k_state_names[state];
}

int td_session_plan_start(td_session_plan *p) {
  if (p == NULL) {
    return TD_ERR_INVALID;
  }
  if (p->state != TD_SESSION_INACTIVE && p->state != TD_SESSION_STOPPED) {
    return TD_ERR_BUSY;
  }
  p->state = TD_SESSION_STARTING;
  return TD_OK;
}

int td_session_plan_ready(td_session_plan *p) {
  if (p == NULL) {
    return TD_ERR_INVALID;
  }
  if (p->state != TD_SESSION_STARTING) {
    return TD_ERR_BUSY;
  }
  p->state = TD_SESSION_RUNNING;
  return TD_OK;
}

int td_session_plan_stop(td_session_plan *p) {
  if (p == NULL) {
    return TD_ERR_INVALID;
  }
  if (p->state != TD_SESSION_STARTING && p->state != TD_SESSION_RUNNING) {
    return TD_ERR_BUSY;
  }
  p->state = TD_SESSION_STOPPING;
  return TD_OK;
}

int td_session_plan_finish(td_session_plan *p) {
  if (p == NULL) {
    return TD_ERR_INVALID;
  }
  if (p->state != TD_SESSION_STOPPING) {
    return TD_ERR_BUSY;
  }
  p->state = TD_SESSION_STOPPED;
  return TD_OK;
}

/* --- session desktop entry --- */

const char *td_session_desktop_file(void) { return "td.desktop"; }

int td_session_desktop_entry(char *out, size_t cap, size_t *len) {
  static const char entry[] =
      "[Desktop Entry]\n"
      "Name=" TD_SESSION_DESKTOP_NAME "\n"
      "Comment=TMOS Desktop\n"
      "Exec=" TD_SESSION_EXEC "\n"
      "Type=Application\n"
      "DesktopNames=" TD_SESSION_DESKTOP_NAME "\n";
  size_t n = sizeof(entry) - 1;
  if (len != NULL) {
    *len = n;
  }
  if (out == NULL || cap < n + 1) {
    return TD_ERR_IO;
  }
  memcpy(out, entry, n + 1);
  return TD_OK;
}

/* Iterate the `key=value` lines of a named section.  The section state lives in
 * the iterator so it survives across calls. */
struct kv_iter {
  const char *text;
  size_t len;
  size_t pos;
  const char *section;
  size_t section_len;
  int in_section;
};

static void kv_init(struct kv_iter *it, const char *text, size_t len,
                    const char *section) {
  it->text = text;
  it->len = len;
  it->pos = 0;
  it->section = section;
  it->section_len = strlen(section);
  it->in_section = 0;
}

static int kv_next(struct kv_iter *it, const char **k, size_t *klen,
                   const char **v, size_t *vlen) {
  const char *text = it->text;
  size_t len = it->len;
  size_t i = it->pos;
  while (i < len) {
    size_t start = i;
    while (i < len && text[i] != '\n') {
      i++;
    }
    size_t end = i; /* line = [start, end) */
    if (i < len) {
      i++; /* skip the newline */
    }
    if (end > start && text[end - 1] == '\r') {
      end--;
    }
    size_t s = start;
    while (s < end && (text[s] == ' ' || text[s] == '\t')) {
      s++;
    }
    if (s < end && text[s] == '[') {
      it->in_section = 0;
      size_t e = s + 1;
      while (e < end && text[e] != ']') {
        e++;
      }
      if (e < end) {
        size_t name_len = e - (s + 1);
        if (name_len == it->section_len &&
            memcmp(text + s + 1, it->section, name_len) == 0) {
          it->in_section = 1;
        }
      }
      it->pos = i;
      continue;
    }
    if (!it->in_section || s >= end || text[s] == '#' || text[s] == ';') {
      it->pos = i;
      continue;
    }
    size_t eq = s;
    while (eq < end && text[eq] != '=') {
      eq++;
    }
    if (eq >= end) {
      it->pos = i;
      continue;
    }
    *k = text + s;
    *klen = eq - s;
    *v = text + eq + 1;
    *vlen = end - (eq + 1);
    it->pos = i;
    return 1;
  }
  it->pos = i;
  return 0;
}

/* Look up `key` in the named `section` of an INI-like text. */
static int ini_get(const char *text, size_t len, const char *section,
                   const char *key, const char **out, size_t *out_len) {
  if (text == NULL || key == NULL || section == NULL) {
    return TD_ERR_INVALID;
  }
  size_t key_len = strlen(key);
  struct kv_iter it;
  kv_init(&it, text, len, section);
  const char *k = NULL;
  const char *v = NULL;
  size_t klen = 0;
  size_t vlen = 0;
  while (kv_next(&it, &k, &klen, &v, &vlen)) {
    if (klen == key_len && memcmp(k, key, key_len) == 0) {
      if (out != NULL) {
        *out = v;
      }
      if (out_len != NULL) {
        *out_len = vlen;
      }
      return TD_OK;
    }
  }
  return TD_ERR_NOTFOUND;
}

int td_session_desktop_get(const char *text, size_t len, const char *key,
                           const char **out, size_t *out_len) {
  if (text == NULL || key == NULL) {
    return TD_ERR_INVALID;
  }
  return ini_get(text, len, "Desktop Entry", key, out, out_len);
}

static int value_equals(const char *v, size_t vlen, const char *want) {
  size_t n = strlen(want);
  return vlen == n && memcmp(v, want, n) == 0;
}

/* Does the `;`-separated list contain `want` (or equal it when unseparated)? */
static int list_has(const char *v, size_t vlen, const char *want) {
  size_t want_len = strlen(want);
  size_t i = 0;
  while (i <= vlen) {
    size_t start = i;
    while (i < vlen && v[i] != ';') {
      i++;
    }
    size_t seg_len = i - start;
    if (seg_len == want_len && memcmp(v + start, want, want_len) == 0) {
      return 1;
    }
    if (i >= vlen) {
      break;
    }
    i++; /* skip ';' */
  }
  return 0;
}

int td_session_desktop_validate(const char *text, size_t len) {
  if (text == NULL) {
    return TD_ERR_INVALID;
  }
  const char *v = NULL;
  size_t vlen = 0;

  if (td_session_desktop_get(text, len, "Name", &v, &vlen) != TD_OK ||
      vlen == 0) {
    return TD_ERR_INVALID;
  }
  if (td_session_desktop_get(text, len, "Exec", &v, &vlen) != TD_OK ||
      vlen == 0) {
    return TD_ERR_INVALID;
  }
  if (td_session_desktop_get(text, len, "Type", &v, &vlen) != TD_OK ||
      !value_equals(v, vlen, "Application")) {
    return TD_ERR_INVALID;
  }
  if (td_session_desktop_get(text, len, "DesktopNames", &v, &vlen) != TD_OK ||
      !list_has(v, vlen, TD_SESSION_DESKTOP_NAME)) {
    return TD_ERR_INVALID;
  }
  return TD_OK;
}

/* --- display-manager service --- */

const char *td_display_manager_service_file(void) {
  return TD_DISPLAY_MANAGER_SERVICE;
}

int td_display_manager_service_unit(char *out, size_t cap, size_t *len) {
  static const char unit[] =
      "[Unit]\n"
      "Description=TMOS Desktop display manager (greeter)\n"
      "After=systemd-user-sessions.service\n"
      "\n"
      "[Service]\n"
      "Type=simple\n"
      "ExecStart=/usr/bin/td-greeter\n"
      "Restart=on-failure\n"
      "\n"
      "[Install]\n"
      "WantedBy=graphical.target\n";
  size_t n = sizeof(unit) - 1;
  if (len != NULL) {
    *len = n;
  }
  if (out == NULL || cap < n + 1) {
    return TD_ERR_IO;
  }
  memcpy(out, unit, n + 1);
  return TD_OK;
}

int td_display_manager_service_validate(const char *text, size_t len) {
  if (text == NULL) {
    return TD_ERR_INVALID;
  }
  const char *v = NULL;
  size_t vlen = 0;

  if (ini_get(text, len, "Unit", "Description", &v, &vlen) != TD_OK ||
      vlen == 0) {
    return TD_ERR_INVALID;
  }
  if (ini_get(text, len, "Service", "ExecStart", &v, &vlen) != TD_OK ||
      vlen == 0) {
    return TD_ERR_INVALID;
  }
  if (ini_get(text, len, "Install", "WantedBy", &v, &vlen) != TD_OK ||
      vlen == 0) {
    return TD_ERR_INVALID;
  }
  return TD_OK;
}
