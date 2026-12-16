/* test-render.c — ABI/link smoke test for libtd-render (phase M0 stub). */
#include "test.h"
#include "td-render.h"
#include "td-core.h"

int main(void) {
  const td_module_info *info = td_render_module_info();
  CHECK(info != NULL);
  CHECK_EQ_INT(td_module_guard(info, TD_MODULE_ABI_MAGIC, TD_RENDER_ABI_VERSION), 0);
  /* reject a bumped ABI */
  {
    td_module_info bad = *info;
    bad.abi_version = TD_RENDER_ABI_VERSION + 1u;
    CHECK(td_module_guard(&bad, TD_MODULE_ABI_MAGIC, TD_RENDER_ABI_VERSION) != 0);
  }
  /* dep on libtd-core links and its ABI guard passes */
  CHECK_EQ_INT(td_render_selftest(), 0);

  if (g_failures != 0) {
    fprintf(stderr, "test-render: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-render: ok\n");
  return 0;
}
