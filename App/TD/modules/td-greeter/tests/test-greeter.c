/* test-greeter.c — link/ABI smoke test for td-greeter (phase M0 stub). */
#include "test.h"
#include "td-core.h"
#include "td-widget.h"
#include "td-config.h"
#include "td-input.h"
#include "td-render.h"

int main(void) {
  CHECK(td_core_module_info() != NULL);
  CHECK(td_widget_module_info() != NULL);
  CHECK(td_config_module_info() != NULL);
  CHECK(td_input_module_info() != NULL);
  CHECK(td_render_module_info() != NULL);
  CHECK_EQ_INT(td_module_guard(td_core_module_info(), TD_MODULE_ABI_MAGIC, TD_CORE_ABI_VERSION), 0);
  if (g_failures != 0) { fprintf(stderr, "test-greeter: %d failure(s)\n", g_failures); return 1; }
  printf("test-greeter: ok\n");
  return 0;
}
