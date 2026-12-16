/* td-render-probe.c — KMS/Vulkan bring-up probe (M1).
 *
 *   td-render-probe --icd          list ICD candidates and whether they load
 *   td-render-probe --list         enumerate /dev/dri/card* and print outputs
 *   td-render-probe --vk          create instance/device per ICD
 *   td-render-probe --scanout     create+export a dmabuf scanout image per ICD
 *   td-render-probe                do icd + vk + list
 *
 * This is a hardware diagnostic: with no /dev/dri it still exits 0 and reports
 * that no card is present (never claims a display was driven).
 */
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "td-drm.h"
#include "td-render.h"
#include "td-scanout.h"
#include "td-vkimage.h"
#include "td-vulkan.h"

static int cmd_icd(void) {
  const char *const *cands = td_render_icd_candidates();
  int loaded = 0;
  printf("ICD candidates:\n");
  for (size_t i = 0; cands[i] != NULL; i++) {
    td_icd icd;
    int rc = td_icd_open(cands[i], &icd);
    if (rc == 0) {
      printf("  OK    %s\n", cands[i]);
      td_icd_close(&icd);
      loaded++;
    } else {
      printf("  --    %s (not loadable)\n", cands[i]);
    }
  }
  printf("ICD loaded: %d\n", loaded);
  return 0;
}

static int cmd_vk(void) {
  const char *const *cands = td_render_icd_candidates();
  printf("Vulkan bootstrap (dlopen ICD, no loader):\n");
  for (size_t i = 0; cands[i] != NULL; i++) {
    td_vk_icd vk;
    if (td_vk_load(cands[i], &vk) != 0) {
      printf("  %-22s load failed\n", cands[i]);
      continue;
    }
    td_vk_instance inst = NULL;
    if (td_vk_create_instance(&vk, "td-render-probe", &inst) != 0) {
      printf("  %-22s instance failed\n", cands[i]);
      td_vk_unload(&vk);
      continue;
    }
    td_vk_physdev devs[8];
    uint32_t n = 0;
    int rc = td_vk_enumerate_physdevs(&vk, inst, devs, 8, &n);
    printf("  %-22s instance OK, physdevs=%u%s\n", cands[i], n,
           rc == 0 ? "" : " (enumerate error)");
    if (n > 0) {
      td_vk_device dev = NULL;
      td_vk_queue q = NULL;
      uint32_t family = 0;
      if (td_vk_create_device(&vk, inst, devs[0], NULL, 0, &dev, &q,
                              &family) == 0) {
        printf("    device OK (graphics family %u, queue %s)\n", family,
               q ? "obtained" : "unavailable");
        td_vk_destroy_device(&vk, dev);
      } else {
        printf("    device creation failed\n");
      }
    }
    td_vk_destroy_instance(&vk, inst);
    td_vk_unload(&vk);
  }
  return 0;
}

static int cmd_scanout(void) {
  const char *const *cands = td_render_icd_candidates();
  const uint64_t modifiers[1] = {TD_DRM_FORMAT_MOD_LINEAR};
  printf("Vulkan scanout image + dmabuf export (per ICD):\n");
  for (size_t i = 0; cands[i] != NULL; i++) {
    td_vk_icd vk;
    if (td_vk_load(cands[i], &vk) != 0) {
      printf("  %-22s load failed\n", cands[i]);
      continue;
    }
    td_vk_instance inst = NULL;
    if (td_vk_create_instance(&vk, "td-render-probe", &inst) != 0) {
      td_vk_unload(&vk);
      continue;
    }
    td_vk_physdev phys = NULL;
    uint32_t n = 0;
    if (td_vk_enumerate_physdevs(&vk, inst, &phys, 1, &n) != 0 || n == 0) {
      printf("  %-22s no physical device\n", cands[i]);
      td_vk_destroy_instance(&vk, inst);
      td_vk_unload(&vk);
      continue;
    }
    const char *const *exts = td_vk_scanout_device_extensions();
    td_vk_device dev = NULL;
    td_vk_queue q = NULL;
    uint32_t family = 0;
    if (td_vk_create_device(&vk, inst, phys, exts, 4, &dev, &q, &family) != 0) {
      printf("  %-22s device+extensions failed (no dmabuf export)\n", cands[i]);
      td_vk_destroy_instance(&vk, inst);
      td_vk_unload(&vk);
      continue;
    }
    td_vk_scanout_image img;
    int rc = td_vk_create_scanout_image(&vk, inst, phys, dev, 1920, 1080,
                                        TD_VK_FORMAT_B8G8R8A8_UNORM, modifiers,
                                        1, &img);
    if (rc == 0) {
      printf("  %-22s scanout image OK: fourcc=0x%08x stride=%u fd=%d\n",
             cands[i], img.drm_fourcc, img.stride, img.dmabuf_fd);
      td_vk_destroy_scanout_image(&vk, dev, &img);
    } else {
      printf("  %-22s scanout image failed (%d)\n", cands[i], rc);
    }
    td_vk_destroy_device(&vk, dev);
    td_vk_destroy_instance(&vk, inst);
    td_vk_unload(&vk);
  }
  return 0;
}

static int cmd_list(void) {
  int found = 0;
  for (int i = 0; i < 10; i++) {
    char path[64];
    snprintf(path, sizeof(path), "/dev/dri/card%d", i);
    int fd = td_drm_open_card(path);
    if (fd < 0) {
      continue;
    }
    found++;
    td_drm_resources res;
    int rc = td_drm_enumerate(fd, &res);
    if (rc != 0) {
      printf("%s: enumerate failed (%d)\n", path, rc);
      close(fd);
      continue;
    }
    printf("%s: %u connector(s), %u crtc(s)\n", path, res.count_connectors,
           res.count_crtcs);
    td_drm_output out;
    td_drm_mode mode;
    if (td_drm_choose_output(&res, &out, &mode) == 0) {
      printf("  output %s id=%u crtc=%u %ux%u@%u\n", out.name, out.connector_id,
             out.crtc_id, out.width, out.height, out.vrefresh);
    } else {
      printf("  no drivable connected output\n");
    }
    td_drm_resources_free(&res);
    close(fd);
  }
  if (found == 0) {
    printf("no /dev/dri/card* present (hardware result: none)\n");
  }
  return 0;
}

int main(int argc, char **argv) {
  int do_icd = 1, do_list = 1, do_vk = 1, do_scanout = 0;
  if (argc > 1) {
    if (strcmp(argv[1], "--icd") == 0) {
      do_list = 0;
      do_vk = 0;
    } else if (strcmp(argv[1], "--list") == 0) {
      do_icd = 0;
      do_vk = 0;
    } else if (strcmp(argv[1], "--vk") == 0) {
      do_icd = 0;
      do_list = 0;
    } else if (strcmp(argv[1], "--scanout") == 0) {
      do_icd = 0;
      do_list = 0;
      do_vk = 0;
      do_scanout = 1;
    }
  }
  if (do_icd) {
    cmd_icd();
  }
  if (do_vk) {
    cmd_vk();
  }
  if (do_scanout) {
    cmd_scanout();
  }
  if (do_list) {
    cmd_list();
  }
  return 0;
}
