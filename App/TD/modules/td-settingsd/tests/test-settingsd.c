/* test-settingsd.c — link/ABI smoke test for td-settingsd (phase M0 stub). */
#include "test.h"
#include "td-core.h"
#include "td-config.h"
#include "td-dbus.h"
#include "td-audio.h"

int main(void) {
  CHECK(td_core_module_info() != NULL);
  CHECK(td_config_module_info() != NULL);
  CHECK(td_dbus_module_info() != NULL);
  CHECK(td_audio_module_info() != NULL);
  CHECK_EQ_INT(td_module_guard(td_core_module_info(), TD_MODULE_ABI_MAGIC, TD_CORE_ABI_VERSION), 0);
  if (g_failures != 0) { fprintf(stderr, "test-settingsd: %d failure(s)\n", g_failures); return 1; }
  printf("test-settingsd: ok\n");
  return 0;
}
