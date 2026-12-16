#define _GNU_SOURCE
#include "kms-vulkan-copy.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>
#include <libdrm/drm_fourcc.h>
#include <vulkan/vulkan.h>

struct tms_kms_vulkan_copy {
  VkInstance instance;
  VkPhysicalDevice physical;
  VkDevice device;
  VkQueue queue;
  uint32_t family;
  VkCommandPool pool;
  PFN_vkGetMemoryFdPropertiesKHR fd_properties;
  PFN_vkGetSemaphoreFdKHR semaphore_fd;
};

struct imported_image { VkImage image; VkDeviceMemory memory; };

static int fail(char *error, size_t size, const char *operation, int code) {
  if (error && size) snprintf(error, size, "Vulkan DMA-BUF %s (%d)", operation, code);
  return -1;
}

static VkFormat rgb_format(uint32_t format) {
  switch (format) {
    case DRM_FORMAT_XRGB8888: case DRM_FORMAT_ARGB8888:
      return VK_FORMAT_B8G8R8A8_UNORM;
    case DRM_FORMAT_XBGR8888: case DRM_FORMAT_ABGR8888:
      return VK_FORMAT_R8G8B8A8_UNORM;
    case DRM_FORMAT_XRGB2101010: case DRM_FORMAT_ARGB2101010:
      return VK_FORMAT_A2R10G10B10_UNORM_PACK32;
    case DRM_FORMAT_XBGR2101010: case DRM_FORMAT_ABGR2101010:
      return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    default: return VK_FORMAT_UNDEFINED;
  }
}

static bool has_device_extension(VkPhysicalDevice physical, const char *name) {
  uint32_t count = 0;
  if (vkEnumerateDeviceExtensionProperties(physical, NULL, &count, NULL) != VK_SUCCESS ||
      !count || count > 4096) return false;
  VkExtensionProperties *properties = calloc(count, sizeof(*properties));
  if (!properties) return false;
  bool found = false;
  if (vkEnumerateDeviceExtensionProperties(physical, NULL, &count, properties) == VK_SUCCESS)
    for (uint32_t i = 0; i < count; i++)
      if (!strcmp(properties[i].extensionName, name)) found = true;
  free(properties);
  return found;
}

