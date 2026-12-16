/* vk_mock2.c — fake Vulkan ICD implementing the M1 bootstrap + scanout subset.
 * Built into <tmp>/aux/vk_mock2.so for libtd-render's Vulkan tests.
 *
 * Layouts mirror the Vulkan ABI; the mock is compiled standalone so it repeats
 * the offsets it needs.  It reports 2 physical devices, 2 queue families, 2
 * memory types, and can create/bind/export an image memory via /dev/null fd.
 */
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

typedef int32_t vk_result;
typedef void *vk_handle;

#define VK_SUCCESS 0
#define VK_INCOMPLETE 5
#define VK_QUEUE_GRAPHICS_BIT 0x1u
#define VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT 0x1u
#define VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT 0x2u

typedef struct {
  uint32_t flags;
  uint32_t queue_count;
  uint32_t timestamp_valid_bits;
  uint32_t min_image_transfer_granularity[3];
} mock_queue_family;

typedef struct {
  uint32_t property_flags;
  uint32_t heap_index;
} mock_memory_type;

typedef struct {
  uint64_t size;
  uint32_t flags;
} mock_memory_heap;

typedef struct {
  uint32_t memory_type_count;
  mock_memory_type types[32];
  uint32_t memory_heap_count;
  mock_memory_heap heaps[16];
} mock_phys_memory;

static int g_dummy;
static int g_device;
static int g_queue;
static int g_image;
static int g_memory;
static int g_fd_cache = -1;

/* recorded observations for the tests to assert */
uint32_t g_mock_created_family = 0xffffffffu;
uint32_t g_mock_create_calls = 0;
uint32_t g_mock_image_tiling = 0xffffffffu;
uint32_t g_mock_image_ext_handle_type = 0;
uint32_t g_mock_modifier_count = 0;
uint64_t g_mock_modifier0 = 0;
uint32_t g_mock_alloc_type_index = 0xffffffffu;
uint32_t g_mock_alloc_export_handle_type = 0;
uint32_t g_mock_alloc_dedicated_image_ok = 0;

static uint32_t rd32(const void *base, size_t off) {
  uint32_t v;
  memcpy(&v, (const unsigned char *)base + off, sizeof(v));
  return v;
}

static void *rdptr(const void *base, size_t off) {
  void *v;
  memcpy(&v, (const unsigned char *)base + off, sizeof(v));
  return v;
}

static int32_t mock_create_instance(const void *ci, const void *alloc,
                                    vk_handle *out) {
  if (ci == NULL || out == NULL) {
    return -1;
  }
  *out = &g_dummy;
  (void)alloc;
  return VK_SUCCESS;
}

static int32_t mock_enumerate_physdevs(vk_handle inst, uint32_t *count,
                                       vk_handle *out) {
  const uint32_t total = 2;
  (void)inst;
  if (count == NULL) {
    return -1;
  }
  if (out == NULL) {
    *count = total;
    return VK_SUCCESS;
  }
  uint32_t n = *count < total ? *count : total;
  for (uint32_t i = 0; i < n; i++) {
    out[i] = (vk_handle)(uintptr_t)(i + 1);
  }
  *count = n;
  return (n < total) ? VK_INCOMPLETE : VK_SUCCESS;
}

static void mock_get_queue_family_props(vk_handle dev, uint32_t *count,
                                        mock_queue_family *out) {
  const uint32_t total = 2;
  (void)dev;
  if (count == NULL) {
    return;
  }
  if (out == NULL) {
    *count = total;
    return;
  }
  uint32_t n = *count < total ? *count : total;
  if (n > 0) {
    memset(&out[0], 0, sizeof(out[0]));
    out[0].flags = VK_QUEUE_GRAPHICS_BIT;
    out[0].queue_count = 4;
  }
  if (n > 1) {
    memset(&out[1], 0, sizeof(out[1]));
    out[1].flags = 0x2u; /* compute only */
    out[1].queue_count = 1;
  }
  *count = n;
}

static void mock_get_phys_memory(vk_handle dev, mock_phys_memory *out) {
  (void)dev;
  if (out == NULL) {
    return;
  }
  memset(out, 0, sizeof(*out));
  out->memory_type_count = 2;
  out->memory_heap_count = 1;
  out->types[0].property_flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
  out->types[0].heap_index = 0;
  out->types[1].property_flags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
  out->types[1].heap_index = 0;
  out->heaps[0].size = 256u * 1024u * 1024u;
}

