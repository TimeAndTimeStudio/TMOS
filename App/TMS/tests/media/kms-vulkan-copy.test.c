#define _GNU_SOURCE
/* Exercise the real import code with explicit Vulkan API replies. No GPU or
 * fake pixel-success claim: these checks cover layout and FD ownership only. */
#include "../../src/media/kms-vulkan-copy.c"
#include <assert.h>
#include <sys/mman.h>
#include <sys/eventfd.h>
#include <stdarg.h>

static uint32_t modifier_planes = 1;
static VkFormatFeatureFlags modifier_features = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
static VkResult allocation_result = VK_SUCCESS;
static unsigned created, destroyed, freed;
static int duplicated_fd = -1;
static uint64_t test_modifier = 0x0200000018767b03ULL;
static VkSubresourceLayout observed_layouts[4];
static uint32_t observed_planes;
static VkImageUsageFlags observed_usage;
static unsigned barriers, blits, submits, waits, sync_files;
static unsigned imported_fences;
static unsigned idle_waits;
static bool import_fence_error;
static VkResult submit_result = VK_SUCCESS;

VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFormatProperties2(
    VkPhysicalDevice physical, VkFormat format, VkFormatProperties2 *properties) {
  (void)physical;
  assert(format == VK_FORMAT_A2R10G10B10_UNORM_PACK32 || format == VK_FORMAT_R8G8B8A8_UNORM);
  VkDrmFormatModifierPropertiesListEXT *list = properties->pNext;
  if (list->pDrmFormatModifierProperties) {
    assert(list->drmFormatModifierCount >= 1);
    list->pDrmFormatModifierProperties[0] = (VkDrmFormatModifierPropertiesEXT){
        .drmFormatModifier = format == VK_FORMAT_R8G8B8A8_UNORM ? DRM_FORMAT_MOD_LINEAR : test_modifier,
        .drmFormatModifierPlaneCount = modifier_planes,
        .drmFormatModifierTilingFeatures = modifier_features};
  }
  list->drmFormatModifierCount = 1;
}