struct tms_kms_vulkan_copy *tms_kms_vulkan_copy_create(
    const char *render_node, char *error, size_t error_size) {
  struct stat device_stat;
  if (!render_node || stat(render_node, &device_stat) || !S_ISCHR(device_stat.st_mode)) {
    fail(error, error_size, "requires an existing DRM render node", errno); return NULL;
  }
  struct tms_kms_vulkan_copy *c = calloc(1, sizeof(*c));
  if (!c) { fail(error, error_size, "context allocation", ENOMEM); return NULL; }
  VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
      .pApplicationName = "TMS KMS GPU copy", .apiVersion = VK_API_VERSION_1_2};
  VkInstanceCreateInfo instance = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
      .pApplicationInfo = &app};
  VkResult result = vkCreateInstance(&instance, NULL, &c->instance);
  if (result != VK_SUCCESS) { fail(error, error_size, "create instance", result); goto failed; }
  uint32_t count = 0;
  result = vkEnumeratePhysicalDevices(c->instance, &count, NULL);
  if (result != VK_SUCCESS || !count || count > 64) {
    fail(error, error_size, "enumerate GPUs", result); goto failed;
  }
  VkPhysicalDevice devices[64];
  result = vkEnumeratePhysicalDevices(c->instance, &count, devices);
  if (result != VK_SUCCESS) { fail(error, error_size, "enumerate GPUs", result); goto failed; }
  for (uint32_t i = 0; i < count; i++) {
    if (!has_device_extension(devices[i], VK_EXT_PHYSICAL_DEVICE_DRM_EXTENSION_NAME)) continue;
    VkPhysicalDeviceDrmPropertiesEXT drm = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRM_PROPERTIES_EXT};
    VkPhysicalDeviceProperties2 properties = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
        .pNext = &drm};
    vkGetPhysicalDeviceProperties2(devices[i], &properties);
    const bool supported_vendor = properties.properties.vendorID == 0x1002 ||
        properties.properties.vendorID == 0x8086;
    /* Ivy Bridge HD 2500 (PCI IDs 0152/015a) has no supported Vulkan path;
       it uses the EGL/GLES compositor instead. */
    const bool legacy_intel = properties.properties.vendorID == 0x8086 &&
        (properties.properties.deviceID == 0x0152 || properties.properties.deviceID == 0x015a);
    if (supported_vendor && !legacy_intel &&
        properties.properties.apiVersion >= VK_API_VERSION_1_2 && drm.hasRender &&
        drm.renderMajor == (int64_t)major(device_stat.st_rdev) &&
        drm.renderMinor == (int64_t)minor(device_stat.st_rdev)) {
      c->physical = devices[i]; break;
    }
  }
  if (!c->physical) { fail(error, error_size, "found no supported Vulkan GPU matching the EGL render node", ENODEV); goto failed; }
  const char *extensions[] = {VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
      VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME, VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME,
      VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME, VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME};
  for (size_t i = 0; i < sizeof(extensions) / sizeof(extensions[0]); i++)
    if (!has_device_extension(c->physical, extensions[i])) {
      if (error && error_size) snprintf(error, error_size, "selected Vulkan driver is missing %s", extensions[i]);
      goto failed;
    }
  uint32_t families = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(c->physical, &families, NULL);
  if (!families || families > 64) { fail(error, error_size, "invalid queue count", ENODEV); goto failed; }
  VkQueueFamilyProperties queues[64];
  vkGetPhysicalDeviceQueueFamilyProperties(c->physical, &families, queues);
  c->family = UINT32_MAX;
  for (uint32_t i = 0; i < families; i++)
    if (queues[i].queueCount && (queues[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) { c->family = i; break; }
  if (c->family == UINT32_MAX) { fail(error, error_size, "no graphics/blit queue", ENODEV); goto failed; }
  const float priority = 1.f;
  VkDeviceQueueCreateInfo queue = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
      .queueFamilyIndex = c->family, .queueCount = 1, .pQueuePriorities = &priority};
  VkDeviceCreateInfo device = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
      .queueCreateInfoCount = 1, .pQueueCreateInfos = &queue,
      .enabledExtensionCount = sizeof(extensions) / sizeof(extensions[0]), .ppEnabledExtensionNames = extensions};
  result = vkCreateDevice(c->physical, &device, NULL, &c->device);
  if (result != VK_SUCCESS) { fail(error, error_size, "create device", result); goto failed; }
  vkGetDeviceQueue(c->device, c->family, 0, &c->queue);
  c->fd_properties = (PFN_vkGetMemoryFdPropertiesKHR)vkGetDeviceProcAddr(c->device, "vkGetMemoryFdPropertiesKHR");
  c->semaphore_fd = (PFN_vkGetSemaphoreFdKHR)vkGetDeviceProcAddr(c->device, "vkGetSemaphoreFdKHR");
  if (!c->fd_properties || !c->semaphore_fd) { fail(error, error_size, "missing memory/semaphore FD entry point", ENOSYS); goto failed; }
  VkCommandPoolCreateInfo pool = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, .queueFamilyIndex = c->family};
  result = vkCreateCommandPool(c->device, &pool, NULL, &c->pool);
  if (result != VK_SUCCESS) { fail(error, error_size, "create command pool", result); goto failed; }
  return c;
failed:
  tms_kms_vulkan_copy_destroy(c); return NULL;
}

static void release_image(struct tms_kms_vulkan_copy *c, struct imported_image *image) {
  if (image->image) vkDestroyImage(c->device, image->image, NULL);
  if (image->memory) vkFreeMemory(c->device, image->memory, NULL);
  memset(image, 0, sizeof(*image));
}

static int wait_dma_buf(int fd, bool write, char *error, size_t error_size) {
  struct dma_buf_export_sync_file sync = {.flags = write ? DMA_BUF_SYNC_WRITE : DMA_BUF_SYNC_READ, .fd = -1};
  if (ioctl(fd, DMA_BUF_IOCTL_EXPORT_SYNC_FILE, &sync) < 0)
    return fail(error, error_size, "export producer fence", errno);
  struct pollfd poll_fd = {.fd = sync.fd, .events = POLLIN};
  struct timespec start, now;
  clock_gettime(CLOCK_MONOTONIC, &start);
  int ready, timeout = 2000;
  for (;;) {
    ready = poll(&poll_fd, 1, timeout);
    if (ready >= 0 || errno != EINTR) break;
    clock_gettime(CLOCK_MONOTONIC, &now);
    int64_t elapsed = (now.tv_sec - start.tv_sec) * 1000 + (now.tv_nsec - start.tv_nsec) / 1000000;
    timeout = elapsed < 2000 ? 2000 - (int)elapsed : 0;
  }
  close(sync.fd);
  if (ready <= 0 || !(poll_fd.revents & POLLIN) || (poll_fd.revents & (POLLERR | POLLNVAL)))
    return fail(error, error_size, "wait producer fence", ready == 0 ? ETIMEDOUT : EIO);
  return 0;
}

