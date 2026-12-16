/* test-session.c — link/ABI smoke test for td-session (phase M0 stub). */
#include "test.h"
#include "td-core.h"
#include "td-config.h"
#include "td-dbus.h"

int main(void) {
  CHECK(td_core_module_info() != NULL);
  CHECK(td_config_module_info() != NULL);
  CHECK(td_dbus_module_info() != NULL);
  CHECK_EQ_INT(td_module_guard(td_core_module_info(), TD_MODULE_ABI_MAGIC, TD_CORE_ABI_VERSION), 0);
  if (g_failures != 0) { fprintf(stderr, "test-session: %d failure(s)\n", g_failures); return 1; }
  printf("test-session: ok\n");
  return 0;
}
