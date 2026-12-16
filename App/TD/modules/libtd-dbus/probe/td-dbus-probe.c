/* td-dbus-probe.c — live D-Bus connect + auth + Hello diagnostic (M1).
 *
 *   td-dbus-probe                 probe the session bus, then the system bus
 *   td-dbus-probe --session       probe only the session bus
 *   td-dbus-probe --system        probe only the system bus
 *   td-dbus-probe --logind        system bus: Hello + login1 Manager queries
 *   td-dbus-probe --address ADDR  probe a specific unix: address
 *
 * Sends the canonical org.freedesktop.DBus.Hello call and prints the unique
 * name the daemon assigned.  --logind additionally issues read-only logind
 * Manager calls (CanSuspend/CanPowerOff/ListSessions).  This is a connectivity
 * diagnostic: with no bus/daemon it reports the failure and still exits 0
 * (never claims seat control).
 */
#include <stdio.h>
#include <string.h>

#include "td-dbus.h"
#include "td-error.h"

static int probe(const char *label, const char *address) {
  printf("%s bus: %s\n", label, address);
  td_dbus_conn conn;
  int rc = td_dbus_connect(address, &conn);
  if (rc != TD_OK) {
    printf("  connect/auth failed (%d)\n", rc);
    return 0;
  }
  char name[256];
  rc = td_dbus_hello(&conn, name, sizeof(name));
  if (rc != TD_OK) {
    printf("  Hello failed (%d)\n", rc);
    td_dbus_disconnect(&conn);
    return 0;
  }
  printf("  connected: guid=%s unique=%s\n", conn.guid, name);
  td_dbus_disconnect(&conn);
  return 0;
}

static const char *can_name(td_logind_can c) {
  switch (c) {
    case TD_LOGIND_YES:
      return "yes";
    case TD_LOGIND_NO:
      return "no";
    case TD_LOGIND_NA:
      return "na";
    case TD_LOGIND_CHALLENGE:
      return "challenge";
  }
  return "?";
}

static int probe_logind(const char *address) {
  printf("logind via system bus: %s\n", address);
  td_dbus_conn conn;
  int rc = td_dbus_connect(address, &conn);
  if (rc != TD_OK) {
    printf("  connect/auth failed (%d)\n", rc);
    return 0;
  }
  char name[256];
  rc = td_dbus_hello(&conn, name, sizeof(name));
  if (rc != TD_OK) {
    printf("  Hello failed (%d)\n", rc);
    td_dbus_disconnect(&conn);
    return 0;
  }
  printf("  connected: guid=%s unique=%s\n", conn.guid, name);

  struct {
    const char *member;
    const char *label;
  } caps[] = {{"CanSuspend", "CanSuspend"},
              {"CanPowerOff", "CanPowerOff"}};
  for (size_t i = 0; i < sizeof(caps) / sizeof(caps[0]); i++) {
    td_logind_can v = TD_LOGIND_NO;
    rc = td_logind_capability(&conn, caps[i].member, &v);
    if (rc != TD_OK) {
      printf("  %s: call failed (%d)\n", caps[i].label, rc);
    } else {
      printf("  %s: %s\n", caps[i].label, can_name(v));
    }
  }

  td_logind_session sessions[32];
  size_t count = 0;
  rc = td_logind_list_sessions(&conn, sessions, 32, &count);
  if (rc != TD_OK) {
    printf("  ListSessions: call failed (%d)\n", rc);
  } else {
    printf("  ListSessions: %zu session(s)\n", count);
    for (size_t i = 0; i < count; i++) {
      printf("    id=%s uid=%u user=%s seat=%s\n", sessions[i].id,
             sessions[i].uid, sessions[i].user, sessions[i].seat);
    }
  }

  rc = td_logind_subscribe(&conn);
  if (rc != TD_OK) {
    printf("  subscribe (PrepareForSleep/Session.Lock/Unlock): failed (%d)\n",
           rc);
  } else {
    printf("  subscribe (PrepareForSleep/Session.Lock/Unlock): ok\n");
  }

  td_dbus_disconnect(&conn);
  return 0;
}

int main(int argc, char **argv) {
  if (argc > 2 && strcmp(argv[1], "--address") == 0) {
    probe("custom", argv[2]);
    return 0;
  }
  if (argc > 1 && strcmp(argv[1], "--session") == 0) {
    probe("session", td_dbus_default_session_address());
    return 0;
  }
  if (argc > 1 && strcmp(argv[1], "--system") == 0) {
    probe("system", td_dbus_default_system_address());
    return 0;
  }
  if (argc > 1 && strcmp(argv[1], "--logind") == 0) {
    probe_logind(td_dbus_default_system_address());
    return 0;
  }
  probe("session", td_dbus_default_session_address());
  probe("system", td_dbus_default_system_address());
  return 0;
}