static int import_image(struct tms_kms_vulkan_copy *c, const struct tms_kms_plane *p,
    const int *fds, bool destination, struct imported_image *out, char *error, size_t error_size) {
  VkFormat format = rgb_format(p->format);
  uint64_t modifier = ((uint64_t)p->modifier_hi << 32) | p->modifier_lo;
  if (format == VK_FORMAT_UNDEFINED || !p->width || !p->height || p->width > 16384 ||
      p->height > 16384 || !p->fd_count || p->fd_count > 4 || modifier == DRM_FORMAT_MOD_INVALID)
    return fail(error, error_size, "unsupported RGB format, dimensions or modifier", EINVAL);
  struct stat object;
  if (fstat(fds[0], &object) || object.st_size <= 0)
    return fail(error, error_size, "invalid DMA-BUF object size", EINVAL);
  for (uint32_t i = 0; i < p->fd_count; i++) {
    struct stat plane_object;
    if (fds[i] < 0 || !p->pitches[i] || fstat(fds[i], &plane_object) ||
        plane_object.st_dev != object.st_dev || plane_object.st_ino != object.st_ino ||
        (uint64_t)p->offsets[i] >= (uint64_t)object.st_size)
      return fail(error, error_size, "requires explicit layouts in one DMA-BUF object", EINVAL);
  }
  VkDrmFormatModifierPropertiesListEXT list = {.sType = VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT};
  VkFormatProperties2 properties = {.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2, .pNext = &list};
  vkGetPhysicalDeviceFormatProperties2(c->physical, format, &properties);
  if (!list.drmFormatModifierCount || list.drmFormatModifierCount > 4096)
    return fail(error, error_size, "no modifier layouts for RGB format", ENOTSUP);
  VkDrmFormatModifierPropertiesEXT *modifiers = calloc(list.drmFormatModifierCount, sizeof(*modifiers));
  if (!modifiers) return fail(error, error_size, "modifier query allocation", ENOMEM);
  list.pDrmFormatModifierProperties = modifiers;
  vkGetPhysicalDeviceFormatProperties2(c->physical, format, &properties);
  bool supported = false;
  uint32_t driver_planes = 0;
  const VkFormatFeatureFlags feature = destination ? VK_FORMAT_FEATURE_BLIT_DST_BIT : VK_FORMAT_FEATURE_BLIT_SRC_BIT;
  for (uint32_t i = 0; i < list.drmFormatModifierCount; i++) {
    if (modifiers[i].drmFormatModifier != modifier) continue;
    driver_planes = modifiers[i].drmFormatModifierPlaneCount;
    if (driver_planes == p->fd_count && (modifiers[i].drmFormatModifierTilingFeatures & feature)) supported = true;
  }
  free(modifiers);
  if (!supported) {
    if (error && error_size) snprintf(error, error_size,
        "Vulkan DMA-BUF modifier %016llx cannot blit %s: declared planes=%u driver planes=%u fourcc=%c%c%c%c",
        (unsigned long long)modifier, destination ? "destination" : "source", p->fd_count, driver_planes,
        (char)p->format, (char)(p->format >> 8), (char)(p->format >> 16), (char)(p->format >> 24));
    return -1;
  }
  VkPhysicalDeviceImageDrmFormatModifierInfoEXT mod = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT,
      .drmFormatModifier = modifier, .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
  VkPhysicalDeviceExternalImageFormatInfo external = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO, .pNext = &mod,
      .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
  VkPhysicalDeviceImageFormatInfo2 query = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
      .pNext = &external, .format = format, .type = VK_IMAGE_TYPE_2D,
      .tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT,
      .usage = destination ? VK_IMAGE_USAGE_TRANSFER_DST_BIT : VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
  VkExternalImageFormatProperties external_properties = {.sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
  VkImageFormatProperties2 image_properties = {.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2,
      .pNext = &external_properties};
  VkResult result = vkGetPhysicalDeviceImageFormatProperties2(c->physical, &query, &image_properties);
  if (result != VK_SUCCESS || !(external_properties.externalMemoryProperties.externalMemoryFeatures &
      VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT))
    return fail(error, error_size, "format/modifier is not importable for transfer", result);
  VkSubresourceLayout layouts[4] = {0};
  for (uint32_t i = 0; i < p->fd_count; i++) {
    layouts[i].offset = p->offsets[i]; layouts[i].rowPitch = p->pitches[i];
  }
  VkImageDrmFormatModifierExplicitCreateInfoEXT explicit = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT,
      .drmFormatModifier = modifier, .drmFormatModifierPlaneCount = p->fd_count, .pPlaneLayouts = layouts};
  VkExternalMemoryImageCreateInfo memory_image = {.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
      .pNext = &explicit, .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
  VkImageCreateInfo image = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = &memory_image,
      .imageType = VK_IMAGE_TYPE_2D, .format = format, .extent = {p->width, p->height, 1},
      .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = query.tiling, .usage = query.usage, .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
  result = vkCreateImage(c->device, &image, NULL, &out->image);
  if (result != VK_SUCCESS) return fail(error, error_size, "create explicit-layout image", result);
  VkMemoryRequirements requirements;
  vkGetImageMemoryRequirements(c->device, out->image, &requirements);
  VkMemoryFdPropertiesKHR fd_properties = {.sType = VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR};
  result = c->fd_properties(c->device, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, fds[0], &fd_properties);
  uint32_t types = requirements.memoryTypeBits & fd_properties.memoryTypeBits;
  if (result != VK_SUCCESS || !types || requirements.size > (uint64_t)object.st_size)
    return fail(error, error_size, "incompatible DMA-BUF memory size/type", result);
  uint32_t memory_type = 0;
  while (!(types & (1u << memory_type))) memory_type++;
  int imported_fd = fcntl(fds[0], F_DUPFD_CLOEXEC, 3);
  if (imported_fd < 0) return fail(error, error_size, "duplicate import FD", errno);
  VkImportMemoryFdInfoKHR import = {.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR,
      .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, .fd = imported_fd};
  VkMemoryDedicatedAllocateInfo dedicated = {.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
      .pNext = &import, .image = out->image};
  VkMemoryAllocateInfo allocation = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &dedicated,
      .allocationSize = (VkDeviceSize)object.st_size, .memoryTypeIndex = memory_type};
  result = vkAllocateMemory(c->device, &allocation, NULL, &out->memory);
  if (result != VK_SUCCESS) { close(imported_fd); return fail(error, error_size, "import memory FD", result); }
  result = vkBindImageMemory(c->device, out->image, out->memory, 0);
  return result == VK_SUCCESS ? 0 : fail(error, error_size, "bind imported image", result);
}

