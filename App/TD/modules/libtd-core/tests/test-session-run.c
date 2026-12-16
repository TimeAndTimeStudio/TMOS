/* test-session-run.c — td-session starts/stops real components (M6).
 *
 * Uses throwaway /bin/sh scripts as session components: they append to a marker
 * file on start (with the exported XDG_CURRENT_DESKTOP) and on SIGTERM, so the
 * fixture can prove start order, reverse teardown, environment export and the
 * all-or-nothing behaviour for a missing required executable.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "test.h"
#include "td-core.h"
#include "td-error.h"

static void write_script(const char *path, const char *name,
                         const char *marker) {
  FILE *f = fopen(path, "w");
  CHECK(f != NULL);
  if (f == NULL) {
    return;
  }
  fprintf(f,
          "#!/bin/sh\n"
          "printf 'start %s %%s\\n' \"$XDG_CURRENT_DESKTOP\" >> '%s'\n"
          "trap 'printf \"stop %s\\n\" >> \"%s\"; exit 0' TERM\n"
          "while :; do sleep 0.05; done\n",
          name, marker, name, marker);
  fclose(f);
}

static char *read_all(const char *path) {
  FILE *f = fopen(path, "r");
  if (f == NULL) {
    return NULL;
  }
  char *buf = calloc(1, 4096);
  if (buf != NULL) {
    size_t n = fread(buf, 1, 4095, f);
    buf[n] = '\0';
  }
  fclose(f);
  return buf;
}

int main(void) {
  char dir[] = "/tmp/td-sessrun-XXXXXX";
  CHECK(mkdtemp(dir) != NULL);
  char marker[512], a[512], b[512];
  snprintf(marker, sizeof(marker), "%s/marker", dir);
  snprintf(a, sizeof(a), "%s/a.sh", dir);
  snprintf(b, sizeof(b), "%s/b.sh", dir);
  write_script(a, "a", marker);
  write_script(b, "b", marker);
  CHECK_EQ_INT(chmod(a, 0755), 0);
  CHECK_EQ_INT(chmod(b, 0755), 0);

  td_session_plan *plan = td_session_plan_create();
  CHECK(plan != NULL);
  CHECK_EQ_INT(td_session_plan_add(plan, "a", a, 1), TD_OK);
  CHECK_EQ_INT(td_session_plan_add(plan, "b", b, 1), TD_OK);
  CHECK_EQ_INT(td_session_plan_set_env(plan, "XDG_CURRENT_DESKTOP", "TD"),
               TD_OK);

  td_session_run *run = td_session_run_create(plan);
  CHECK(run != NULL);
  CHECK_EQ_INT(td_session_run_start(run), TD_OK);
  CHECK_EQ_INT((int)td_session_run_alive(run), 2);
  CHECK(td_session_run_pid(run, 0) > 0);
  CHECK(td_session_run_pid(run, 1) > 0);
  CHECK(td_session_run_pid(run, 9) == -1);
  /* Starting twice is rejected. */
  CHECK_EQ_INT(td_session_run_start(run), TD_ERR_BUSY);

  /* Both children run and see XDG_CURRENT_DESKTOP=TD.  Their *write* order is
   * not observable (two independent processes); start order is proven
   * deterministically by the ready-path handshake below. */
  int started = 0;
  for (int i = 0; i < 400; i++) {
    char *s = read_all(marker);
    if (s != NULL) {
      started = strstr(s, "start a TD") != NULL &&
                strstr(s, "start b TD") != NULL;
      free(s);
    }
    if (started) {
      break;
    }
    usleep(10000);
  }
  CHECK(started && "components did not start with the session env");

  /* Teardown is the reverse of start-up. */
  int signalled = td_session_run_stop(run, 2000);
  CHECK_EQ_INT(signalled, 2);
  CHECK_EQ_INT((int)td_session_run_alive(run), 0);
  char *after = read_all(marker);
  CHECK(after != NULL);
  if (after != NULL) {
    /* Both components got SIGTERM and wrote their teardown line.  The manager
     * signals in reverse plan order, but two independent children cannot be
     * observed to write in a guaranteed order; the plan-level order is covered
     * by td_session_plan_stop_pos() in test-session.c. */
    CHECK(strstr(after, "stop a") != NULL);
    CHECK(strstr(after, "stop b") != NULL);
    free(after);
  }
  td_session_run_destroy(run);

  /* Ready-path handshake: the second component only starts after the first
   * created the "socket" file, exactly like shell-after-compositor. */
  char rp[600], one[600], two[600], ready_log[600];
  snprintf(rp, sizeof(rp), "%s/session.sock", dir);
  snprintf(ready_log, sizeof(ready_log), "%s/ready.log", dir);
  snprintf(one, sizeof(one), "%s/one.sh", dir);
  snprintf(two, sizeof(two), "%s/two.sh", dir);
  {
    FILE *f = fopen(one, "w");
    CHECK(f != NULL);
    if (f != NULL) {
      fprintf(f, "#!/bin/sh\nsleep 0.2\n: > '%s'\nwhile :; do sleep 0.05; done\n",
              rp);
      fclose(f);
    }
    f = fopen(two, "w");
    CHECK(f != NULL);
    if (f != NULL) {
      fprintf(f,
              "#!/bin/sh\nif [ -e '%s' ]; then printf ready > '%s'; fi\n"
              "while :; do sleep 0.05; done\n",
              rp, ready_log);
      fclose(f);
    }
    CHECK_EQ_INT(chmod(one, 0755), 0);
    CHECK_EQ_INT(chmod(two, 0755), 0);
  }
  td_session_plan *rp_plan = td_session_plan_create();
  CHECK(rp_plan != NULL);
  CHECK_EQ_INT(td_session_plan_add(rp_plan, "one", one, 1), TD_OK);
  CHECK_EQ_INT(td_session_plan_add(rp_plan, "two", two, 1), TD_OK);
  td_session_run *rprun = td_session_run_create(rp_plan);
  CHECK(rprun != NULL);
  CHECK_EQ_INT(td_session_run_start_ready(rprun, rp, 2000), TD_OK);
  CHECK_EQ_INT((int)td_session_run_alive(rprun), 2);
  int ready_seen = 0;
  for (int i = 0; i < 100; i++) {
    if (access(ready_log, F_OK) == 0) {
      ready_seen = 1;
      break;
    }
    usleep(10000);
  }
  CHECK(ready_seen && "second component did not see the ready path");
  CHECK(td_session_run_stop(rprun, 1000) >= 1);
  CHECK_EQ_INT((int)td_session_run_alive(rprun), 0);
  td_session_run_destroy(rprun);

  /* A ready path that never appears aborts the start and cleans up. */
  char never[600];
  snprintf(never, sizeof(never), "%s/never.sock", dir);
  td_session_plan *np = td_session_plan_create();
  CHECK(np != NULL);
  CHECK_EQ_INT(td_session_plan_add(np, "one", one, 1), TD_OK);
  td_session_run *nrun = td_session_run_create(np);
  CHECK(nrun != NULL);
  CHECK_EQ_INT(td_session_run_start_ready(nrun, never, 100), TD_ERR_NOTFOUND);
  CHECK_EQ_INT((int)td_session_run_alive(nrun), 0);
  td_session_run_destroy(nrun);
  td_session_plan_destroy(np);
  td_session_plan_destroy(rp_plan);
  unlink(one);
  unlink(two);
  unlink(rp);
  unlink(ready_log);

  /* A missing *required* executable starts nothing (and leaves nothing). */
  unlink(marker);
  td_session_plan *bad = td_session_plan_create();
  CHECK(bad != NULL);
  CHECK_EQ_INT(td_session_plan_add(bad, "a", a, 1), TD_OK);
  CHECK_EQ_INT(td_session_plan_add(bad, "missing", "td-no-such-session-bin", 1),
               TD_OK);
  td_session_run *badrun = td_session_run_create(bad);
  CHECK(badrun != NULL);
  CHECK_EQ_INT(td_session_run_start(badrun), TD_ERR_NOTFOUND);
  CHECK_EQ_INT((int)td_session_run_alive(badrun), 0);
  CHECK(access(marker, F_OK) != 0); /* nothing was spawned */
  td_session_run_destroy(badrun);

  /* A missing optional executable is skipped. */
  td_session_plan *opt = td_session_plan_create();
  CHECK(opt != NULL);
  CHECK_EQ_INT(td_session_plan_add(opt, "optional", "td-no-such-session-bin", 0),
               TD_OK);
  CHECK_EQ_INT(td_session_plan_add(opt, "a", a, 1), TD_OK);
  td_session_run *optrun = td_session_run_create(opt);
  CHECK(optrun != NULL);
  CHECK_EQ_INT(td_session_run_start(optrun), TD_OK);
  CHECK_EQ_INT((int)td_session_run_alive(optrun), 1);
  CHECK(td_session_run_stop(optrun, 1000) >= 1);
  CHECK_EQ_INT((int)td_session_run_alive(optrun), 0);
  td_session_run_destroy(optrun);

  /* A component that exits by itself is reaped by poll(). */
  td_session_plan *quick = td_session_plan_create();
  CHECK(quick != NULL);
  CHECK_EQ_INT(td_session_plan_add(quick, "quick", "/bin/true", 1), TD_OK);
  td_session_run *qrun = td_session_run_create(quick);
  CHECK(qrun != NULL);
  CHECK_EQ_INT(td_session_run_start(qrun), TD_OK);
  int reaped = 0;
  for (int i = 0; i < 200 && reaped == 0; i++) {
    reaped = td_session_run_poll(qrun);
    if (reaped == 0) {
      usleep(10000);
    }
  }
  CHECK(reaped == 1);
  CHECK_EQ_INT((int)td_session_run_alive(qrun), 0);
  td_session_run_destroy(qrun);

  /* Bad args. */
  CHECK(td_session_run_create(NULL) == NULL);
  CHECK_EQ_INT(td_session_run_start(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_session_run_stop(NULL, 10), TD_ERR_INVALID);
  CHECK_EQ_INT((int)td_session_run_alive(NULL), 0);

  td_session_plan_destroy(plan);
  td_session_plan_destroy(bad);
  td_session_plan_destroy(opt);
  td_session_plan_destroy(quick);
  unlink(marker);
  unlink(a);
  unlink(b);
  rmdir(dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-session-run: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-session-run: ok\n");
  return 0;
}