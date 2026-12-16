/* td-vulkan.c — create a VkInstance / enumerate physical devices via an ICD. */
#include "td-vulkan.h"

#include <string.h>

#include "td-core.h"
#include "td-error.h"

typedef void (*td_vk_destroy_instance_fn)(td_vk_instance inst, const void *alloc);

int td_vk_load(const char *path, td_vk_icd *out) {
  if (path == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  memset(out, 0, sizeof(*out));
  int rc = td_icd_open(path, &out->icd);
  if (rc != TD_OK) {
    return rc;
  }
  out->get_proc = (td_vk_get_instance_proc_addr)out->icd.get_proc;
  out->create_instance =
      (td_vk_create_instance_fn)out->get_proc(NULL, "vkCreateInstance");
  if (out->create_instance == NULL) {
    td_icd_close(&out->icd);
    return TD_ERR_NOTFOUND;
  }
  return TD_OK;
}

void td_vk_unload(td_vk_icd *out) {
  if (out == NULL) {
    return;
  }
  td_icd_close(&out->icd);
  out->get_proc = NULL;
  out->create_instance = NULL;
  out->instance = NULL;
}

int td_vk_create_instance(td_vk_icd *vk, const char *app_name,
                          td_vk_instance *out) {
  return td_vk_create_instance_ext(vk, app_name, NULL, 0, out);
}

int td_vk_create_instance_ext(td_vk_icd *vk, const char *app_name,
                              const char *const *extensions,
                              uint32_t extension_count, td_vk_instance *out) {
  if (vk == NULL || vk->create_instance == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (extension_count > 0 && extensions == NULL) {
    return TD_ERR_INVALID;
  }
  td_vk_application_info app;
  memset(&app, 0, sizeof(app));
  app.sType = TD_VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app.pApplicationName = app_name ? app_name : "td";
  app.applicationVersion = 1;
  app.pEngineName = "td-render";
  app.engineVersion = 1;
  app.apiVersion = TD_VK_API_VERSION_1_0;

  td_vk_instance_create_info ci;
  memset(&ci, 0, sizeof(ci));
  ci.sType = TD_VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  ci.pApplicationInfo = &app;
  ci.enabledExtensionCount = extension_count;
  ci.ppEnabledExtensionNames = extensions;

  *out = NULL;
  td_vk_result r = vk->create_instance(&ci, NULL, out);
  if (r != TD_VK_SUCCESS) {
    return TD_ERR_IO;
  }
  vk->instance = *out;
  return TD_OK;
}

void td_vk_destroy_instance(td_vk_icd *vk, td_vk_instance inst) {
  if (vk == NULL || inst == NULL) {
    return;
  }
  td_vk_destroy_instance_fn destroy =
      (td_vk_destroy_instance_fn)vk->get_proc(inst, "vkDestroyInstance");
  if (destroy != NULL) {
    destroy(inst, NULL);
  }
  if (vk->instance == inst) {
    vk->instance = NULL;
  }
}

int td_vk_enumerate_physdevs(td_vk_icd *vk, td_vk_instance inst,
                             td_vk_physdev *out, uint32_t cap, uint32_t *count) {
  if (vk == NULL || inst == NULL || count == NULL) {
    return TD_ERR_INVALID;
  }
  td_vk_enumerate_physdevs_fn fn =
      (td_vk_enumerate_physdevs_fn)vk->get_proc(inst,
                                                "vkEnumeratePhysicalDevices");
  if (fn == NULL) {
    return TD_ERR_NOTFOUND;
  }
  uint32_t n = 0;
  td_vk_result r = fn(inst, &n, NULL);
  if (r != TD_VK_SUCCESS && r != TD_VK_INCOMPLETE) {
    return TD_ERR_IO;
  }
  uint32_t want = n < cap ? n : cap;
  if (want > 0 && out != NULL) {
    r = fn(inst, &want, out);
    if (r != TD_VK_SUCCESS && r != TD_VK_INCOMPLETE) {
      return TD_ERR_IO;
    }
  }
  *count = n;
  return TD_OK;
}

/* --- pure selection helpers ---------------------------------------------- */

int td_vk_pick_graphics_family(const td_vk_queue_family *fams, uint32_t count) {
  if (fams == NULL) {
    return -1;
  }
  for (uint32_t i = 0; i < count; i++) {
    if ((fams[i].flags & TD_VK_QUEUE_GRAPHICS_BIT) != 0 &&
        fams[i].queue_count > 0) {
      return (int)i;
    }
  }
  return -1;
}

int td_vk_pick_memory_type(const td_vk_phys_memory *mem, uint32_t type_bits,
                           uint32_t required_flags) {
  if (mem == NULL) {
    return -1;
  }
  int fallback = -1;
  for (uint32_t i = 0; i < mem->memory_type_count && i < TD_VK_MAX_MEMORY_TYPES;
       i++) {
    if ((type_bits & (1u << i)) == 0) {
      continue;
    }
    uint32_t flags = mem->types[i].property_flags;
    if ((flags & required_flags) != required_flags) {
      continue;
    }
    if ((flags & TD_VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0) {
      return (int)i; /* best: device-local */
    }
    if (fallback < 0) {
      fallback = (int)i;
    }
  }
  return fallback;
}

/* --- device creation ------------------------------------------------------ */

int td_vk_get_queue_family_props(td_vk_icd *vk, td_vk_physdev dev,
                                 td_vk_queue_family *out, uint32_t cap,
                                 uint32_t *count) {
  if (vk == NULL || dev == NULL || count == NULL) {
    return TD_ERR_INVALID;
  }
  td_vk_get_queue_family_props_fn fn =
      (td_vk_get_queue_family_props_fn)vk->get_proc(
          vk->instance, "vkGetPhysicalDeviceQueueFamilyProperties");
  if (fn == NULL) {
    return TD_ERR_NOTFOUND;
  }
  uint32_t n = 0;
  fn(dev, &n, NULL);
  uint32_t want = n < cap ? n : cap;
  if (want > 0 && out != NULL) {
    fn(dev, &want, out);
  }
  *count = n;
  return TD_OK;
}

int td_vk_get_phys_memory(td_vk_icd *vk, td_vk_physdev dev,
                          td_vk_phys_memory *out) {
  if (vk == NULL || dev == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  td_vk_get_phys_memory_fn fn = (td_vk_get_phys_memory_fn)vk->get_proc(
      vk->instance, "vkGetPhysicalDeviceMemoryProperties");
  if (fn == NULL) {
    return TD_ERR_NOTFOUND;
  }
  memset(out, 0, sizeof(*out));
  fn(dev, out);
  if (out->memory_type_count > TD_VK_MAX_MEMORY_TYPES) {
    out->memory_type_count = TD_VK_MAX_MEMORY_TYPES;
  }
  if (out->memory_heap_count > TD_VK_MAX_MEMORY_HEAPS) {
    out->memory_heap_count = TD_VK_MAX_MEMORY_HEAPS;
  }
  return TD_OK;
}

int td_vk_create_device(td_vk_icd *vk, td_vk_instance inst, td_vk_physdev dev,
                        const char *const *extensions, uint32_t ext_count,
                        td_vk_device *out_device, td_vk_queue *out_queue,
                        uint32_t *out_family) {
  if (vk == NULL || inst == NULL || dev == NULL || out_device == NULL ||
      out_queue == NULL || out_family == NULL) {
    return TD_ERR_INVALID;
  }
  td_vk_create_device_fn create = (td_vk_create_device_fn)vk->get_proc(
      inst, "vkCreateDevice");
  if (create == NULL) {
    return TD_ERR_NOTFOUND;
  }
  td_vk_get_device_queue_fn get_queue = (td_vk_get_device_queue_fn)vk->get_proc(
      inst, "vkGetDeviceQueue");

  td_vk_queue_family fams[TD_VK_MAX_QUEUE_FAMILIES];
  uint32_t fam_count = 0;
  int rc = td_vk_get_queue_family_props(vk, dev, fams,
                                        TD_VK_MAX_QUEUE_FAMILIES, &fam_count);
  if (rc != TD_OK || fam_count == 0) {
    return TD_ERR_IO;
  }
  int family = td_vk_pick_graphics_family(fams, fam_count);
  if (family < 0) {
    return TD_ERR_NOTFOUND;
  }

  float priority = 1.0f;
  td_vk_device_queue_create_info qci;
  memset(&qci, 0, sizeof(qci));
  qci.sType = TD_VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
  qci.queue_family_index = (uint32_t)family;
  qci.queue_count = 1;
  qci.pQueuePriorities = &priority;

  td_vk_device_create_info dci;
  memset(&dci, 0, sizeof(dci));
  dci.sType = TD_VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
  dci.queue_create_info_count = 1;
  dci.pQueueCreateInfos = &qci;
  dci.enabled_extension_count = ext_count;
  dci.ppEnabledExtensionNames = extensions;

  *out_device = NULL;
  td_vk_result r = create(dev, &dci, NULL, out_device);
  if (r != TD_VK_SUCCESS || *out_device == NULL) {
    return TD_ERR_IO;
  }
  *out_queue = NULL;
  if (get_queue != NULL) {
    get_queue(*out_device, (uint32_t)family, 0, out_queue);
  }
  *out_family = (uint32_t)family;
  return TD_OK;
}

void td_vk_destroy_device(td_vk_icd *vk, td_vk_device dev) {
  if (vk == NULL || dev == NULL) {
    return;
  }
  td_vk_destroy_device_fn destroy = (td_vk_destroy_device_fn)vk->get_proc(
      vk->instance, "vkDestroyDevice");
  if (destroy != NULL) {
    destroy(dev, NULL);
  }
}