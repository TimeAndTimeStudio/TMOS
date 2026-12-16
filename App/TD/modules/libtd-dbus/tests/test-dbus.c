/* test-dbus.c — ABI/link smoke test for libtd-dbus (phase M0 stub). */
#include "test.h"
#include "td-dbus.h"
#include "td-core.h"

int main(void) {
  const td_module_info *info = td_dbus_module_info();
  CHECK(info != NULL);
  CHECK_EQ_INT(td_module_guard(info, TD_MODULE_ABI_MAGIC, TD_DBUS_ABI_VERSION), 0);
  /* reject a bumped ABI */
  {
    td_module_info bad = *info;
    bad.abi_version = TD_DBUS_ABI_VERSION + 1u;
    CHECK(td_module_guard(&bad, TD_MODULE_ABI_MAGIC, TD_DBUS_ABI_VERSION) != 0);
  }
  /* dep on libtd-core links and its ABI guard passes */
  CHECK_EQ_INT(td_dbus_selftest(), 0);

  if (g_failures != 0) {
    fprintf(stderr, "test-dbus: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-dbus: ok\n");
  return 0;
}
