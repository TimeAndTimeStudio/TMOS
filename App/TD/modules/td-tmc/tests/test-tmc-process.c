/* test-tmc-process.c — app table, node detection, identify order, close plan. */
#include "test.h"
#include "td-tmc-test-util.h"

int main(void) {
  char out[16384];
  int status = -1;

  char *apps[] = {"td-tmc", "--apps", NULL};
  CHECK_EQ_INT(tmc_run(apps, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "apps=8\n") != NULL);
  CHECK(strstr(out, "app id=tmc name=TMC entry=src/index.js "
                    "launch=run-tmc.sh timeout=10000\n") != NULL);
  CHECK(strstr(out, "app id=tmg name=TMG entry=server/server.js "
                    "launch=run-tmg.sh timeout=10000\n") != NULL);
  CHECK(strstr(out, "app id=tml name=TML entry=src/index.js "
                    "launch=run-tml.sh timeout=40000\n") != NULL);
  CHECK(strstr(out, "app id=tmv name=TMV entry=server.js "
                    "launch=run-tmv.sh timeout=10000\n") != NULL);

  char *def[] = {"td-tmc", "--app-def", "tmssh", NULL};
  CHECK_EQ_INT(tmc_run(def, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "entry=src/index.js\n") != NULL);
  CHECK(strstr(out, "launch=run-tmssh.sh\n") != NULL);
  CHECK(strstr(out, "timeout=10000\n") != NULL);

  char *bad_def[] = {"td-tmc", "--app-def", "nope", NULL};
  CHECK_EQ_INT(tmc_run(bad_def, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  /* Server root: node runtime + entry arg under app(s)/<id>/. */
  char *server[] = {"td-tmc", "--proc-identify", "tmc", "/usr/bin/node-22",
                    "/home/u/apps/tmc", "src/index.js", NULL};
  CHECK_EQ_INT(tmc_run(server, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "node=1\n") != NULL);
  CHECK(strstr(out, "kind=server\n") != NULL);

  /* Absolute entry argument. */
  char *abs_server[] = {"td-tmc", "--proc-identify", "tmv", "/usr/bin/node",
                        "/", "/opt/apps/tmv/server.js", NULL};
  CHECK_EQ_INT(tmc_run(abs_server, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "kind=server\n") != NULL);

  /* Versioned nodejs runtime. */
  char *nodejs[] = {"td-tmc", "--proc-identify", "tmt", "nodejs-22.3.1",
                    "/opt/apps/tmt", "src/index.js", NULL};
  CHECK_EQ_INT(tmc_run(nodejs, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "node=1\n") != NULL);
  CHECK(strstr(out, "kind=server\n") != NULL);

  /* Not a node runtime: no server match. */
  char *not_node[] = {"td-tmc", "--proc-identify", "tmc", "/usr/bin/code",
                      "/home/u/apps/tmc", "src/index.js", NULL};
  CHECK_EQ_INT(tmc_run(not_node, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "node=0\n") != NULL);
  CHECK(strstr(out, "kind=none\n") != NULL);

  /* UI root: executable basename equals the app id. */
  char *ui[] = {"td-tmc", "--proc-identify", "tmf", "/opt/apps/tmf/tmf",
                "/opt/apps/tmf", NULL};
  CHECK_EQ_INT(tmc_run(ui, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "path-match=1\n") != NULL);
  CHECK(strstr(out, "kind=ui\n") != NULL);

  /* Renderer child processes are not a UI root. */
  char *ui_child[] = {"td-tmc", "--proc-identify", "tmf", "/opt/apps/tmf/tmf",
                      "/opt/apps/tmf", "--type=renderer", NULL};
  CHECK_EQ_INT(tmc_run(ui_child, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "kind=none\n") != NULL);

  /* Wrong app directory must not match. */
  char *wrong[] = {"td-tmc", "--proc-identify", "tmc", "/opt/apps/tmf/tmf",
                   "/opt/apps/tmf", NULL};
  CHECK_EQ_INT(tmc_run(wrong, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "path-match=0\n") != NULL);
  CHECK(strstr(out, "kind=none\n") != NULL);

  /* Launcher: run-<id>.sh argument resolved against the cwd. */
  char *launcher[] = {"td-tmc", "--proc-identify", "tms", "/usr/bin/bash",
                      "/opt/apps/tms", "run-tms.sh", NULL};
  CHECK_EQ_INT(tmc_run(launcher, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "node=0\n") != NULL);
  CHECK(strstr(out, "kind=launcher\n") != NULL);

  /* Close-window plan drops server roots but keeps launcher/UI order. */
  char *close_plan[] = {"td-tmc", "--close-plan", "server:10", "launcher:11",
                        "ui:12", "server:13", NULL};
  CHECK_EQ_INT(tmc_run(close_plan, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "plan=2\n") != NULL);
  CHECK(strstr(out, "entry kind=launcher pid=11\n") != NULL);
  CHECK(strstr(out, "entry kind=ui pid=12\n") != NULL);
  CHECK(strstr(out, "kind=server") == NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmc-process: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmc-process: ok\n");
  return 0;
}