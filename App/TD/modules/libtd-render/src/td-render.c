/* td-render.c — libtd-render module identity + ICD candidate table. */
#include "td-render.h"

#include <string.h>

#include "td-core.h"

TD_MODULE_DEFINE(td_render_module_info, TD_MODULE_NAME, TD_MODULE_VERSION,
                 TD_RENDER_ABI_VERSION)

static const char *const g_icd_candidates[] = {
    "libvulkan_radeon.so", /* AMD RADV (RX 6600) */
    "libvulkan_intel.so",  /* Intel ANV (N100) */
    "libvulkan_lvp.so",    /* Mesa llvmpipe (QEMU) */
    NULL,
};

const char *const *td_render_icd_candidates(void) { return g_icd_candidates; }

int td_render_selftest(void) {
  if (td_module_guard(td_core_module_info(), TD_MODULE_ABI_MAGIC,
                      TD_CORE_ABI_VERSION) != TD_MODULE_OK) {
    return -1;
  }
  /* pure selection on an empty table must fail cleanly, not crash */
  td_drm_resources empty;
  memset(&empty, 0, sizeof(empty));
  td_drm_output out;
  if (td_drm_select_output(&empty, &out) == TD_OK) {
    return -2;
  }
  /* linear modifier must win when offered */
  const uint64_t mods[] = {0x0100000000000002ull, TD_DRM_FORMAT_MOD_LINEAR};
  uint64_t chosen = TD_DRM_FORMAT_MOD_INVALID;
  if (td_scanout_pick_modifier(mods, 2, &chosen) != TD_OK ||
      chosen != TD_DRM_FORMAT_MOD_LINEAR) {
    return -3;
  }
  return 0;
}
