/* test-abi.c — verify the module guard rejects mismatched magic/ABI. */
#include "test.h"
#include "td-core.h"

int main(void) {
  /* the library's own identity passes with the expected magic + ABI */
  const td_module_info *info = td_core_module_info();
  CHECK(info != NULL);
  CHECK_EQ_INT(td_module_guard(info, TD_MODULE_ABI_MAGIC, TD_CORE_ABI_VERSION),
               TD_MODULE_OK);
  CHECK(info->name != NULL && info->version != NULL);

  /* a NULL info is rejected */
  CHECK_EQ_INT(td_module_guard(NULL, TD_MODULE_ABI_MAGIC, 1u), TD_MODULE_ERR_NULL);
  CHECK(td_module_strerror(TD_MODULE_ERR_NULL) != NULL);

  /* wrong magic is rejected */
  {
    td_module_info bad = *info;
    bad.magic = 0xDEADBEEFu;
    CHECK_EQ_INT(td_module_guard(&bad, TD_MODULE_ABI_MAGIC, TD_CORE_ABI_VERSION),
                 TD_MODULE_ERR_MAGIC);
  }

  /* wrong ABI version is rejected (the load-time reject path) */
  {
    td_module_info bad = *info;
    bad.abi_version = TD_CORE_ABI_VERSION + 1u;
    CHECK_EQ_INT(td_module_guard(&bad, TD_MODULE_ABI_MAGIC, TD_CORE_ABI_VERSION),
                 TD_MODULE_ERR_ABI);
  }
  {
    td_module_info bad = *info;
    bad.abi_version = TD_CORE_ABI_VERSION - 1u;
    CHECK_EQ_INT(td_module_guard(&bad, TD_MODULE_ABI_MAGIC, TD_CORE_ABI_VERSION),
                 TD_MODULE_ERR_ABI);
  }

  if (g_failures != 0) {
    fprintf(stderr, "test-abi: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-abi: ok\n");
  return 0;
}
