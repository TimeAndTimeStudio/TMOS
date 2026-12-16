/* main.c — td-session entry point (phase M6: session plan + lifecycle bring-up).
 *
 * Modes:
 *   --version          print the module version
 *   --dump             build the session component plan + environment, then
 *                      walk the lifecycle FSM (inactive -> starting -> running
 *                      -> stopping -> stopped) and print the resolved plan and
 *                      the start/stop order (this is what the real session
 *                      manager runs instead of hard-coded lists)
 *   (default)          stub, prints a line (no display required)
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td-config.h"
#include "td-core.h"
#include "td-dbus.h"

static volatile sig_atomic_t g_stop;

static void on_stop_signal(int sig) {
  (void)sig;
  g_stop = 1;
}

/* `--run`: build the plan (default, or from --add lines), export the session
 * environment to the children, start in order, wait, then stop in reverse. */
static int run_session(int seconds, int custom, char **adds, int nadds,
                       char **envs, int nenvs, const char *wait_path,
                       int desktop, const char *logout_file) {
  td_session_plan *plan = td_session_plan_create();
  if (plan == NULL) {
    fprintf(stderr, "td-session: cannot create session plan\n");
    return 1;
  }
  int ok = TD_OK;
  if (desktop) {
    /* The installed desktop session: the compositor owns the DRM/KMS output
     * when one is drivable (--auto) and the panel is the shell's top bar.
     * Both run under one supervisor so a crash tears the session down in
     * order instead of leaving a half-desktop behind. */
    printf("session: desktop mode (compositor --auto + panel)\n");
    ok = td_session_plan_add(plan, "compositor",
                             "td-compositor --serve --auto --socket wayland-td --seed-clipboard td-clipboard-hello",
                             1);
    if (ok == TD_OK) {
      ok = td_session_plan_add(plan, "shell",
                               "td-shell --panel --socket wayland-td --height 24",
                               1);
    }
    /* M7 session services on the system D-Bus (optional: an image without the
     * binaries or a bus simply runs the session without them). */
    if (ok == TD_OK) {
      ok = td_session_plan_add(
          plan, "settingsd",
          "td-settingsd --serve --bus \"$DBUS_SESSION_BUS_ADDRESS\"", 0);
    }
    if (ok == TD_OK) {
      ok = td_session_plan_add(
          plan, "tray",
          "td-trayd --audio-play --discover-mpris --serve --bus \"$DBUS_SESSION_BUS_ADDRESS\" --max-calls 100000000 --state /run/tmos/tray/items --cmd /run/tmos/tray/cmd --seed-item :seed/StatusNotifierItem --mpris-state /run/tmos/mpris/state --mpris-cmd /run/tmos/mpris/cmd --seed-mpris TD-Player:playing:Song One",
          0);
    }
    if (ok == TD_OK) {
      ok = td_session_plan_add(
          plan, "portal",
          "env TD_PORTAL_DIALOG=1 td-portal --serve --bus \"$DBUS_SESSION_BUS_ADDRESS\" --max-calls 100000000",
          0);
    }
  } else if (!custom) {
    ok = td_session_plan_default(plan);
  }
  for (int i = 0; i < nadds && ok == TD_OK; i++) {
    char *eq = strchr(adds[i], '=');
    if (eq == NULL) {
      fprintf(stderr, "td-session: --add needs name=exec\n");
      ok = TD_ERR_INVALID;
      break;
    }
    *eq = '\0';
    ok = td_session_plan_add(plan, adds[i], eq + 1, 1);
    *eq = '=';
  }
  if (ok == TD_OK) {
    ok = td_session_plan_default_env(plan);
  }
  for (int i = 0; i < nenvs && ok == TD_OK; i++) {
    char *eq = strchr(envs[i], '=');
    if (eq == NULL) {
      ok = TD_ERR_INVALID;
      break;
    }
    *eq = '\0';
    ok = td_session_plan_set_env(plan, envs[i], eq + 1);
    *eq = '=';
  }
  if (ok != TD_OK) {
    fprintf(stderr, "td-session: bad session plan (%d)\n", ok);
    td_session_plan_destroy(plan);
    return 1;
  }

  uint32_t count = td_session_plan_count(plan);
  for (uint32_t i = 0; i < count; i++) {
    printf("session: start[%u] %s = %s (required=%s)\n", i,
           td_session_plan_name_at(plan, i), td_session_plan_exec_at(plan, i),
           td_session_plan_required_at(plan, i) ? "true" : "false");
  }
  for (uint32_t i = 0; i < td_session_plan_env_count(plan); i++) {
    printf("session: env %s=%s\n", td_session_plan_env_key_at(plan, i),
           td_session_plan_env_value_at(plan, i));
  }
  fflush(stdout);

  (void)td_session_plan_start(plan);
  td_session_run *run = td_session_run_create(plan);
  if (run == NULL) {
    td_session_plan_destroy(plan);
    return 1;
  }
  int rc = (wait_path != NULL && wait_path[0] != '\0')
               ? td_session_run_start_ready(run, wait_path, 4000)
               : td_session_run_start(run);
  if (rc != TD_OK) {
    printf("session: start failed (%d)\n", rc);
    fflush(stdout);
    (void)td_session_plan_stop(plan);
    (void)td_session_plan_finish(plan);
    td_session_run_destroy(run);
    td_session_plan_destroy(plan);
    return 1;
  }
  (void)td_session_plan_ready(plan);
  for (uint32_t i = 0; i < count; i++) {
    pid_t pid = td_session_run_pid(run, i);
    if (pid > 0) {
      printf("session: started %s pid=%d\n", td_session_plan_name_at(plan, i),
             (int)pid);
    } else {
      printf("session: skipped %s (not installed)\n",
             td_session_plan_name_at(plan, i));
    }
  }
  printf("session: running %u component(s)\n", td_session_run_alive(run));
  fflush(stdout);

  signal(SIGINT, on_stop_signal);
  signal(SIGTERM, on_stop_signal);
  int waited_ms = 0;
  int logout_requested = 0;
  while (!g_stop && (seconds <= 0 || waited_ms < seconds * 1000)) {
    /* A shell action (or the gate) asks for logout by creating this file.
     * Stopping the supervisor tears the compositor+panel down in order; the
     * login wrapper then returns to the greeter. */
    if (logout_file != NULL && logout_file[0] != '\0' &&
        access(logout_file, F_OK) == 0) {
      printf("session: logout requested\n");
      fflush(stdout);
      logout_requested = 1;
      break;
    }
    (void)td_session_run_poll(run);
    usleep(100000);
    waited_ms += 100;
  }
  (void)logout_requested;

  (void)td_session_plan_stop(plan);
  uint32_t stop_total = td_session_plan_count(plan);
  for (uint32_t i = 0; i < stop_total; i++) {
    uint32_t pos = td_session_plan_stop_pos(plan, i);
    printf("session: stop[%u] %s\n", pos, td_session_plan_name_at(plan, i));
  }
  int signalled = td_session_run_stop(run, 3000);
  printf("session: stopped %d (alive=%u)\n", signalled,
         td_session_run_alive(run));
  fflush(stdout);
  (void)td_session_plan_finish(plan);
  td_session_run_destroy(run);
  td_session_plan_destroy(plan);
  return 0;
}

