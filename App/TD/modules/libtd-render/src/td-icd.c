/* td-icd.c — dlopen-based Vulkan ICD discovery. */
#include "td-icd.h"

#include <dlfcn.h>
#include <string.h>

#include "td-core.h"

int td_icd_open(const char *path, td_icd *out) {
  if (path == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  memset(out, 0, sizeof(*out));
  void *dl = dlopen(path, RTLD_NOW | RTLD_LOCAL);
  if (dl == NULL) {
    return TD_ERR_IO;
  }
  /* dlsym is not address-mixed-case safe; the Vulkan ICD entry point is exact. */
  void *sym = dlsym(dl, "vk_icdGetInstanceProcAddr");
  if (sym == NULL) {
    dlclose(dl);
    return TD_ERR_NOTFOUND;
  }
  out->dl = dl;
  out->get_proc = sym;
  td_strlcpy(out->path, path, sizeof(out->path));
  return TD_OK;
}

void td_icd_close(td_icd *icd) {
  if (icd == NULL) {
    return;
  }
  if (icd->dl != NULL) {
    dlclose(icd->dl);
  }
  memset(icd, 0, sizeof(*icd));
}

int td_icd_open_first(const char *const *paths, size_t n, td_icd *out) {
  if (paths == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i < n; i++) {
    if (td_icd_open(paths[i], out) == TD_OK) {
      return TD_OK;
    }
  }
  return TD_ERR_NOTFOUND;
}
