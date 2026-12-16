/* test-trayd-serve.c — end-to-end: the real td-trayd binary runs as the
 * StatusNotifierWatcher on an inherited bus socket (phase M7).
 *
 * The test stands in for the message bus: it answers the EXTERNAL handshake,
 * Hello and RequestName, then registers an item and a host, answers the
 * watcher's Properties.GetAll on the item, and reads the watcher properties.
 * This exercises auth, framing, dispatch, the item signals and the resolved
 * tray model without a real daemon.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"
#include "td-dbus.h"
#include "td-dbusmenu.h"
#include "td-error.h"
#include "td-tray-dbus.h"

static void drain_until(int fd, const char *needle) {
  char buf[512];
  size_t o = 0;
  size_t nl = strlen(needle);
  while (o < sizeof(buf)) {
    ssize_t r = read(fd, buf + o, 1);
    if (r <= 0) {
      return;
    }
    o++;
    if (o >= nl && memcmp(buf + o - nl, needle, nl) == 0) {
      return;
    }
  }
}

static int queue_reply(int fd, uint32_t reply_serial, const char *sig,
                       const void *body, size_t body_len) {
  unsigned char msg[1024];
  size_t mn = 0;
  int rc = td_dbus_build_reply(TD_DBUS_METHOD_RETURN, 0, 0xFFFFu, reply_serial,
                               NULL, NULL, sig, body, body_len, msg,
                               sizeof(msg), &mn);
  if (rc != TD_OK) {
    return rc;
  }
  return write(fd, msg, mn) == (ssize_t)mn ? TD_OK : TD_ERR_IO;
}

static int queue_string_reply(int fd, uint32_t reply_serial, const char *val) {
  unsigned char body[64];
  td_dbus_writer bw;
  td_dbus_writer_init(&bw, body, sizeof(body));
  if (td_dbus_w_string(&bw, val) != TD_OK) {
    return TD_ERR_IO;
  }
  return queue_reply(fd, reply_serial, "s", body, bw.len);
}

static int queue_u32_reply(int fd, uint32_t reply_serial, uint32_t val) {
  unsigned char body[16];
  td_dbus_writer bw;
  td_dbus_writer_init(&bw, body, sizeof(body));
  if (td_dbus_w_u32(&bw, val) != TD_OK) {
    return TD_ERR_IO;
  }
  return queue_reply(fd, reply_serial, "u", body, bw.len);
}

static int recv_msg(td_dbus_conn *conn, unsigned char *buf, size_t cap,
                    size_t *len, td_dbus_message *m) {
  int rc = td_dbus_recv(conn, buf, cap, len, 2000);
  if (rc != TD_OK) {
    return rc;
  }
  return td_dbus_parse_message(buf, *len, m);
}

static int send_call(td_dbus_conn *conn, uint32_t serial, const char *iface,
                     const char *member, const char *sig, const void *body,
                     size_t body_len) {
  unsigned char out[2048];
  size_t n = 0;
  int rc = td_dbus_build_message(
      TD_DBUS_METHOD_CALL, 0, serial, TD_TRAY_DBUS_WATCHER_PATH, iface, member,
      TD_TRAY_DBUS_WATCHER_SERVICE, sig, body, body_len, out, sizeof(out), &n);
  if (rc != TD_OK) {
    return rc;
  }
  return td_dbus_send(conn, out, n);
}

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-trayd-serve: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-trayd", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-trayd-serve: SKIP (%s not built)\n", bin);
    return 0;
  }

  char menu_file[] = "/tmp/td-trayd-menu-XXXXXX";
  int menu_fd = mkstemp(menu_file);
  CHECK(menu_fd >= 0);
  close(menu_fd);
  CHECK_EQ_INT(setenv("TD_TRAY_MENU_FILE", menu_file, 1), 0);

  int sv[2];
  CHECK_EQ_INT(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
  int outpipe[2];
  CHECK_EQ_INT(pipe(outpipe), 0);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    close(sv[0]);
    dup2(sv[1], 3);
    if (sv[1] != 3) {
      close(sv[1]);
    }
    dup2(outpipe[1], STDOUT_FILENO);
    dup2(outpipe[1], STDERR_FILENO);
    close(outpipe[0]);
    close(outpipe[1]);
    char *argv[] = {(char *)"td-trayd", (char *)"--serve", (char *)"--bus-fd",
                    (char *)"3", (char *)"--max-calls", (char *)"4",
                    (char *)"--menu-open", (char *)"--menu-click", (char *)"2",
                    (char *)"--tray-close", NULL};
    execv(bin, argv);
    _exit(127);
  }
  close(sv[1]);
  close(outpipe[1]);

  const char *ok = "OK 0011223344556677\r\n";
  CHECK(write(sv[0], ok, strlen(ok)) == (ssize_t)strlen(ok));
  drain_until(sv[0], "BEGIN\r\n");

  td_dbus_conn conn;
  td_dbus_conn_init(&conn, sv[0]);

  unsigned char msg[4096];
  size_t mn = 0;
  td_dbus_message m;

  /* Hello -> unique name. */
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK(strcmp(m.member, "Hello") == 0);
  CHECK_EQ_INT(queue_string_reply(sv[0], m.serial, ":1.42"), TD_OK);

  /* RequestName -> primary owner. */
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK(strcmp(m.member, "RequestName") == 0);
  CHECK_EQ_INT(queue_u32_reply(sv[0], m.serial, 1), TD_OK);

  /* AddMatch(NameOwnerChanged) -> empty reply. */
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK(strcmp(m.member, "AddMatch") == 0);
  CHECK_EQ_INT(queue_reply(sv[0], m.serial, NULL, NULL, 0), TD_OK);

  /* RegisterStatusNotifierItem: reply, then the item-registered signal. */
  unsigned char body[256];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, ":1.77/StatusNotifierItem"), TD_OK);
  CHECK_EQ_INT(send_call(&conn, 90, TD_TRAY_DBUS_WATCHER_IFACE,
                         "RegisterStatusNotifierItem", "s", body, w.len),
               TD_OK);

  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 90);
  CHECK_EQ_INT((int)m.body_len, 0);

  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_SIGNAL);
  CHECK(strcmp(m.interface, TD_TRAY_DBUS_WATCHER_IFACE) == 0);
  CHECK(strcmp(m.member, "StatusNotifierItemRegistered") == 0);
  CHECK(strcmp(m.path, TD_TRAY_DBUS_WATCHER_PATH) == 0);
  {
    td_dbus_reader rd;
    td_dbus_reader_init(&rd, msg + m.body_offset, m.body_len);
    char service[TD_TRAY_DBUS_STR_MAX];
    CHECK_EQ_INT(td_dbus_r_string(&rd, service, sizeof(service)), TD_OK);
    CHECK(strcmp(service, ":1.77/StatusNotifierItem") == 0);
  }

  /* The watcher resolves the new item's properties with Properties.GetAll on
   * the item's bus name; answer with the a{sv} a StatusNotifierItem publishes. */
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_CALL);
  CHECK(strcmp(m.interface, TD_TRAY_DBUS_PROPS_IFACE) == 0);
  CHECK(strcmp(m.member, "GetAll") == 0);
  CHECK(strcmp(m.destination, ":1.77") == 0);
  CHECK(strcmp(m.path, "/StatusNotifierItem") == 0);
  {
    unsigned char gbody[512];
    td_dbus_writer gw;
    td_dbus_writer_init(&gw, gbody, sizeof(gbody));
    td_dbus_array_mark gmark;
    CHECK_EQ_INT(td_dbus_w_array_open(&gw, '{', &gmark), TD_OK);
    td_dbus_w_dict_entry_begin(&gw);
    td_dbus_w_string(&gw, "Id");
    td_dbus_w_variant_header(&gw, "s");
    td_dbus_w_string(&gw, "wire");
    td_dbus_w_dict_entry_begin(&gw);
    td_dbus_w_string(&gw, "IconName");
    td_dbus_w_variant_header(&gw, "s");
    td_dbus_w_string(&gw, "wire-icon");
    td_dbus_w_dict_entry_begin(&gw);
    td_dbus_w_string(&gw, "Title");
    td_dbus_w_variant_header(&gw, "s");
    td_dbus_w_string(&gw, "Wire");
    td_dbus_w_dict_entry_begin(&gw);
    td_dbus_w_string(&gw, "Status");
    td_dbus_w_variant_header(&gw, "s");
    td_dbus_w_string(&gw, "NeedsAttention");
    td_dbus_w_dict_entry_begin(&gw);
    td_dbus_w_string(&gw, "Menu");
    td_dbus_w_variant_header(&gw, "o");
    td_dbus_w_string(&gw, "/MenuBar");
    CHECK_EQ_INT(td_dbus_w_array_close(&gw, &gmark), TD_OK);
    CHECK_EQ_INT(queue_reply(sv[0], m.serial, "a{sv}", gbody, gw.len), TD_OK);
  }

  /* --menu-open: the watcher notifies the item the menu is opening with
   * com.canonical.dbusmenu AboutToShow before asking for the layout. */
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_CALL);
  CHECK(strcmp(m.interface, TD_DBUSMENU_IFACE) == 0);
  CHECK(strcmp(m.member, "AboutToShow") == 0);
  CHECK(strcmp(m.destination, ":1.77") == 0);
  CHECK(strcmp(m.path, "/MenuBar") == 0);
  CHECK_EQ_INT(queue_reply(sv[0], m.serial, NULL, NULL, 0), TD_OK);

  /* The item has a Menu object, so the watcher fetches its layout with
   * com.canonical.dbusmenu GetLayout on the item's bus name. */
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_CALL);
  CHECK(strcmp(m.interface, TD_DBUSMENU_IFACE) == 0);
  CHECK(strcmp(m.member, "GetLayout") == 0);
  CHECK(strcmp(m.destination, ":1.77") == 0);
  CHECK(strcmp(m.path, "/MenuBar") == 0);
  {
    unsigned char lbody[1024];
    td_dbus_writer lw;
    td_dbus_writer_init(&lw, lbody, sizeof(lbody));
    td_dbus_array_mark rp, rc, cp, cc;
    CHECK_EQ_INT(td_dbus_w_u32(&lw, 1), TD_OK); /* revision */
    /* root node: (0, {label:Root}, [child "Open", child separator, "Quit"]) */
    CHECK_EQ_INT(td_dbus_w_struct_begin(&lw), TD_OK);
    CHECK_EQ_INT(td_dbus_w_u32(&lw, 0), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_open(&lw, '{', &rp), TD_OK);
    CHECK_EQ_INT(td_dbus_w_dict_entry_begin(&lw), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&lw, "label"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_variant_header(&lw, "s"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&lw, "Root"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_close(&lw, &rp), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_open(&lw, 'v', &rc), TD_OK);
    /* child id 1 "Open" */
    CHECK_EQ_INT(td_dbus_w_variant_header(&lw, "(ia{sv}av)"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_struct_begin(&lw), TD_OK);
    CHECK_EQ_INT(td_dbus_w_u32(&lw, 1), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_open(&lw, '{', &cp), TD_OK);
    CHECK_EQ_INT(td_dbus_w_dict_entry_begin(&lw), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&lw, "label"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_variant_header(&lw, "s"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&lw, "Open"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_close(&lw, &cp), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_open(&lw, 'v', &cc), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_close(&lw, &cc), TD_OK);
    /* child id 2 separator */
    CHECK_EQ_INT(td_dbus_w_variant_header(&lw, "(ia{sv}av)"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_struct_begin(&lw), TD_OK);
    CHECK_EQ_INT(td_dbus_w_u32(&lw, 2), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_open(&lw, '{', &cp), TD_OK);
    CHECK_EQ_INT(td_dbus_w_dict_entry_begin(&lw), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&lw, "type"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_variant_header(&lw, "s"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&lw, "separator"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_close(&lw, &cp), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_open(&lw, 'v', &cc), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_close(&lw, &cc), TD_OK);
    /* child id 3 "Quit" */
    CHECK_EQ_INT(td_dbus_w_variant_header(&lw, "(ia{sv}av)"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_struct_begin(&lw), TD_OK);
    CHECK_EQ_INT(td_dbus_w_u32(&lw, 3), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_open(&lw, '{', &cp), TD_OK);
    CHECK_EQ_INT(td_dbus_w_dict_entry_begin(&lw), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&lw, "label"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_variant_header(&lw, "s"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&lw, "Quit"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_close(&lw, &cp), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_open(&lw, 'v', &cc), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_close(&lw, &cc), TD_OK);
    /* child id 4 "Mute": a checked checkbox (toggle-type/toggle-state). */
    CHECK_EQ_INT(td_dbus_w_variant_header(&lw, "(ia{sv}av)"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_struct_begin(&lw), TD_OK);
    CHECK_EQ_INT(td_dbus_w_u32(&lw, 4), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_open(&lw, '{', &cp), TD_OK);
    CHECK_EQ_INT(td_dbus_w_dict_entry_begin(&lw), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&lw, "label"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_variant_header(&lw, "s"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&lw, "Mute"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_dict_entry_begin(&lw), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&lw, "toggle-type"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_variant_header(&lw, "s"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&lw, "checkmark"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_dict_entry_begin(&lw), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&lw, "toggle-state"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_variant_header(&lw, "i"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_u32(&lw, 1), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_close(&lw, &cp), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_open(&lw, 'v', &cc), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_close(&lw, &cc), TD_OK);
    /* close the root children array. */
    CHECK_EQ_INT(td_dbus_w_array_close(&lw, &rc), TD_OK);
    CHECK_EQ_INT(queue_reply(sv[0], m.serial, "u(ia{sv}av)", lbody, lw.len),
                 TD_OK);
  }

  /* --menu-click 2: the watcher sends Event(id=3, "clicked", {}, ts) back to
   * the item's menu object. */
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_CALL);
  CHECK(strcmp(m.interface, TD_DBUSMENU_IFACE) == 0);
  CHECK(strcmp(m.member, "Event") == 0);
  CHECK(strcmp(m.destination, ":1.77") == 0);
  CHECK(strcmp(m.path, "/MenuBar") == 0);
  CHECK(strcmp(m.signature, "isvu") == 0);
  {
    td_dbus_reader rd;
    td_dbus_reader_init(&rd, msg + m.body_offset, m.body_len);
    uint32_t mid = 0;
    char ev[32];
    char vsig[16];
    uint32_t ts = 0;
    CHECK_EQ_INT(td_dbus_r_u32(&rd, &mid), TD_OK);
    CHECK_EQ_INT(td_dbus_r_string(&rd, ev, sizeof(ev)), TD_OK);
    CHECK_EQ_INT(td_dbus_r_variant_header(&rd, vsig, sizeof(vsig)), TD_OK);
    size_t vend = 0;
    CHECK_EQ_INT(td_dbus_r_array_open(&rd, '{', &vend), TD_OK);
    CHECK_EQ_INT(td_dbus_r_u32(&rd, &ts), TD_OK);
    CHECK_EQ_INT((int)mid, 3);
    CHECK(strcmp(ev, "clicked") == 0);
    CHECK(strcmp(vsig, "a{sv}") == 0);
  }
  CHECK_EQ_INT(queue_reply(sv[0], m.serial, NULL, NULL, 0), TD_OK);

  /* The live dbusmenu rows are published for the shell: one section per
   * item.  The write follows the Event, so poll briefly. */
  {
    char rows[1024] = "";
    for (int i = 0; i < 100; i++) {
      FILE *mf = fopen(menu_file, "r");
      if (mf != NULL) {
        size_t n = fread(rows, 1, sizeof(rows) - 1, mf);
        rows[n] = '\0';
        fclose(mf);
        if (strstr(rows, "item :1.77") != NULL) {
          break;
        }
      }
      usleep(10000);
    }
    CHECK(strstr(rows, "item :1.77") != NULL);
    CHECK(strstr(rows, "Open|1|0|") != NULL);
    CHECK(strstr(rows, "Mute|4|0|") != NULL);
  }

  /* --tray-close: the watcher finds the item's own "Quit" entry (id 3) and
   * sends its click Event — a graceful close, never SIGKILL. */
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_CALL);
  CHECK(strcmp(m.interface, TD_DBUSMENU_IFACE) == 0);
  CHECK(strcmp(m.member, "Event") == 0);
  CHECK(strcmp(m.destination, ":1.77") == 0);
  CHECK(strcmp(m.path, "/MenuBar") == 0);
  CHECK(strcmp(m.signature, "isvu") == 0);
  {
    td_dbus_reader rd;
    td_dbus_reader_init(&rd, msg + m.body_offset, m.body_len);
    uint32_t mid = 0;
    char ev[32];
    char vsig[16];
    uint32_t ts = 0;
    CHECK_EQ_INT(td_dbus_r_u32(&rd, &mid), TD_OK);
    CHECK_EQ_INT(td_dbus_r_string(&rd, ev, sizeof(ev)), TD_OK);
    CHECK_EQ_INT(td_dbus_r_variant_header(&rd, vsig, sizeof(vsig)), TD_OK);
    size_t vend = 0;
    CHECK_EQ_INT(td_dbus_r_array_open(&rd, '{', &vend), TD_OK);
    CHECK_EQ_INT(td_dbus_r_u32(&rd, &ts), TD_OK);
    CHECK_EQ_INT((int)mid, 3);
    CHECK(strcmp(ev, "clicked") == 0);
    CHECK(strcmp(vsig, "a{sv}") == 0);
  }
  CHECK_EQ_INT(queue_reply(sv[0], m.serial, NULL, NULL, 0), TD_OK);

  /* RegisterStatusNotifierHost. */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, ":1.78"), TD_OK);
  CHECK_EQ_INT(send_call(&conn, 91, TD_TRAY_DBUS_WATCHER_IFACE,
                         "RegisterStatusNotifierHost", "s", body, w.len),
               TD_OK);
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 91);

  /* The item owner leaves the bus: NameOwnerChanged(sss) with an empty new
   * owner.  The watcher drops the item and emits StatusNotifierItemUnregistered
   * before answering the next call. */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, ":1.77"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, ":1.77"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, ""), TD_OK);
  {
    unsigned char sig[512];
    size_t sn = 0;
    CHECK_EQ_INT(td_dbus_build_message(
                     TD_DBUS_SIGNAL, 0, 94, "/org/freedesktop/DBus",
                     "org.freedesktop.DBus", "NameOwnerChanged", NULL, "sss",
                     body, w.len, sig, sizeof(sig), &sn),
                 TD_OK);
    CHECK_EQ_INT(td_dbus_send(&conn, sig, sn), TD_OK);
  }

  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_SIGNAL);
  CHECK(strcmp(m.interface, TD_TRAY_DBUS_WATCHER_IFACE) == 0);
  CHECK(strcmp(m.member, "StatusNotifierItemUnregistered") == 0);
  CHECK(strcmp(m.path, TD_TRAY_DBUS_WATCHER_PATH) == 0);
  {
    td_dbus_reader rd;
    td_dbus_reader_init(&rd, msg + m.body_offset, m.body_len);
    char service[TD_TRAY_DBUS_STR_MAX];
    CHECK_EQ_INT(td_dbus_r_string(&rd, service, sizeof(service)), TD_OK);
    CHECK(strcmp(service, ":1.77/StatusNotifierItem") == 0);
  }

  /* Properties.Get(RegisteredStatusNotifierItems) -> v holding an empty as. */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, TD_TRAY_DBUS_WATCHER_IFACE), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "RegisteredStatusNotifierItems"), TD_OK);
  CHECK_EQ_INT(send_call(&conn, 92, TD_TRAY_DBUS_PROPS_IFACE, "Get", "ss",
                         body, w.len),
               TD_OK);
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 92);
  {
    td_dbus_reader rd;
    td_dbus_reader_init(&rd, msg + m.body_offset, m.body_len);
    char sig[16];
    CHECK_EQ_INT(td_dbus_r_variant_header(&rd, sig, sizeof(sig)), TD_OK);
    CHECK(strcmp(sig, "as") == 0);
    size_t end = 0;
    CHECK_EQ_INT(td_dbus_r_array_open(&rd, 's', &end), TD_OK);
    /* The only item unregistered: the array is empty. */
    CHECK_EQ_INT((int)end, (int)rd.pos);
  }

  /* Properties.Get(IsStatusNotifierHostRegistered) -> v holding b true. */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, TD_TRAY_DBUS_WATCHER_IFACE), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "IsStatusNotifierHostRegistered"), TD_OK);
  CHECK_EQ_INT(send_call(&conn, 93, TD_TRAY_DBUS_PROPS_IFACE, "Get", "ss",
                         body, w.len),
               TD_OK);
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 93);
  {
    td_dbus_reader rd;
    td_dbus_reader_init(&rd, msg + m.body_offset, m.body_len);
    char sig[16];
    CHECK_EQ_INT(td_dbus_r_variant_header(&rd, sig, sizeof(sig)), TD_OK);
    CHECK(strcmp(sig, "b") == 0);
    int v = 0;
    CHECK_EQ_INT(td_dbus_r_bool(&rd, &v), TD_OK);
    CHECK_EQ_INT(v, 1);
  }

  td_dbus_disconnect(&conn);

  char out[4096];
  size_t used = 0;
  for (;;) {
    ssize_t r = read(outpipe[0], out + used, sizeof(out) - 1 - used);
    if (r <= 0) {
      break;
    }
    used += (size_t)r;
    if (used >= sizeof(out) - 1) {
      break;
    }
  }
  out[used] = '\0';
  close(outpipe[0]);

  int status = 0;
  CHECK_EQ_INT(waitpid(pid, &status, 0), pid);
  CHECK(WIFEXITED(status));
  CHECK_EQ_INT(WEXITSTATUS(status), 0);
  printf("--- td-trayd --serve ---\n%s-------------------------\n", out);
  CHECK(strstr(out, "td-trayd: serve name=:1.42 "
                    "service=org.kde.StatusNotifierWatcher") != NULL);
  CHECK(strstr(out, "td-trayd: call RegisterStatusNotifierItem "
                    "service=:1.77/StatusNotifierItem") != NULL);
  CHECK(strstr(out, "td-trayd: signal StatusNotifierItemRegistered "
                    "service=:1.77/StatusNotifierItem") != NULL);
  CHECK(strstr(out, "td-trayd: item id=wire icon=wire-icon title=Wire "
                    "status=needs-attention") != NULL);
  CHECK(strstr(out, "td-trayd: call RegisterStatusNotifierHost "
                    "service=:1.78") != NULL);
  CHECK(strstr(out, "td-trayd: signal NameOwnerChanged name=:1.77") != NULL);
  CHECK(strstr(out, "td-trayd: tray remove id=wire count=0") != NULL);
  CHECK(strstr(out, "td-trayd: signal StatusNotifierItemUnregistered "
                    "service=:1.77/StatusNotifierItem") != NULL);
  CHECK(strstr(out, "td-trayd: call Get property="
                    "RegisteredStatusNotifierItems") != NULL);
  CHECK(strstr(out, "td-trayd: call Get property="
                    "IsStatusNotifierHostRegistered") != NULL);
  CHECK(strstr(out, "td-trayd: item menu id=wire entries=5") != NULL);
  CHECK(strstr(out, "td-trayd: item menu id=wire row=0 menu_id=1 label=Open "
                    "kind=normal depth=1 toggle=0/-1") != NULL);
  CHECK(strstr(out, "td-trayd: item menu id=wire row=1 menu_id=2 label= "
                    "kind=separator depth=1 toggle=0/-1") != NULL);
  CHECK(strstr(out, "td-trayd: item menu id=wire row=2 menu_id=3 label=Quit "
                    "kind=normal depth=1 toggle=0/-1") != NULL);
  CHECK(strstr(out, "td-trayd: item menu id=wire row=3 menu_id=4 label=Mute "
                    "kind=normal depth=1 toggle=1/1") != NULL);
  CHECK(strstr(out, "td-trayd: item menu event id=wire menu_id=3 "
                    "event=clicked result=ok") != NULL);
  CHECK(strstr(out, "td-trayd: item menu about-to-show id=wire menu_id=0 "
                    "result=ok") != NULL);
  CHECK(strstr(out, "td-trayd: item close id=wire label=quit menu_id=3 "
                    "result=ok") != NULL);

  unlink(menu_file);

  if (g_failures != 0) {
    fprintf(stderr, "test-trayd-serve: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-trayd-serve: ok\n");
  return 0;
}
