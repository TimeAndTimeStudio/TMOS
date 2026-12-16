/* td-render.h — public header for libtd-render (Vulkan + KMS scanout).
 *
 * M1 slice: DRM/KMS types + output selection, Vulkan ICD discovery by dlopen.
 * Actual scanout (image allocation, ADDFB2, page-flip) lands later in M1.
 */
#ifndef TD_RENDER_H
#define TD_RENDER_H

#include "td-drm.h"
#include "td-icd.h"
#include "td-kms.h"
#include "td-module.h"
#include "td-scanout.h"
#include "td-vkcomp.h"
#include "td-vkimage.h"
#include "td-vulkan.h"

#define TD_RENDER_ABI_VERSION 1u

TD_MODULE_DECLARE(td_render_module_info);

/* Returns 0 when this module's libtd-core dependency satisfies its ABI guard. */
int td_render_selftest(void);

/* Candidate ICD paths for the target GPUs (plan section 8).  NULL-terminated. */
const char *const *td_render_icd_candidates(void);

#endif /* TD_RENDER_H */
