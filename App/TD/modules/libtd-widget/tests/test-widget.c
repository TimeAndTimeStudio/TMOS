/* test-widget.c — ABI/link smoke test for libtd-widget (phase M0 stub). */
#include "test.h"
#include "td-widget.h"
#include "td-core.h"

int main(void) {
  const td_module_info *info = td_widget_module_info();
  CHECK(info != NULL);
  CHECK_EQ_INT(td_module_guard(info, TD_MODULE_ABI_MAGIC, TD_WIDGET_ABI_VERSION), 0);
  /* reject a bumped ABI */
  {
    td_module_info bad = *info;
    bad.abi_version = TD_WIDGET_ABI_VERSION + 1u;
    CHECK(td_module_guard(&bad, TD_MODULE_ABI_MAGIC, TD_WIDGET_ABI_VERSION) != 0);
  }
  /* dep on libtd-core links and its ABI guard passes */
  CHECK_EQ_INT(td_widget_selftest(), 0);

  if (g_failures != 0) {
    fprintf(stderr, "test-widget: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-widget: ok\n");
  return 0;
}
