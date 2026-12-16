/* td-text.h — public header for libtd-text (phase M0 stub). */
#ifndef TD_TEXT_H
#define TD_TEXT_H

#include "td-module.h"

#define TD_TEXT_ABI_VERSION 1u

TD_MODULE_DECLARE(td_text_module_info);

/* Returns 0 when this module's libtd-core dependency satisfies its ABI guard. */
int td_text_selftest(void);

#endif /* TD_TEXT_H */
