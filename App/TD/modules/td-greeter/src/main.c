/* main.c — td-greeter entry point (phase M6: greeter bring-up).
 *
 * Modes:
 *   --version                          print the module version
 *   --dump [--user name[:display]]...  build the greeter user list (from the
 *                                      given --user flags) and print the rows +
 *                                      selection (this is what the real greeter
 *                                      draws; PAM/user enumeration is not wired)
 *   (default)                          stub, prints a line (no display required)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-config.h"
#include "td-core.h"
#include "td-input.h"
#include "td-render.h"
#include "td-widget.h"

int td_greeter_run_ui(const char *socket_name, td_greeter *users,
                      const char *password, const char *session_cmd);

/* Add "name" or "name:display" to the greeter. */
static void add_flag_user(td_greeter *g, char *spec) {
  char *colon = strchr(spec, ':');
  if (colon != NULL) {
    *colon = '\0';
    td_greeter_add_user(g, spec, colon + 1, NULL);
  } else {
    td_greeter_add_user(g, spec, NULL, NULL);
  }
}

static int dump(int argc, char **argv, int first_user_arg) {
  td_greeter *g = td_greeter_create();
  if (g == NULL) {
    fprintf(stderr, "td-greeter: cannot create greeter\n");
    return 1;
  }

  for (int i = first_user_arg; i < argc; i++) {
    if (strcmp(argv[i], "--user") == 0 && i + 1 < argc) {
      add_flag_user(g, argv[++i]);
    }
  }

  uint32_t n = td_greeter_count(g);
  printf("td-greeter: users %u\n", n);
  for (uint32_t i = 0; i < n; i++) {
    printf("row[%u] %s label=%s\n", i, td_greeter_username_at(g, i),
           td_greeter_label_at(g, i));
  }

  int selected = td_greeter_selected(g);
  printf("selected %d\n", selected);
  if (n > 0) {
    if (td_greeter_select(g, 0) != TD_OK) {
      fprintf(stderr, "td-greeter: cannot select row 0\n");
      td_greeter_destroy(g);
      return 1;
    }
    printf("selected %d\n", td_greeter_selected(g));
  }

  td_greeter_destroy(g);
  return 0;
}

int main(int argc, char **argv) {
  int want_dump = 0;
  int want_ui = 0;
  const char *socket_name = getenv("WAYLAND_DISPLAY");
  const char *password = NULL;
  const char *session_cmd = NULL;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--version") == 0) {
      printf("%s %s\n", TD_MODULE_NAME, TD_MODULE_VERSION);
      return 0;
    }
    if (strcmp(argv[i], "--dump") == 0) {
      want_dump = 1;
    }
    if (strcmp(argv[i], "--ui") == 0) {
      want_ui = 1;
    }
    if (strcmp(argv[i], "--socket") == 0 && i + 1 < argc) {
      socket_name = argv[++i];
    }
    if (strcmp(argv[i], "--password") == 0 && i + 1 < argc) {
      password = argv[++i];
    }
    if (strcmp(argv[i], "--session") == 0 && i + 1 < argc) {
      session_cmd = argv[++i];
    }
  }

  /* Force-link every declared dependency (proves the dep chain links). */
  (void)td_core_module_info();
  (void)td_widget_module_info();
  (void)td_config_module_info();
  (void)td_input_module_info();
  (void)td_render_module_info();

  if (want_dump) {
    return dump(argc, argv, 1);
  }
  if (want_ui) {
    td_greeter *g = td_greeter_create();
    if (g == NULL) {
      fprintf(stderr, "td-greeter: cannot create greeter\n");
      return 1;
    }
    for (int i = 1; i < argc; i++) {
      if (strcmp(argv[i], "--user") == 0 && i + 1 < argc) {
        static char spec[256];
        snprintf(spec, sizeof(spec), "%s", argv[++i]);
        add_flag_user(g, spec);
      }
    }
    int rc = td_greeter_run_ui(socket_name, g, password, session_cmd);
    td_greeter_destroy(g);
    return rc;
  }
  printf("%s: stub (phase M6)\n", TD_MODULE_NAME);
  return 0;
}
