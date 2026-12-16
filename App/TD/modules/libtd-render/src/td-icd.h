/* td-icd.h — Vulkan ICD discovery by direct dlopen (no Vulkan loader).
 *
 * TD never links libvulkan; it dlopens a driver ICD and resolves
 * vk_icdGetInstanceProcAddr (plan section 4.3/4.4).
 */
#ifndef TD_ICD_H
#define TD_ICD_H

#include <stddef.h>

#define TD_ICD_PATH_MAX 256

typedef struct {
  void *dl;              /* dlopen handle */
  void *get_proc;        /* PFN_vkGetInstanceProcAddr */
  char path[TD_ICD_PATH_MAX];
} td_icd;

/* dlopen one ICD path and resolve vk_icdGetInstanceProcAddr. */
int td_icd_open(const char *path, td_icd *out);
void td_icd_close(td_icd *icd);

/* Try candidate paths in order; open the first that loads with the symbol. */
int td_icd_open_first(const char *const *paths, size_t n, td_icd *out);

#endif /* TD_ICD_H */
