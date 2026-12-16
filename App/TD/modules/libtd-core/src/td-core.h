/* td-core.h — umbrella public header for libtd-core. */
#ifndef TD_CORE_H
#define TD_CORE_H

#include <sys/types.h>

#include "td-error.h"
#include "td-log.h"
#include "td-loop.h"
#include "td-module.h"
#include "td-util.h"

/* The ABI this library promises at load time (mirrors module.conf abi_version). */
#define TD_CORE_ABI_VERSION 1u

/* Each module exports exactly one info accessor named after itself. */
TD_MODULE_DECLARE(td_core_module_info);

/* --- session plan + lifecycle (plan 4.5.1 `td-session`, 4.6.4) ---
 *
 * The session manager starts the desktop components in a fixed order, exports
 * the session environment and tears everything down in reverse.  This is the
 * pure plan + lifecycle model: no process spawning, no D-Bus, no systemd. */

#define TD_SESSION_NAME_MAX 64
#define TD_SESSION_EXEC_MAX 256

typedef struct td_session_plan td_session_plan;

td_session_plan *td_session_plan_create(void);
void td_session_plan_destroy(td_session_plan *p);

/* The default desktop plan, in start order: compositor, shell, settingsd,
 * tray, portal.  All are required.  Resets any existing components. */
int td_session_plan_default(td_session_plan *p);

/* Components.  `name` and `exec` are required (empty/NULL -> TD_ERR_INVALID);
 * `required` marks a component the session cannot run without.  A duplicate
 * name replaces the existing component in place. */
int td_session_plan_add(td_session_plan *p, const char *name, const char *exec,
                        int required);

uint32_t td_session_plan_count(const td_session_plan *p);
const char *td_session_plan_name_at(const td_session_plan *p, uint32_t i);
const char *td_session_plan_exec_at(const td_session_plan *p, uint32_t i);
/* 1/0 for `required`, or -1 when i is out of range. */
int td_session_plan_required_at(const td_session_plan *p, uint32_t i);
/* Position in the stop order for `start_pos`: count-1-start_pos (teardown is
 * the reverse of start-up).  Returns a uint32_t; out-of-range inputs are the
 * caller's responsibility. */
uint32_t td_session_plan_stop_pos(const td_session_plan *p, uint32_t start_pos);

/* Environment (key/value pairs, insertion order). */
int td_session_plan_set_env(td_session_plan *p, const char *key,
                            const char *value);
const char *td_session_plan_env(const td_session_plan *p, const char *key);
uint32_t td_session_plan_env_count(const td_session_plan *p);
const char *td_session_plan_env_key_at(const td_session_plan *p, uint32_t i);
const char *td_session_plan_env_value_at(const td_session_plan *p, uint32_t i);
/* Set the standard session variables: XDG_CURRENT_DESKTOP=TD,
 * XDG_SESSION_TYPE=wayland, XDG_SESSION_DESKTOP=td, XDG_SESSION_CLASS=user. */
int td_session_plan_default_env(td_session_plan *p);

/* Lifecycle FSM: INACTIVE -> STARTING -> RUNNING -> STOPPING -> STOPPED. */
typedef enum {
  TD_SESSION_INACTIVE = 0,
  TD_SESSION_STARTING,
  TD_SESSION_RUNNING,
  TD_SESSION_STOPPING,
  TD_SESSION_STOPPED,
} td_session_state;

int td_session_plan_state(const td_session_plan *p); /* -1 when p is NULL */
/* Canonical name ("inactive"/"starting"/"running"/"stopping"/"stopped"), or
 * NULL for an unknown state. */
const char *td_session_state_name(int state);

int td_session_plan_start(td_session_plan *p);  /* INACTIVE/STOPPED -> STARTING */
int td_session_plan_ready(td_session_plan *p);  /* STARTING -> RUNNING */
int td_session_plan_stop(td_session_plan *p);   /* STARTING/RUNNING -> STOPPING */
int td_session_plan_finish(td_session_plan *p); /* STOPPING -> STOPPED */

/* --- running the plan (M6): spawn components with the session env --- */

typedef struct td_session_run td_session_run;

