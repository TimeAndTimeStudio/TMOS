/* main.c — td-settingsd entry point (phase M5: config + policy bringup).
 *
 * Modes:
 *   --version            print the module version
 *   --dump [--config P]  load the config store (P or empty), apply schema
 *                        defaults, bring it to the current schema version,
 *                        validate it, and print the resolved settings/policy
 *   (default)            stub, prints a line (no display required)
 */
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td-audio.h"
#include "td-config.h"
#include "td-core.h"
#include "td-dbus.h"

#define TD_SETTINGS_SERVICE "th.tmos.TD.Settings1"

/* The keys this daemon owns (plan 4.6.6 / §7 M5). */
static const td_config_field k_fields[] = {
    {"keyboard-layout", TD_CFG_STR, "en"},
    {"idle-dim", TD_CFG_INT, "300"},
    {"idle-blank", TD_CFG_INT, "600"},
    {"idle-lock", TD_CFG_INT, "0"},
    {"idle-suspend", TD_CFG_INT, "0"},
    {"idle-lock-on-blank", TD_CFG_BOOL, "false"},
};
static const td_config_schema k_schema = {
    k_fields, sizeof(k_fields) / sizeof(k_fields[0])};

static int dump(const char *path) {
  td_config *cfg = td_config_new("td-settingsd");
  if (cfg == NULL) {
    fprintf(stderr, "td-settingsd: cannot create config store\n");
    return 1;
  }
  if (path != NULL && td_config_load_or_empty(cfg, path) != TD_OK) {
    fprintf(stderr, "td-settingsd: cannot read %s\n", path);
    td_config_free(cfg);
    return 1;
  }

  size_t applied = 0;
  if (td_config_schema_defaults(cfg, &k_schema, &applied) != TD_OK) {
    fprintf(stderr, "td-settingsd: cannot apply defaults\n");
    td_config_free(cfg);
    return 1;
  }

  /* Bring an older store up to the current schema version.  There are no
   * migration steps yet, so a store behind the baseline simply adopts it. */
  if (td_config_get_version(cfg) < TD_CONFIG_VERSION_CURRENT) {
    td_config_set_version(cfg, TD_CONFIG_VERSION_CURRENT);
  }

  const char *bad = NULL;
  if (td_config_schema_validate(cfg, &k_schema, &bad) != TD_OK) {
    fprintf(stderr, "td-settingsd: invalid value for %s\n",
            bad != NULL ? bad : "?");
    td_config_free(cfg);
    return 1;
  }

  td_power_policy pol;
  td_power_policy_from_config(cfg, &pol);
  td_kbd_layout layout;
  td_kbd_layout_from_config(cfg, &layout);

  printf("td-settingsd: dump\n");
  printf("keyboard-layout = %s\n", td_kbd_layout_name(layout));
  printf("defaults-applied = %zu\n", applied);
  printf("idle-dim = %d\n", pol.dim_sec);
  printf("idle-blank = %d\n", pol.blank_sec);
  printf("idle-lock = %d\n", pol.lock_sec);
  printf("idle-suspend = %d\n", pol.suspend_sec);
  printf("idle-lock-on-blank = %s\n", pol.lock_on_blank ? "true" : "false");
  td_config_free(cfg);
  return 0;
}

/* Session service: own th.tmos.TD.Settings1 on the bus, apply/validate the
 * store at start-up, then stay available.  Method handling (Get/Set) is the
 * next M5 slice; this makes the daemon a real bus peer so clients and the
 * desktop check can see it. */
static int serve(const char *address, const char *path) {
  if (address == NULL || address[0] == '\0') {
    fprintf(stderr, "td-settingsd: --serve needs --bus ADDRESS\n");
    return 1;
  }
  td_dbus_conn conn;
  if (td_dbus_connect(address, &conn) != TD_OK) {
    fprintf(stderr, "td-settingsd: cannot connect to %s\n", address);
    return 1;
  }
  char unique[TD_DBUS_NAME_MAX];
  if (td_dbus_hello(&conn, unique, sizeof(unique)) != TD_OK) {
    fprintf(stderr, "td-settingsd: hello failed\n");
    td_dbus_disconnect(&conn);
    return 1;
  }
  unsigned char body[512];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  if (td_dbus_w_string(&w, TD_SETTINGS_SERVICE) != TD_OK ||
      td_dbus_w_u32(&w, 0) != TD_OK) {
    td_dbus_disconnect(&conn);
    return 1;
  }
  unsigned char reply[4096];
  size_t rn = 0;
  (void)td_dbus_call(&conn, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                     "org.freedesktop.DBus", "RequestName", "su", body, w.len,
                     reply, sizeof(reply), &rn, 3000);

  td_config *cfg = td_config_new("td-settingsd");
  if (cfg != NULL) {
    if (path != NULL && td_config_load_or_empty(cfg, path) != TD_OK) {
      fprintf(stderr, "td-settingsd: cannot read %s\n", path);
    } else {
      size_t applied = 0;
      (void)td_config_schema_defaults(cfg, &k_schema, &applied);
      const char *bad = NULL;
      if (td_config_schema_validate(cfg, &k_schema, &bad) != TD_OK) {
        fprintf(stderr, "td-settingsd: invalid value for %s\n",
                bad != NULL ? bad : "?");
      }
    }
    td_config_free(cfg);
  }

  printf("td-settingsd: serve name=%s service=%s\n", unique,
         TD_SETTINGS_SERVICE);
  fflush(stdout);
  int fd = conn.fd;
  while (fd >= 0) {
    struct pollfd pfd = {.fd = fd, .events = POLLIN};
    int pr = poll(&pfd, 1, 1000);
    if (pr < 0) {
      break;
    }
    if (pr == 0) {
      continue;
    }
    if (pfd.revents & (POLLHUP | POLLERR)) {
      break;
    }
    if (pfd.revents & POLLIN) {
      unsigned char buf[4096];
      ssize_t n = read(fd, buf, sizeof(buf));
      if (n <= 0) {
        break;
      }
      /* Calls are acknowledged only by keeping the peer healthy; the method
       * table lands with the M5 config RPC slice. */
    }
  }
  td_dbus_disconnect(&conn);
  printf("td-settingsd: serve stopped\n");
  return 0;
}

int main(int argc, char **argv) {
  const char *config = NULL;
  const char *bus_address = NULL;
  int want_dump = 0;
  int want_serve = 0;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--version") == 0) {
      printf("%s %s\n", TD_MODULE_NAME, TD_MODULE_VERSION);
      return 0;
    }
    if (strcmp(argv[i], "--dump") == 0) {
      want_dump = 1;
    } else if (strcmp(argv[i], "--serve") == 0) {
      want_serve = 1;
    } else if (strcmp(argv[i], "--bus") == 0 && i + 1 < argc) {
      bus_address = argv[++i];
    } else if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
      config = argv[++i];
    }
  }

  /* Force-link every declared dependency (proves the dep chain links). */
  (void)td_core_module_info();
  (void)td_config_module_info();
  (void)td_dbus_module_info();
  (void)td_audio_module_info();

  if (want_serve) {
    return serve(bus_address, config);
  }
  if (want_dump) {
    return dump(config);
  }
  printf("%s: stub (phase M5)\n", TD_MODULE_NAME);
  return 0;
}