static int32_t mock_create_device(vk_handle dev, const void *ci,
                                  const void *alloc, vk_handle *out) {
  (void)dev;
  (void)alloc;
  if (ci == NULL || out == NULL) {
    return -1;
  }
  uint32_t qcic = rd32(ci, 20);
  if (qcic != 1) {
    return -2;
  }
  const void *qptr = rdptr(ci, 24);
  if (qptr == NULL) {
    return -3;
  }
  g_mock_created_family = rd32(qptr, 16);
  g_mock_create_calls++;
  *out = &g_device;
  return VK_SUCCESS;
}

static void mock_destroy_device(vk_handle dev, const void *alloc) {
  (void)dev;
  (void)alloc;
}

static void mock_get_device_queue(vk_handle dev, uint32_t family,
                                  uint32_t index, vk_handle *out) {
  (void)dev;
  (void)family;
  (void)index;
  if (out != NULL) {
    *out = &g_queue;
  }
}

static void mock_destroy_instance(vk_handle inst, const void *alloc) {
  (void)inst;
  (void)alloc;
}

/* --- image / dmabuf export ------------------------------------------------ */

static int32_t mock_create_image(vk_handle dev, const void *ci, const void *alloc,
                                 vk_handle *out) {
  (void)dev;
  (void)alloc;
  if (ci == NULL || out == NULL) {
    return -1;
  }
  g_mock_image_tiling = rd32(ci, 52); /* VkImageCreateInfo.tiling */
  const void *ext = rdptr(ci, 8);     /* pNext -> external image */
  g_mock_image_ext_handle_type = 0;
  g_mock_modifier_count = 0;
  g_mock_modifier0 = 0;
  if (ext != NULL && rd32(ext, 0) == 1000072001u) {
    g_mock_image_ext_handle_type = rd32(ext, 16);
    const void *mod = rdptr(ext, 8); /* -> drm modifier list */
    if (mod != NULL && rd32(mod, 0) == 1000158003u) {
      g_mock_modifier_count = rd32(mod, 16);
      const uint64_t *mods = rdptr(mod, 24);
      if (mods != NULL && g_mock_modifier_count > 0) {
        g_mock_modifier0 = mods[0];
      }
    }
  }
  *out = &g_image;
  return VK_SUCCESS;
}

static void mock_get_image_mem_req(vk_handle dev, vk_handle image,
                                   void *req_out) {
  (void)dev;
  (void)image;
  /* VkMemoryRequirements { u64 size; u64 alignment; u32 memoryTypeBits } */
  uint64_t size = 1920ull * 1080ull * 4ull;
  uint64_t alignment = 256;
  uint32_t bits = 0x3;
  unsigned char *p = req_out;
  memcpy(p + 0, &size, 8);
  memcpy(p + 8, &alignment, 8);
  memcpy(p + 16, &bits, 4);
}

static int32_t mock_allocate_memory(vk_handle dev, const void *ci,
                                    const void *alloc, vk_handle *out) {
  (void)dev;
  (void)alloc;
  if (ci == NULL || out == NULL) {
    return -1;
  }
  g_mock_alloc_type_index = rd32(ci, 24); /* memoryTypeIndex */
  g_mock_alloc_export_handle_type = 0;
  g_mock_alloc_dedicated_image_ok = 0;
  const void *exp = rdptr(ci, 8); /* pNext -> export alloc info */
  if (exp != NULL && rd32(exp, 0) == 1000072002u) {
    g_mock_alloc_export_handle_type = rd32(exp, 16);
    const void *ded = rdptr(exp, 8); /* -> dedicated alloc info */
    if (ded != NULL && rd32(ded, 0) == 1000127001u) {
      g_mock_alloc_dedicated_image_ok = (rdptr(ded, 16) != NULL) ? 1u : 0u;
    }
  }
  *out = &g_memory;
  return VK_SUCCESS;
}

static void mock_free_memory(vk_handle dev, vk_handle mem, const void *alloc) {
  (void)dev;
  (void)mem;
  (void)alloc;
}