td_session_run *td_session_run_create(const td_session_plan *plan); /* not owned */
void td_session_run_destroy(td_session_run *run);

/* Validate required components, then start every component in plan order as a
 * detached /bin/sh -c child with the plan environment exported.  Optional
 * components with a missing executable are skipped.  A missing *required*
 * executable starts nothing and returns TD_ERR_NOTFOUND (already-started
 * children are stopped).  TD_OK / TD_ERR_INVALID / TD_ERR_BUSY (already
 * started) / TD_ERR_IO / TD_ERR_NOTFOUND. */
int td_session_run_start(td_session_run *run);

/* Same, but after starting each component wait up to `timeout_ms` until
 * `ready_path` exists (the compositor's Wayland socket), so later components
 * can connect.  A component that dies while waiting aborts the start (and the
 * usual reverse teardown runs).  TD_OK / TD_ERR_INVALID / TD_ERR_BUSY /
 * TD_ERR_IO / TD_ERR_NOTFOUND (required missing or died) / TD_ERR_NOTFOUND
 * when the path never appears. */
int td_session_run_start_ready(td_session_run *run, const char *ready_path,
                               int timeout_ms);

/* Reap children that exited on their own; returns how many were reaped. */
int td_session_run_poll(td_session_run *run);

/* SIGTERM every live child in reverse start order, wait up to `timeout_ms`
 * for them to exit, then SIGKILL the rest.  Returns how many were signalled. */
int td_session_run_stop(td_session_run *run, int timeout_ms);

uint32_t td_session_run_alive(const td_session_run *run);
/* pid of the component at plan index `index`, or -1. */
pid_t td_session_run_pid(const td_session_run *run, uint32_t index);

/* --- session desktop entry (plan G4: wayland-sessions/td.desktop) --- */

#define TD_SESSION_ID "td"
#define TD_SESSION_DESKTOP_NAME "TD"
#define TD_SESSION_EXEC "td-session"

/* The wayland-sessions file name ("td.desktop"). */
const char *td_session_desktop_file(void);

/* Serialize the session `[Desktop Entry]` into `out` (NUL-terminated).  Returns
 * TD_OK, or TD_ERR_IO when `out` is too small (still writes the required length
 * excluding the NUL into *len when len is non-NULL). */
int td_session_desktop_entry(char *out, size_t cap, size_t *len);

/* Look up `key` in the `[Desktop Entry]` section of `text`.  On success writes
 * the value pointer (into `text`, not NUL-terminated) and its length, returning
 * TD_OK; TD_ERR_NOTFOUND when absent and TD_ERR_INVALID on NULL args. */
int td_session_desktop_get(const char *text, size_t len, const char *key,
                           const char **out, size_t *out_len);

/* Validate a session entry: the `[Desktop Entry]` section must be present with a
 * non-empty Name, Type=Application, a non-empty Exec and DesktopNames listing
 * TD.  TD_OK / TD_ERR_INVALID / TD_ERR_NOTFOUND. */
int td_session_desktop_validate(const char *text, size_t len);

/* --- display-manager service (systemd unit, plan G4) --- */

#define TD_DISPLAY_MANAGER_SERVICE "td-greeter.service"

/* The systemd unit file name for the display manager ("td-greeter.service"). */
const char *td_display_manager_service_file(void);

/* Serialize the display-manager systemd unit into `out` (NUL-terminated).
 * Returns TD_OK, or TD_ERR_IO when `out` is too small (still writes the required
 * length excluding the NUL into *len when len is non-NULL). */
int td_display_manager_service_unit(char *out, size_t cap, size_t *len);

/* Validate a unit: the `[Unit]` and `[Service]` sections must be present with a
 * non-empty Description and an ExecStart, and `[Install]` must list a
 * WantedBy target.  TD_OK / TD_ERR_INVALID. */
int td_display_manager_service_validate(const char *text, size_t len);

#endif /* TD_CORE_H */

/* Serve a static file from web_root for `path` (NUL-terminated request path).
 * Returns TD_OK when the response was written, TD_ERR_NOTFOUND otherwise. */
int td_http_static_serve(int fd, const char *web_root, const char *path);
