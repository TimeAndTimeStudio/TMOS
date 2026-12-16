/* vk_mock.c — a fake Vulkan ICD exporting only the loader entry point.
 * Built into <tmp>/aux/vk_mock.so for libtd-render's ICD discovery test.
 */
typedef void (*PFN_mock)(void);

PFN_mock vk_icdGetInstanceProcAddr(void *instance, const char *name) {
  (void)instance;
  (void)name;
  return (PFN_mock)0;
}
