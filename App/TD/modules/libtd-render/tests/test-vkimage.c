/* test-vkimage.c — Vulkan scanout image + dmabuf export via a mock ICD. */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "td-kms.h"
#include "td-vkimage.h"
#include "td-vulkan.h"

int main(void) {
  /* --- pure format mapping --- */
  CHECK(td_vk_format_to_drm_fourcc(TD_VK_FORMAT_B8G8R8A8_UNORM) ==
        TD_KMS_FORMAT_ARGB8888);
  CHECK(td_vk_format_to_drm_fourcc(TD_VK_FORMAT_R8G8B8A8_UNORM) ==
        TD_KMS_FORMAT_ABGR8888);
  CHECK_EQ_INT(td_vk_format_to_drm_fourcc(999u), 0);

  /* --- extension list is non-empty and NULL-terminated --- */
  {
    const char *const *exts = td_vk_scanout_device_extensions();
    CHECK(exts != NULL && exts[0] != NULL);
    int n = 0;
    while (exts[n] != NULL) {
      n++;
    }
    CHECK(n >= 3);
  }

  const char *aux = getenv("TD_TEST_AUX_DIR");
  CHECK(aux != NULL);
  char mock[PATH_MAX];
  snprintf(mock, sizeof(mock), "%s/vk_mock2.so", aux ? aux : "");

  td_vk_icd vk;
  CHECK_EQ_INT(td_vk_load(mock, &vk), 0);
  td_vk_instance inst = NULL;
  CHECK_EQ_INT(td_vk_create_instance(&vk, "td-vkimage", &inst), 0);

  td_vk_physdev devs[2];
  uint32_t n = 0;
  CHECK_EQ_INT(td_vk_enumerate_physdevs(&vk, inst, devs, 2, &n), 0);
  CHECK(n >= 1);

  td_vk_device device = NULL;
  td_vk_queue queue = NULL;
  uint32_t family = 0;
  CHECK_EQ_INT(td_vk_create_device(&vk, inst, devs[0], NULL, 0, &device,
                                   &queue, &family),
               0);

  /* --- create + export a scanout image --- */
  const uint64_t mods[1] = {TD_DRM_FORMAT_MOD_LINEAR};
  td_vk_scanout_image img;
  CHECK_EQ_INT(td_vk_create_scanout_image(&vk, inst, devs[0], device, 1920,
                                          1080, TD_VK_FORMAT_B8G8R8A8_UNORM,
                                          mods, 1, &img),
               0);
  CHECK(img.image != NULL);
  CHECK(img.memory != NULL);
  CHECK(img.dmabuf_fd >= 0);
  CHECK_EQ_INT(img.width, 1920);
  CHECK_EQ_INT(img.height, 1080);
  CHECK_EQ_INT(img.drm_fourcc, TD_KMS_FORMAT_ARGB8888);
  CHECK_EQ_INT(img.stride, 7680);
  CHECK_EQ_INT(img.offset, 0);
  CHECK(img.modifier == TD_DRM_FORMAT_MOD_LINEAR);

  /* --- image feeds a scanout buffer -> KMS fb --- */
  {
    td_scanout_buffer buf;
    CHECK_EQ_INT(td_vk_scanout_to_buffer(&img, &buf), 0);
    CHECK_EQ_INT(buf.dmabuf_fd, img.dmabuf_fd);
    CHECK_EQ_INT(buf.format, TD_KMS_FORMAT_ARGB8888);
    CHECK_EQ_INT(buf.stride, 7680);

    td_kms_fb fb;
    CHECK_EQ_INT(td_scanout_buffer_to_fb(&buf, 55, &fb), 0);
    td_kms_addfb2_req req;
    CHECK_EQ_INT(td_kms_fill_addfb2(&fb, &req), 0);
    CHECK_EQ_INT(req.pixel_format, TD_KMS_FORMAT_ARGB8888);
    CHECK_EQ_INT(req.handles[0], 55);
  }

  td_vk_destroy_scanout_image(&vk, device, &img);
  CHECK(img.image == NULL);
  CHECK_EQ_INT(img.dmabuf_fd, -1);

  /* --- bad inputs --- */
  CHECK(td_vk_create_scanout_image(&vk, inst, devs[0], device, 0, 1080,
                                   TD_VK_FORMAT_B8G8R8A8_UNORM, mods, 1,
                                   &img) != 0);
  CHECK(td_vk_create_scanout_image(&vk, inst, devs[0], device, 1920, 1080,
                                   TD_VK_FORMAT_B8G8R8A8_UNORM, NULL, 0,
                                   &img) != 0);
  CHECK(td_vk_create_scanout_image(&vk, inst, devs[0], device, 1920, 1080,
                                   12345u, mods, 1, &img) != 0);
  CHECK(td_vk_create_scanout_image(NULL, inst, devs[0], device, 1920, 1080,
                                   TD_VK_FORMAT_B8G8R8A8_UNORM, mods, 1,
                                   &img) != 0);
  {
    td_scanout_buffer buf;
    CHECK(td_vk_scanout_to_buffer(NULL, &buf) != 0);
  }

  td_vk_destroy_device(&vk, device);
  td_vk_destroy_instance(&vk, inst);
  td_vk_unload(&vk);

  if (g_failures != 0) {
    fprintf(stderr, "test-vkimage: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-vkimage: ok\n");
  return 0;
}
