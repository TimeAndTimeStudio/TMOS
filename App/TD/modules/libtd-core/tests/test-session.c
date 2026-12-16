/* test-session.c — session plan + lifecycle model (phase M6, plan 4.5.1/4.6.4). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-core.h"

int main(void) {
  td_session_plan *p = td_session_plan_create();
  CHECK(p != NULL);

  /* Starts inactive with nothing planned. */
  CHECK_EQ_INT(td_session_plan_state(p), TD_SESSION_INACTIVE);
  CHECK_EQ_INT(td_session_plan_count(p), 0);
  CHECK_EQ_INT(td_session_plan_env_count(p), 0);

  /* The default plan: compositor, shell, settingsd, tray, portal (all required). */
  CHECK_EQ_INT(td_session_plan_default(p), TD_OK);
  CHECK_EQ_INT(td_session_plan_count(p), 5);
  CHECK(strcmp(td_session_plan_name_at(p, 0), "compositor") == 0);
  CHECK(strcmp(td_session_plan_exec_at(p, 0), "td-compositor") == 0);
  CHECK(strcmp(td_session_plan_name_at(p, 1), "shell") == 0);
  CHECK(strcmp(td_session_plan_name_at(p, 2), "settingsd") == 0);
  CHECK(strcmp(td_session_plan_name_at(p, 3), "tray") == 0);
  CHECK(strcmp(td_session_plan_name_at(p, 4), "portal") == 0);
  CHECK(strcmp(td_session_plan_exec_at(p, 4), "td-portal") == 0);
  for (uint32_t i = 0; i < 5; i++) {
    CHECK_EQ_INT(td_session_plan_required_at(p, i), 1);
  }

  /* Stop order is the reverse of start order. */
  CHECK_EQ_INT(td_session_plan_stop_pos(p, 0), 4);
  CHECK_EQ_INT(td_session_plan_stop_pos(p, 4), 0);
  CHECK_EQ_INT(td_session_plan_stop_pos(p, 2), 2);

  /* Default is idempotent (does not duplicate). */
  CHECK_EQ_INT(td_session_plan_default(p), TD_OK);
  CHECK_EQ_INT(td_session_plan_count(p), 5);

  /* Add + replace, with required flags. */
  CHECK_EQ_INT(td_session_plan_add(p, "extra", "td-extra", 0), TD_OK);
  CHECK_EQ_INT(td_session_plan_count(p), 6);
  CHECK(strcmp(td_session_plan_name_at(p, 5), "extra") == 0);
  CHECK_EQ_INT(td_session_plan_required_at(p, 5), 0);
  CHECK_EQ_INT(td_session_plan_add(p, "shell", "td-shell2", 0), TD_OK);
  CHECK_EQ_INT(td_session_plan_count(p), 6); /* replaced in place */
  CHECK(strcmp(td_session_plan_exec_at(p, 1), "td-shell2") == 0);
  CHECK_EQ_INT(td_session_plan_required_at(p, 1), 0);

  /* Out of range. */
  CHECK(td_session_plan_name_at(p, 99) == NULL);
  CHECK(td_session_plan_exec_at(p, 99) == NULL);
  CHECK_EQ_INT(td_session_plan_required_at(p, 99), -1);

  /* Environment defaults + set + replace. */
  CHECK_EQ_INT(td_session_plan_default_env(p), TD_OK);
  CHECK_EQ_INT(td_session_plan_env_count(p), 5);
  CHECK(strcmp(td_session_plan_env(p, "XDG_CURRENT_DESKTOP"), "TD") == 0);
  CHECK(strcmp(td_session_plan_env(p, "XDG_SESSION_TYPE"), "wayland") == 0);
  CHECK(strcmp(td_session_plan_env(p, "XDG_SESSION_DESKTOP"), "td") == 0);
  CHECK(strcmp(td_session_plan_env(p, "XDG_SESSION_CLASS"), "user") == 0);
  CHECK(td_session_plan_env(p, "NOPE") == NULL);
  CHECK(strcmp(td_session_plan_env_key_at(p, 0), "XDG_CURRENT_DESKTOP") == 0);
  CHECK(strcmp(td_session_plan_env_value_at(p, 0), "TD") == 0);
  CHECK(td_session_plan_env_key_at(p, 99) == NULL);
  CHECK(td_session_plan_env_value_at(p, 99) == NULL);
  CHECK_EQ_INT(td_session_plan_set_env(p, "XDG_CURRENT_DESKTOP", "TD2"), TD_OK);
  CHECK_EQ_INT(td_session_plan_env_count(p), 5); /* replaced, not added */
  CHECK(strcmp(td_session_plan_env(p, "XDG_CURRENT_DESKTOP"), "TD2") == 0);
  /* Adding a new key appends. */
  CHECK_EQ_INT(td_session_plan_set_env(p, "LANG", "en_US.UTF-8"), TD_OK);
  CHECK_EQ_INT(td_session_plan_env_count(p), 6);

  /* Lifecycle FSM. */
  CHECK_EQ_INT(td_session_plan_ready(p), TD_ERR_BUSY); /* not STARTING */
  CHECK_EQ_INT(td_session_plan_finish(p), TD_ERR_BUSY); /* not STOPPING */
  CHECK_EQ_INT(td_session_plan_stop(p), TD_ERR_BUSY);   /* not STARTING/RUNNING */
  CHECK_EQ_INT(td_session_plan_start(p), TD_OK);
  CHECK_EQ_INT(td_session_plan_state(p), TD_SESSION_STARTING);
  CHECK_EQ_INT(td_session_plan_start(p), TD_ERR_BUSY); /* already starting */
  CHECK_EQ_INT(td_session_plan_ready(p), TD_OK);
  CHECK_EQ_INT(td_session_plan_state(p), TD_SESSION_RUNNING);
  CHECK_EQ_INT(td_session_plan_ready(p), TD_ERR_BUSY); /* already running */
  CHECK_EQ_INT(td_session_plan_stop(p), TD_OK);
  CHECK_EQ_INT(td_session_plan_state(p), TD_SESSION_STOPPING);
  CHECK_EQ_INT(td_session_plan_finish(p), TD_OK);
  CHECK_EQ_INT(td_session_plan_state(p), TD_SESSION_STOPPED);
  CHECK_EQ_INT(td_session_plan_stop(p), TD_ERR_BUSY); /* already stopped */

  /* Stopped can start again. */
  CHECK_EQ_INT(td_session_plan_start(p), TD_OK);
  CHECK_EQ_INT(td_session_plan_state(p), TD_SESSION_STARTING);

  /* State names. */
  CHECK(strcmp(td_session_state_name(TD_SESSION_INACTIVE), "inactive") == 0);
  CHECK(strcmp(td_session_state_name(TD_SESSION_STARTING), "starting") == 0);
  CHECK(strcmp(td_session_state_name(TD_SESSION_RUNNING), "running") == 0);
  CHECK(strcmp(td_session_state_name(TD_SESSION_STOPPING), "stopping") == 0);
  CHECK(strcmp(td_session_state_name(TD_SESSION_STOPPED), "stopped") == 0);
  CHECK(td_session_state_name(-1) == NULL);
  CHECK(td_session_state_name(TD_SESSION_STOPPED + 1) == NULL);

  /* Validation / NULL safety. */
  CHECK_EQ_INT(td_session_plan_add(p, "", "x", 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_session_plan_add(p, "x", "", 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_session_plan_add(NULL, "x", "y", 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_session_plan_add(p, NULL, "y", 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_session_plan_add(p, "x", NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_session_plan_set_env(p, "", "v"), TD_ERR_INVALID);
  CHECK_EQ_INT(td_session_plan_set_env(p, "k", NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_session_plan_set_env(NULL, "k", "v"), TD_ERR_INVALID);
  CHECK_EQ_INT(td_session_plan_default(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_session_plan_default_env(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_session_plan_state(NULL), -1);
  CHECK_EQ_INT(td_session_plan_start(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_session_plan_ready(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_session_plan_stop(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_session_plan_finish(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_session_plan_count(NULL), 0);
  CHECK_EQ_INT(td_session_plan_env_count(NULL), 0);
  CHECK(td_session_plan_name_at(NULL, 0) == NULL);
  CHECK(td_session_plan_env(NULL, "k") == NULL);
  td_session_plan_destroy(NULL); /* NULL-safe */

  /* --- session desktop entry --- */
  CHECK(strcmp(td_session_desktop_file(), "td.desktop") == 0);

  char entry[512];
  size_t elen = 0;
  CHECK_EQ_INT(td_session_desktop_entry(entry, sizeof(entry), &elen), TD_OK);
  CHECK(elen > 0);
  CHECK(strstr(entry, "[Desktop Entry]") != NULL);
  CHECK(strstr(entry, "Name=TD") != NULL);
  CHECK(strstr(entry, "Exec=td-session") != NULL);
  CHECK(strstr(entry, "Type=Application") != NULL);
  CHECK(strstr(entry, "DesktopNames=TD") != NULL);

  /* A too-small buffer reports the needed length (excluding NUL). */
  size_t need = 0;
  CHECK_EQ_INT(td_session_desktop_entry(entry, 4, &need), TD_ERR_IO);
  CHECK_EQ_INT(need, elen);
  CHECK_EQ_INT(td_session_desktop_entry(NULL, 0, NULL), TD_ERR_IO);

  /* Generated entry validates. */
  CHECK_EQ_INT(td_session_desktop_validate(entry, elen), TD_OK);

  /* Look up individual keys. */
  const char *v = NULL;
  size_t vlen = 0;
  CHECK_EQ_INT(td_session_desktop_get(entry, elen, "Exec", &v, &vlen), TD_OK);
  CHECK_EQ_INT(vlen, strlen("td-session"));
  CHECK(memcmp(v, "td-session", vlen) == 0);
  CHECK_EQ_INT(td_session_desktop_get(entry, elen, "Nope", &v, &vlen),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_session_desktop_get(NULL, 0, "Exec", &v, &vlen),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_session_desktop_get(entry, elen, NULL, &v, &vlen),
               TD_ERR_INVALID);

  /* Key must be inside [Desktop Entry]; a key before the section is ignored. */
  const char *before = "Exec=nope\n[Desktop Entry]\nExec=td-session\n"
                       "Name=TD\nType=Application\nDesktopNames=TD\n";
  CHECK_EQ_INT(td_session_desktop_get(before, strlen(before), "Exec", &v, &vlen),
                TD_OK);
  CHECK_EQ_INT(vlen, strlen("td-session"));
  CHECK(memcmp(v, "td-session", vlen) == 0);

  /* DesktopNames as a `;`-separated list. */
  const char *multi = "[Desktop Entry]\nName=TD\nExec=td-session\n"
                      "Type=Application\nDesktopNames=GNOME;TD\n";
  CHECK_EQ_INT(td_session_desktop_validate(multi, strlen(multi)), TD_OK);
  const char *notd = "[Desktop Entry]\nName=TD\nExec=td-session\n"
                     "Type=Application\nDesktopNames=GNOME\n";
  CHECK_EQ_INT(td_session_desktop_validate(notd, strlen(notd)),
                TD_ERR_INVALID);

  /* Validation rejects missing/blank fields and a wrong Type. */
  const char *noname =
      "[Desktop Entry]\nExec=td-session\nType=Application\nDesktopNames=TD\n";
  CHECK_EQ_INT(td_session_desktop_validate(noname, strlen(noname)),
                TD_ERR_INVALID);
  const char *badexec =
      "[Desktop Entry]\nName=TD\nType=Application\nDesktopNames=TD\n";
  CHECK_EQ_INT(td_session_desktop_validate(badexec, strlen(badexec)),
                TD_ERR_INVALID);
  const char *badtype = "[Desktop Entry]\nName=TD\nExec=x\nType=Link\n"
                        "DesktopNames=TD\n";
  CHECK_EQ_INT(td_session_desktop_validate(badtype, strlen(badtype)),
                TD_ERR_INVALID);
  CHECK_EQ_INT(td_session_desktop_validate(NULL, 0), TD_ERR_INVALID);

  /* --- display-manager service unit --- */
  CHECK(strcmp(td_display_manager_service_file(), "td-greeter.service") == 0);

  char unit[512];
  size_t ulen = 0;
  CHECK_EQ_INT(td_display_manager_service_unit(unit, sizeof(unit), &ulen),
               TD_OK);
  CHECK(ulen > 0);
  CHECK(strstr(unit, "[Unit]") != NULL);
  CHECK(strstr(unit, "[Service]") != NULL);
  CHECK(strstr(unit, "[Install]") != NULL);
  CHECK(strstr(unit, "ExecStart=/usr/bin/td-greeter") != NULL);
  CHECK(strstr(unit, "WantedBy=graphical.target") != NULL);
  size_t uneed = 0;
  CHECK_EQ_INT(td_display_manager_service_unit(unit, 4, &uneed), TD_ERR_IO);
  CHECK_EQ_INT(uneed, ulen);
  CHECK_EQ_INT(td_display_manager_service_unit(NULL, 0, NULL), TD_ERR_IO);
  CHECK_EQ_INT(td_display_manager_service_validate(unit, ulen), TD_OK);

  /* A section-scoped lookup: Description lives in [Unit], not [Service]. */
  const char *no_unit =
      "[Service]\nType=simple\nExecStart=/x\n[Install]\nWantedBy=graphical.target\n";
  CHECK_EQ_INT(td_display_manager_service_validate(no_unit, strlen(no_unit)),
                TD_ERR_INVALID);
  const char *no_exec =
      "[Unit]\nDescription=x\n[Install]\nWantedBy=graphical.target\n";
  CHECK_EQ_INT(td_display_manager_service_validate(no_exec, strlen(no_exec)),
                TD_ERR_INVALID);
  const char *no_install = "[Unit]\nDescription=x\n[Service]\nExecStart=/x\n";
  CHECK_EQ_INT(
      td_display_manager_service_validate(no_install, strlen(no_install)),
      TD_ERR_INVALID);
  CHECK_EQ_INT(td_display_manager_service_validate(NULL, 0), TD_ERR_INVALID);

  td_session_plan_destroy(p);
  if (g_failures != 0) {
    fprintf(stderr, "test-session: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-session: ok\n");
  return 0;
}