VKAPI_ATTR VkResult VKAPI_CALL vkGetPhysicalDeviceImageFormatProperties2(
    VkPhysicalDevice physical, const VkPhysicalDeviceImageFormatInfo2 *query,
    VkImageFormatProperties2 *properties) {
  (void)physical;
  assert(query->format == VK_FORMAT_A2R10G10B10_UNORM_PACK32 || query->format == VK_FORMAT_R8G8B8A8_UNORM);
  assert(query->tiling == VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT);
  const VkPhysicalDeviceExternalImageFormatInfo *external = query->pNext;
  assert(external->handleType == VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT);
  const VkPhysicalDeviceImageDrmFormatModifierInfoEXT *modifier = external->pNext;
  assert(modifier->drmFormatModifier == (query->format == VK_FORMAT_R8G8B8A8_UNORM ? DRM_FORMAT_MOD_LINEAR : test_modifier));
  VkExternalImageFormatProperties *result = properties->pNext;
  result->externalMemoryProperties.externalMemoryFeatures = VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT;
  return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkCreateImage(VkDevice device, const VkImageCreateInfo *image,
    const VkAllocationCallbacks *allocator, VkImage *out) {
  (void)device; (void)allocator;
  const VkExternalMemoryImageCreateInfo *memory = image->pNext;
  const VkImageDrmFormatModifierExplicitCreateInfoEXT *layout = memory->pNext;
  assert(layout->sType == VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT);
  assert(layout->drmFormatModifier == (image->format == VK_FORMAT_R8G8B8A8_UNORM ? DRM_FORMAT_MOD_LINEAR : test_modifier));
  observed_planes = layout->drmFormatModifierPlaneCount;
  assert(observed_planes <= 4);
  memcpy(observed_layouts, layout->pPlaneLayouts, observed_planes * sizeof(observed_layouts[0]));
  observed_usage = image->usage;
  *out = (VkImage)(uintptr_t)++created;
  return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL vkGetImageMemoryRequirements(VkDevice device, VkImage image,
    VkMemoryRequirements *requirements) {
  (void)device; (void)image;
  *requirements = (VkMemoryRequirements){.size = 65536, .alignment = 4096, .memoryTypeBits = 0x6};
}

static VkResult mock_fd_properties(VkDevice device, VkExternalMemoryHandleTypeFlagBits type,
    int fd, VkMemoryFdPropertiesKHR *properties) {
  (void)device;
  assert(type == VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT && fcntl(fd, F_GETFD) >= 0);
  properties->memoryTypeBits = 0x4;
  return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkAllocateMemory(VkDevice device, const VkMemoryAllocateInfo *allocation,
    const VkAllocationCallbacks *allocator, VkDeviceMemory *out) {
  (void)device; (void)allocator;
  assert(allocation->allocationSize == 65536 && allocation->memoryTypeIndex == 2);
  const VkMemoryDedicatedAllocateInfo *dedicated = allocation->pNext;
  const VkImportMemoryFdInfoKHR *import = dedicated->pNext;
  assert(dedicated->image && import->handleType == VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT);
  duplicated_fd = import->fd;
  assert(fcntl(duplicated_fd, F_GETFD) & FD_CLOEXEC);
  if (allocation_result != VK_SUCCESS) return allocation_result;
  close(duplicated_fd); /* A successful Vulkan import takes ownership. */
  *out = (VkDeviceMemory)(uintptr_t)1;
  return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL vkBindImageMemory(VkDevice device, VkImage image,
    VkDeviceMemory memory, VkDeviceSize offset) {
  (void)device;
  assert(image && memory && offset == 0);
  return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL vkDestroyImage(VkDevice device, VkImage image,
    const VkAllocationCallbacks *allocator) {
  (void)device; (void)allocator; assert(image); destroyed++;
}
VKAPI_ATTR void VKAPI_CALL vkFreeMemory(VkDevice device, VkDeviceMemory memory,
    const VkAllocationCallbacks *allocator) {
  (void)device; (void)allocator; assert(memory); freed++;
}

int ioctl(int fd, unsigned long request, ...) {
  assert(fd >= 0);
  va_list args; va_start(args, request);
  void *data = va_arg(args, void *);
  va_end(args);
  if (request == DMA_BUF_IOCTL_IMPORT_SYNC_FILE) {
    struct dma_buf_import_sync_file *sync = data;
    assert(sync->flags == (imported_fences % 2 ? DMA_BUF_SYNC_WRITE : DMA_BUF_SYNC_READ));
    assert(fcntl(sync->fd, F_GETFD) >= 0);
    if (import_fence_error) { errno = EIO; return -1; }
    imported_fences++;
    return 0;
  }
  assert(request == DMA_BUF_IOCTL_EXPORT_SYNC_FILE);
  struct dma_buf_export_sync_file *sync = data;
  assert(sync->flags == (sync_files % 2 ? DMA_BUF_SYNC_WRITE : DMA_BUF_SYNC_READ));
  sync_files++;
  sync->fd = eventfd(1, EFD_CLOEXEC);
  assert(sync->fd >= 0);
  return 0;
}
VKAPI_ATTR VkResult VKAPI_CALL vkAllocateCommandBuffers(VkDevice device,
    const VkCommandBufferAllocateInfo *info, VkCommandBuffer *out) {
  (void)device; assert(info->commandBufferCount == 1);
  *out = (VkCommandBuffer)(uintptr_t)1; return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL vkBeginCommandBuffer(VkCommandBuffer command,
    const VkCommandBufferBeginInfo *begin) {
  assert(command && begin->flags == VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT); return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL vkCmdPipelineBarrier(VkCommandBuffer command,
    VkPipelineStageFlags src_stage, VkPipelineStageFlags dst_stage,
    VkDependencyFlags dependencies, uint32_t memory_count, const VkMemoryBarrier *memory,
    uint32_t buffer_count, const VkBufferMemoryBarrier *buffers,
    uint32_t image_count, const VkImageMemoryBarrier *images) {
  (void)dependencies; (void)memory; (void)buffers;
  assert(command && !memory_count && !buffer_count && image_count == 2);
  bool acquire = barriers++ % 2 == 0;
  assert(src_stage == (acquire ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_TRANSFER_BIT));
  assert(dst_stage == (acquire ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT));
  for (unsigned i = 0; i < 2; i++) {
    VkImageLayout transfer = i ? VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    assert(images[i].oldLayout == (acquire ? VK_IMAGE_LAYOUT_GENERAL : transfer));
    assert(images[i].newLayout == (acquire ? transfer : VK_IMAGE_LAYOUT_GENERAL));
    assert(images[i].srcQueueFamilyIndex == (acquire ? VK_QUEUE_FAMILY_FOREIGN_EXT : 7));
    assert(images[i].dstQueueFamilyIndex == (acquire ? 7 : VK_QUEUE_FAMILY_FOREIGN_EXT));
  }
}
VKAPI_ATTR void VKAPI_CALL vkCmdBlitImage(VkCommandBuffer command,
    VkImage source, VkImageLayout source_layout, VkImage destination,
    VkImageLayout destination_layout, uint32_t count, const VkImageBlit *regions, VkFilter filter) {
  assert(command && source && destination && source != destination);
  assert(source_layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL && destination_layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  assert(count == 1 && filter == VK_FILTER_NEAREST);
  assert(regions->srcOffsets[1].x == 64 && regions->dstOffsets[1].y == 64);
  blits++;
}
VKAPI_ATTR VkResult VKAPI_CALL vkEndCommandBuffer(VkCommandBuffer command) {
  assert(command); return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL vkCreateFence(VkDevice device, const VkFenceCreateInfo *info,
    const VkAllocationCallbacks *allocator, VkFence *out) {
  (void)device; (void)info; (void)allocator; *out = (VkFence)(uintptr_t)1; return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL vkQueueSubmit(VkQueue queue, uint32_t count,
    const VkSubmitInfo *submit, VkFence fence) {
  (void)queue; assert(count == 1 && submit->commandBufferCount == 1 && fence);
  assert(submit->signalSemaphoreCount == 1 && *submit->pSignalSemaphores);
  submits++; return submit_result;
}
VKAPI_ATTR VkResult VKAPI_CALL vkWaitForFences(VkDevice device, uint32_t count,
    const VkFence *fence, VkBool32 all, uint64_t timeout) {
  (void)device; assert(count == 1 && *fence && all && timeout == UINT64_MAX);
  waits++; return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL vkDeviceWaitIdle(VkDevice device) {
  (void)device; idle_waits++; return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL vkDestroyFence(VkDevice device, VkFence fence, const VkAllocationCallbacks *allocator) {
  (void)device; (void)allocator; assert(fence);
}
VKAPI_ATTR VkResult VKAPI_CALL vkCreateSemaphore(VkDevice device, const VkSemaphoreCreateInfo *info,
    const VkAllocationCallbacks *allocator, VkSemaphore *out) {
  (void)device; (void)allocator;
  const VkExportSemaphoreCreateInfo *export = info->pNext;
  assert(export->handleTypes == VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT);
  *out = (VkSemaphore)(uintptr_t)1; return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL vkDestroySemaphore(VkDevice device, VkSemaphore semaphore,
    const VkAllocationCallbacks *allocator) {
  (void)device; (void)allocator; assert(semaphore);
}
static VkResult mock_semaphore_fd(VkDevice device, const VkSemaphoreGetFdInfoKHR *info, int *fd) {
  (void)device; assert(info->semaphore && info->handleType == VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT);
  *fd = eventfd(1, EFD_CLOEXEC); assert(*fd >= 0); return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL vkFreeCommandBuffers(VkDevice device, VkCommandPool pool,
    uint32_t count, const VkCommandBuffer *command) {
  (void)device; (void)pool; assert(count == 1 && *command);
}

int main(void) {
  int fd = memfd_create("TMS layout fixture", MFD_CLOEXEC);
  assert(fd >= 0 && ftruncate(fd, 65536) == 0);
  int fds[4] = {fd, fd, fd, fd};
  struct tms_kms_plane plane = {.format = DRM_FORMAT_XRGB2101010,
      .width = 64, .height = 64, .fd_count = 1, .pitches = {512}, .offsets = {4096},
      .modifier_hi = (uint32_t)(test_modifier >> 32), .modifier_lo = (uint32_t)test_modifier};
  struct tms_kms_vulkan_copy copy = {.fd_properties = mock_fd_properties, .semaphore_fd = mock_semaphore_fd};
  struct imported_image image = {0};
  char error[256] = {0};
  assert(import_image(&copy, &plane, fds, false, &image, error, sizeof(error)) == 0);
  assert(observed_planes == 1 && observed_layouts[0].offset == 4096 && observed_layouts[0].rowPitch == 512);
  assert(observed_usage == VK_IMAGE_USAGE_TRANSFER_SRC_BIT && fcntl(fd, F_GETFD) >= 0);
  release_image(&copy, &image);
  assert(destroyed == 1 && freed == 1 && !image.image && !image.memory);

  /* Never infer a DCC auxiliary layout from dimensions or the modifier. */
  modifier_planes = 3;
  unsigned before = created;
  assert(import_image(&copy, &plane, fds, false, &image, error, sizeof(error)) < 0 && created == before);
  plane.fd_count = 3;
  plane.offsets[1] = 32768; plane.offsets[2] = 49152;
  plane.pitches[1] = 128; plane.pitches[2] = 64;
  assert(import_image(&copy, &plane, fds, true, &image, error, sizeof(error)) == 0);
  assert(observed_planes == 3 && observed_layouts[2].offset == 49152 && observed_layouts[2].rowPitch == 64);
  assert(observed_usage == VK_IMAGE_USAGE_TRANSFER_DST_BIT);
  release_image(&copy, &image);

  modifier_planes = 1; plane.fd_count = 1; modifier_features = VK_FORMAT_FEATURE_BLIT_DST_BIT;
  before = created;
  assert(import_image(&copy, &plane, fds, false, &image, error, sizeof(error)) < 0 && created == before);
  modifier_features |= VK_FORMAT_FEATURE_BLIT_SRC_BIT;
  assert(tms_kms_vulkan_copy_rgb(&copy, &plane, fds, &plane, fds, error, sizeof(error)) < 0);
  assert(strstr(error, "distinct DMA-BUF objects") && created == before);
  allocation_result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
  assert(import_image(&copy, &plane, fds, false, &image, error, sizeof(error)) < 0);
  assert(fcntl(duplicated_fd, F_GETFD) == -1 && errno == EBADF);
  assert(fcntl(fd, F_GETFD) >= 0);
  release_image(&copy, &image);

  /* Separate objects cannot be bound as one non-disjoint RGB image. */
  int other = memfd_create("other object", MFD_CLOEXEC);
  assert(other >= 0 && ftruncate(other, 65536) == 0);
  plane.fd_count = 2; fds[1] = other;
  before = created;
  assert(import_image(&copy, &plane, fds, false, &image, error, sizeof(error)) < 0 && created == before);
  plane.fd_count = 1; plane.format = DRM_FORMAT_NV12;
  assert(import_image(&copy, &plane, fds, false, &image, error, sizeof(error)) < 0 && created == before);
  assert(tms_kms_vulkan_copy_rgb(NULL, &plane, fds, &plane, fds, error, sizeof(error)) < 0);
  /* Execute the real acquire/blit/release/submit path with mocked GPU calls. */
  plane.format = DRM_FORMAT_XRGB2101010;
  allocation_result = VK_SUCCESS; copy.family = 7;
  struct tms_kms_plane target = plane;
  target.format = DRM_FORMAT_ABGR8888; target.modifier_hi = target.modifier_lo = 0;
  target.offsets[0] = 0; target.pitches[0] = 256;
  unsigned old_destroyed = destroyed, old_freed = freed;
  assert(tms_kms_vulkan_copy_rgb(&copy, &plane, fds, &target, &other, error, sizeof(error)) == 0);
  assert(barriers == 2 && blits == 1 && submits == 1 && waits == 1 && sync_files == 2);
  assert(imported_fences == 2);
  assert(destroyed == old_destroyed + 2 && freed == old_freed + 2);
  assert(fcntl(fd, F_GETFD) >= 0 && fcntl(other, F_GETFD) >= 0);
  submit_result = VK_ERROR_DEVICE_LOST;
  assert(tms_kms_vulkan_copy_rgb(&copy, &plane, fds, &target, &other, error, sizeof(error)) < 0);
  assert(submits == 2 && waits == 1 && destroyed == old_destroyed + 4 && freed == old_freed + 4);
  submit_result = VK_SUCCESS; import_fence_error = true;
  assert(tms_kms_vulkan_copy_rgb(&copy, &plane, fds, &target, &other, error, sizeof(error)) < 0);
  assert(strstr(error, "attach GPU fence") && idle_waits == 1);
  assert(destroyed == old_destroyed + 6 && freed == old_freed + 6);
  close(other); close(fd);
  puts("Vulkan DMA-BUF layout, FD ownership, fences and blit command fixtures passed (no hardware pixels tested)");
  return 0;
}
