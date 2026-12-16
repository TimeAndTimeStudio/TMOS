/* td-module.h — TD library ABI / module guard (plan section 4.5.2).
 *
 * Every TD shared library exports exactly one `td_module_info` accessor whose
 * symbol name is declared here.  A consumer passes the expected magic and ABI
 * version to td_module_guard() before using the library; a mismatch is
 * rejected instead of silently misusing a changed ABI.
 */
#ifndef TD_MODULE_H
#define TD_MODULE_H

#include <stddef.h>
#include <stdint.h>

#define TD_MODULE_ABI_MAGIC 0x54444d31u /* "TDM1" */

typedef struct {
  uint32_t magic;       /* must equal TD_MODULE_ABI_MAGIC */
  uint32_t abi_version; /* per-library ABI, from module.conf abi_version */
  const char *name;     /* module name, e.g. "libtd-core" */
  const char *version;  /* module version, e.g. "0.1.0" */
} td_module_info;

/* guard results (0 = ok, < 0 = rejected) */
enum {
  TD_MODULE_OK = 0,
  TD_MODULE_ERR_NULL = -1,
  TD_MODULE_ERR_MAGIC = -2,
  TD_MODULE_ERR_ABI = -3,
};

/* Verify a module's info against the caller's expectation. */
int td_module_guard(const td_module_info *info, uint32_t expected_magic,
                    uint32_t expected_abi);

/* Human readable text for a guard result. */
const char *td_module_strerror(int rc);

/* Declare/define a module's unique info accessor. */
#define TD_MODULE_DECLARE(sym) const td_module_info *sym(void)

#define TD_MODULE_DEFINE(sym, nm, ver, abi)                     \
  static const td_module_info sym##_info = {                    \
      TD_MODULE_ABI_MAGIC, (uint32_t)(abi), (nm), (ver)};       \
  const td_module_info *sym(void) { return &sym##_info; }

#endif /* TD_MODULE_H */
