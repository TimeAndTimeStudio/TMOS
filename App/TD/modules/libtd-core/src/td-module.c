/* td-module.c — ABI/module guard implementation. */
#include "td-module.h"

int td_module_guard(const td_module_info *info, uint32_t expected_magic,
                    uint32_t expected_abi) {
  if (info == NULL) {
    return TD_MODULE_ERR_NULL;
  }
  if (info->magic != expected_magic) {
    return TD_MODULE_ERR_MAGIC;
  }
  if (info->abi_version != expected_abi) {
    return TD_MODULE_ERR_ABI;
  }
  return TD_MODULE_OK;
}

const char *td_module_strerror(int rc) {
  switch (rc) {
    case TD_MODULE_OK:
      return "ok";
    case TD_MODULE_ERR_NULL:
      return "null module info";
    case TD_MODULE_ERR_MAGIC:
      return "module magic mismatch";
    case TD_MODULE_ERR_ABI:
      return "module ABI version mismatch";
    default:
      return "unknown module error";
  }
}