static int32_t mock_bind_image(vk_handle dev, vk_handle image, vk_handle mem,
                               uint64_t offset) {
  (void)dev;
  (void)image;
  (void)mem;
  (void)offset;
  return VK_SUCCESS;
}

static int32_t mock_get_memory_fd(vk_handle dev, const void *info, int *fd) {
  (void)dev;
  if (info == NULL || fd == NULL) {
    return -1;
  }
  if (rd32(info, 24) != 0x00000200u) { /* handleType must be DMA_BUF */
    return -2;
  }
  if (g_fd_cache < 0) {
    g_fd_cache = open("/dev/null", O_RDONLY);
  }
  *fd = g_fd_cache;
  return VK_SUCCESS;
}

static void mock_image_subresource_layout(vk_handle dev, vk_handle image,
                                          const void *sub, void *layout) {
  (void)dev;
  (void)image;
  (void)sub;
  /* VkSubresourceLayout: offset,size,rowPitch,arrayPitch,depthPitch (u64 x5) */
  unsigned char *p = layout;
  uint64_t offset = 0, size = 0, row = 1920ull * 4ull, ap = 0, dp = 0;
  memcpy(p + 0, &offset, 8);
  memcpy(p + 8, &size, 8);
  memcpy(p + 16, &row, 8);
  memcpy(p + 24, &ap, 8);
  memcpy(p + 32, &dp, 8);
}

static int32_t mock_drm_modifier_props(vk_handle dev, vk_handle image,
                                       void *props) {
  (void)dev;
  (void)image;
  if (props == NULL) {
    return -1;
  }
  uint64_t mod = 0; /* LINEAR */
  memcpy((unsigned char *)props + 16, &mod, 8);
  return VK_SUCCESS;
}

static void mock_destroy_image(vk_handle dev, vk_handle image,
                               const void *alloc) {
  (void)dev;
  (void)image;
  (void)alloc;
}

void *vk_icdGetInstanceProcAddr(vk_handle instance, const char *name) {
  (void)instance;
  if (strcmp(name, "vkCreateInstance") == 0) {
    return (void *)mock_create_instance;
  }
  if (strcmp(name, "vkEnumeratePhysicalDevices") == 0) {
    return (void *)mock_enumerate_physdevs;
  }
  if (strcmp(name, "vkDestroyInstance") == 0) {
    return (void *)mock_destroy_instance;
  }
  if (strcmp(name, "vkGetPhysicalDeviceQueueFamilyProperties") == 0) {
    return (void *)mock_get_queue_family_props;
  }
  if (strcmp(name, "vkGetPhysicalDeviceMemoryProperties") == 0) {
    return (void *)mock_get_phys_memory;
  }
  if (strcmp(name, "vkCreateDevice") == 0) {
    return (void *)mock_create_device;
  }
  if (strcmp(name, "vkDestroyDevice") == 0) {
    return (void *)mock_destroy_device;
  }
  if (strcmp(name, "vkGetDeviceQueue") == 0) {
    return (void *)mock_get_device_queue;
  }
  if (strcmp(name, "vkCreateImage") == 0) {
    return (void *)mock_create_image;
  }
  if (strcmp(name, "vkGetImageMemoryRequirements") == 0) {
    return (void *)mock_get_image_mem_req;
  }
  if (strcmp(name, "vkAllocateMemory") == 0) {
    return (void *)mock_allocate_memory;
  }
  if (strcmp(name, "vkFreeMemory") == 0) {
    return (void *)mock_free_memory;
  }
  if (strcmp(name, "vkBindImageMemory") == 0) {
    return (void *)mock_bind_image;
  }
  if (strcmp(name, "vkGetMemoryFdKHR") == 0) {
    return (void *)mock_get_memory_fd;
  }
  if (strcmp(name, "vkGetImageSubresourceLayout") == 0) {
    return (void *)mock_image_subresource_layout;
  }
  if (strcmp(name, "vkGetImageDrmFormatModifierPropertiesEXT") == 0) {
    return (void *)mock_drm_modifier_props;
  }
  if (strcmp(name, "vkDestroyImage") == 0) {
    return (void *)mock_destroy_image;
  }
  return NULL;
}