static int dump(void) {
  td_session_plan *plan = td_session_plan_create();
  if (plan == NULL) {
    fprintf(stderr, "td-session: cannot create session plan\n");
    return 1;
  }
  int ok = td_session_plan_default(plan) == TD_OK &&
           td_session_plan_default_env(plan) == TD_OK;

  printf("td-session: plan\n");
  uint32_t count = td_session_plan_count(plan);
  for (uint32_t i = 0; i < count; i++) {
    printf("start[%u] %s = %s (required=%s)\n", i,
           td_session_plan_name_at(plan, i), td_session_plan_exec_at(plan, i),
           td_session_plan_required_at(plan, i) ? "true" : "false");
  }
  /* Teardown is the reverse of start-up. */
  for (uint32_t i = 0; i < count; i++) {
    uint32_t stop = td_session_plan_stop_pos(plan, i);
    printf("stop[%u] %s\n", stop, td_session_plan_name_at(plan, i));
  }
  for (uint32_t i = 0; i < td_session_plan_env_count(plan); i++) {
    printf("env %s = %s\n", td_session_plan_env_key_at(plan, i),
           td_session_plan_env_value_at(plan, i));
  }

  /* Walk the lifecycle FSM. */
  printf("state = %s\n", td_session_state_name(td_session_plan_state(plan)));
  ok = td_session_plan_start(plan) == TD_OK && ok;
  printf("state = %s\n", td_session_state_name(td_session_plan_state(plan)));
  ok = td_session_plan_ready(plan) == TD_OK && ok;
  printf("state = %s\n", td_session_state_name(td_session_plan_state(plan)));
  ok = td_session_plan_stop(plan) == TD_OK && ok;
  printf("state = %s\n", td_session_state_name(td_session_plan_state(plan)));
  ok = td_session_plan_finish(plan) == TD_OK && ok;
  printf("state = %s\n", td_session_state_name(td_session_plan_state(plan)));

  td_session_plan_destroy(plan);
  return ok ? 0 : 1;
}