int tms_kms_vulkan_copy_rgb(struct tms_kms_vulkan_copy *c,
    const struct tms_kms_plane *source, const int *source_fds,
    const struct tms_kms_plane *destination, const int *destination_fds,
    char *error, size_t error_size) {
  if (!c || !source || !source_fds || !destination || !destination_fds ||
      !source->fd_count || source->fd_count > 4 || !destination->fd_count || destination->fd_count > 4 ||
      source->width != destination->width || source->height != destination->height)
    return fail(error, error_size, "invalid copy arguments", EINVAL);
  struct stat source_object, destination_object;
  if (fstat(source_fds[0], &source_object) || fstat(destination_fds[0], &destination_object) ||
      (source_object.st_dev == destination_object.st_dev && source_object.st_ino == destination_object.st_ino))
    return fail(error, error_size, "source and snapshot must be distinct DMA-BUF objects", EINVAL);
  struct imported_image src = {0}, dst = {0};
  VkCommandBuffer command = VK_NULL_HANDLE;
  VkFence fence = VK_NULL_HANDLE;
  VkSemaphore semaphore = VK_NULL_HANDLE;
  bool submitted = false;
  int rc = -1;
  if (import_image(c, source, source_fds, false, &src, error, error_size) ||
      import_image(c, destination, destination_fds, true, &dst, error, error_size) ||
      wait_dma_buf(source_fds[0], false, error, error_size) ||
      wait_dma_buf(destination_fds[0], true, error, error_size)) goto done;
  VkCommandBufferAllocateInfo allocate = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = c->pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
  VkResult result = vkAllocateCommandBuffers(c->device, &allocate, &command);
  if (result != VK_SUCCESS) { fail(error, error_size, "allocate command buffer", result); goto done; }
  VkCommandBufferBeginInfo begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
  result = vkBeginCommandBuffer(command, &begin);
  if (result != VK_SUCCESS) { fail(error, error_size, "begin copy commands", result); goto done; }
  VkImageMemoryBarrier acquire[2] = {0}, release[2] = {0};
  for (unsigned i = 0; i < 2; i++) {
    VkImageLayout layout = i ? VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    VkAccessFlags access = i ? VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_TRANSFER_READ_BIT;
    acquire[i] = (VkImageMemoryBarrier){.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .oldLayout = VK_IMAGE_LAYOUT_GENERAL, .newLayout = layout, .dstAccessMask = access,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_FOREIGN_EXT, .dstQueueFamilyIndex = c->family,
        .image = i ? dst.image : src.image,
        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    release[i] = acquire[i]; release[i].oldLayout = layout; release[i].newLayout = VK_IMAGE_LAYOUT_GENERAL;
    release[i].srcAccessMask = access; release[i].dstAccessMask = 0;
    release[i].srcQueueFamilyIndex = c->family; release[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_FOREIGN_EXT;
  }
  vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
      0, 0, NULL, 0, NULL, 2, acquire);
  VkImageBlit blit = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
      .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
      .srcOffsets = {{0, 0, 0}, {(int32_t)source->width, (int32_t)source->height, 1}},
      .dstOffsets = {{0, 0, 0}, {(int32_t)destination->width, (int32_t)destination->height, 1}}};
  vkCmdBlitImage(command, src.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
      dst.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
  vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
      0, 0, NULL, 0, NULL, 2, release);
  result = vkEndCommandBuffer(command);
  if (result != VK_SUCCESS) { fail(error, error_size, "end copy commands", result); goto done; }
  VkFenceCreateInfo fence_info = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  result = vkCreateFence(c->device, &fence_info, NULL, &fence);
  if (result != VK_SUCCESS) { fail(error, error_size, "create copy fence", result); goto done; }
  VkExportSemaphoreCreateInfo export = {.sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO,
      .handleTypes = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT};
  VkSemaphoreCreateInfo semaphore_info = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &export};
  result = vkCreateSemaphore(c->device, &semaphore_info, NULL, &semaphore);
  if (result != VK_SUCCESS) { fail(error, error_size, "create exportable blit semaphore", result); goto done; }
  VkSubmitInfo submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &command,
      .signalSemaphoreCount = 1, .pSignalSemaphores = &semaphore};
  result = vkQueueSubmit(c->queue, 1, &submit, fence);
  if (result != VK_SUCCESS) { fail(error, error_size, "submit GPU blit", result); goto done; }
  submitted = true;
  /* Publish the outstanding GPU read/write to the DMA-BUF reservation objects
   * so producers reusing scanout memory and foreign consumers can wait for it.
   * Keeping an exported FD alone does not pin the framebuffer's contents. */
  VkSemaphoreGetFdInfoKHR get = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR,
      .semaphore = semaphore, .handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT};
  int sync_fd = -1;
  result = c->semaphore_fd(c->device, &get, &sync_fd);
  if (result != VK_SUCCESS) { fail(error, error_size, "export GPU completion sync FD", result); goto done; }
  if (sync_fd >= 0) {
    struct dma_buf_import_sync_file source_sync = {.flags = DMA_BUF_SYNC_READ, .fd = sync_fd};
    struct dma_buf_import_sync_file destination_sync = {.flags = DMA_BUF_SYNC_WRITE, .fd = sync_fd};
    int imported = ioctl(source_fds[0], DMA_BUF_IOCTL_IMPORT_SYNC_FILE, &source_sync);
    if (imported == 0) imported = ioctl(destination_fds[0], DMA_BUF_IOCTL_IMPORT_SYNC_FILE, &destination_sync);
    int saved_errno = errno;
    close(sync_fd);
    if (imported != 0) { fail(error, error_size, "attach GPU fence to DMA-BUF", saved_errno); goto done; }
  }
  result = vkWaitForFences(c->device, 1, &fence, VK_TRUE, UINT64_MAX);
  if (result != VK_SUCCESS) { fail(error, error_size, "wait GPU blit", result); goto done; }
  rc = 0;
done:
  if (submitted && rc != 0) vkDeviceWaitIdle(c->device);
  if (semaphore) vkDestroySemaphore(c->device, semaphore, NULL);
  if (fence) vkDestroyFence(c->device, fence, NULL);
  if (command) vkFreeCommandBuffers(c->device, c->pool, 1, &command);
  release_image(c, &src); release_image(c, &dst);
  return rc;
}

void tms_kms_vulkan_copy_destroy(struct tms_kms_vulkan_copy *c) {
  if (!c) return;
  if (c->device) {
    if (c->pool) vkDestroyCommandPool(c->device, c->pool, NULL);
    vkDestroyDevice(c->device, NULL);
  }
  if (c->instance) vkDestroyInstance(c->instance, NULL);
  free(c);
}
