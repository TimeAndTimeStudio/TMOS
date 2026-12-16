/* test-vulkan.c — Vulkan instance/device bootstrap against a mock ICD. */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "td-vulkan.h"

int main(void) {
  const char *aux = getenv("TD_TEST_AUX_DIR");
  CHECK(aux != NULL);
  char mock[PATH_MAX];
  snprintf(mock, sizeof(mock), "%s/vk_mock2.so", aux ? aux : "");

  /* bad path is rejected */
  td_vk_icd vk;
  CHECK(td_vk_load("/no/such/icd.so", &vk) != 0);

  /* the mock CDB resolves vkCreateInstance */
  CHECK_EQ_INT(td_vk_load(mock, &vk), 0);
  CHECK(vk.get_proc != NULL);
  CHECK(vk.create_instance != NULL);

  td_vk_instance inst = NULL;
  CHECK_EQ_INT(td_vk_create_instance(&vk, "td-test", &inst), 0);
  CHECK(inst != NULL);

  /* enumerate: report 2 total, return 2 handles */
  td_vk_physdev devs[4];
  uint32_t count = 0;
  CHECK_EQ_INT(td_vk_enumerate_physdevs(&vk, inst, devs, 4, &count), 0);
  CHECK_EQ_INT(count, 2);
  CHECK(devs[0] != NULL && devs[1] != NULL);

  /* cap smaller than total still reports the true count */
  td_vk_physdev one[1];
  uint32_t count2 = 0;
  CHECK_EQ_INT(td_vk_enumerate_physdevs(&vk, inst, one, 1, &count2), 0);
  CHECK_EQ_INT(count2, 2);
  CHECK(one[0] != NULL);

  /* --- queue family + memory type + device creation --- */
  td_vk_queue_family fams[TD_VK_MAX_QUEUE_FAMILIES];
  uint32_t fam_count = 0;
  CHECK_EQ_INT(td_vk_get_queue_family_props(&vk, devs[0], fams,
                                            TD_VK_MAX_QUEUE_FAMILIES,
                                            &fam_count),
               0);
  CHECK_EQ_INT(fam_count, 2);
  CHECK_EQ_INT(td_vk_pick_graphics_family(fams, fam_count), 0);
  CHECK_EQ_INT(fams[1].flags & TD_VK_QUEUE_GRAPHICS_BIT, 0);

  /* pick_graphics_family skips compute-only and empty families */
  {
    td_vk_queue_family only_compute[2];
    memset(only_compute, 0, sizeof(only_compute));
    only_compute[0].flags = 0x2u;
    only_compute[0].queue_count = 1;
    CHECK_EQ_INT(td_vk_pick_graphics_family(only_compute, 2), -1);
    /* graphics bit but zero queues is not usable */
    only_compute[1].flags = TD_VK_QUEUE_GRAPHICS_BIT;
    only_compute[1].queue_count = 0;
    CHECK_EQ_INT(td_vk_pick_graphics_family(only_compute, 2), -1);
    /* NULL is safe */
    CHECK_EQ_INT(td_vk_pick_graphics_family(NULL, 3), -1);
  }

  td_vk_phys_memory mem;
  CHECK_EQ_INT(td_vk_get_phys_memory(&vk, devs[0], &mem), 0);
  CHECK_EQ_INT(mem.memory_type_count, 2);
  /* type 1 is device-local; both bits allowed -> prefer device-local */
  CHECK_EQ_INT(td_vk_pick_memory_type(&mem, 0x3u, 0), 1);
  /* only host-visible allowed -> type 0 */
  CHECK_EQ_INT(td_vk_pick_memory_type(&mem, 0x1u, 0), 0);
  /* require device-local with only host-visible bit set -> no match */
  CHECK_EQ_INT(td_vk_pick_memory_type(&mem, 0x1u,
                                      TD_VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
               -1);
  CHECK_EQ_INT(td_vk_pick_memory_type(NULL, 0x3u, 0), -1);

  td_vk_device device = NULL;
  td_vk_queue queue = NULL;
  uint32_t family = 999;
  CHECK_EQ_INT(td_vk_create_device(&vk, inst, devs[0], NULL, 0, &device,
                                   &queue, &family),
               0);
  CHECK(device != NULL);
  CHECK(queue != NULL);
  CHECK_EQ_INT(family, 0); /* graphics family from the mock */
  td_vk_destroy_device(&vk, device);

  td_vk_destroy_instance(&vk, inst);
  CHECK(vk.instance == NULL);
  td_vk_unload(&vk);
  CHECK(vk.get_proc == NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-vulkan: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-vulkan: ok\n");
  return 0;
}