int main(int argc, char **argv) {
  int want_dump = 0;
  int want_run = 0;
  int seconds = 0;
  int want_desktop = 0;
  const char *wait_path = NULL;
  const char *logout_file = NULL;
  char desktop_wait[256];
  desktop_wait[0] = '\0';
  char *adds[16];
  int nadds = 0;
  char *envs[16];
  int nenvs = 0;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--version") == 0) {
      printf("%s %s\n", TD_MODULE_NAME, TD_MODULE_VERSION);
      return 0;
    }
    if (strcmp(argv[i], "--dump") == 0) {
      want_dump = 1;
    }
    if (strcmp(argv[i], "--run") == 0) {
      want_run = 1;
    }
    if (strcmp(argv[i], "--desktop") == 0) {
      want_desktop = 1;
      want_run = 1;
    }
    if (strcmp(argv[i], "--seconds") == 0 && i + 1 < argc) {
      seconds = atoi(argv[++i]);
    }
    if (strcmp(argv[i], "--wait-path") == 0 && i + 1 < argc) {
      wait_path = argv[++i];
    }
    if (strcmp(argv[i], "--logout-file") == 0 && i + 1 < argc) {
      logout_file = argv[++i];
    }
    if (strcmp(argv[i], "--add") == 0 && i + 1 < argc && nadds < 16) {
      adds[nadds++] = argv[++i];
    }
    if (strcmp(argv[i], "--env") == 0 && i + 1 < argc && nenvs < 16) {
      envs[nenvs++] = argv[++i];
    }
  }
  if (want_desktop && wait_path == NULL) {
    const char *rd = getenv("XDG_RUNTIME_DIR");
    if (rd != NULL && rd[0] != '\0') {
      snprintf(desktop_wait, sizeof(desktop_wait), "%s/wayland-td", rd);
      wait_path = desktop_wait;
    }
  }

  /* Force-link every declared dependency (proves the dep chain links). */
  (void)td_core_module_info();
  (void)td_config_module_info();
  (void)td_dbus_module_info();

  if (want_dump) {
    return dump();
  }
  if (want_run) {
    return run_session(seconds, nadds > 0, adds, nadds, envs, nenvs,
                       wait_path, want_desktop, logout_file);
  }
  printf("%s: stub (phase M6)\n", TD_MODULE_NAME);
  return 0;
}
