/* test-icd.c — Vulkan ICD discovery via dlopen (mock ICD from tests/aux). */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "td-icd.h"
#include "td-render.h"

int main(void) {
  const char *aux = getenv("TD_TEST_AUX_DIR");
  CHECK(aux != NULL);

  char mock[PATH_MAX];
  snprintf(mock, sizeof(mock), "%s/vk_mock.so", aux ? aux : "");

  td_icd icd;
  memset(&icd, 0, sizeof(icd));

  /* bad paths are rejected, not crashed */
  CHECK(td_icd_open("/no/such/icd.so", &icd) != 0);
  CHECK(td_icd_open(NULL, &icd) != 0);

  /* the mock ICD exports vk_icdGetInstanceProcAddr -> opens cleanly */
  CHECK_EQ_INT(td_icd_open(mock, &icd), 0);
  CHECK(icd.dl != NULL);
  CHECK(icd.get_proc != NULL);
  CHECK(strcmp(icd.path, mock) == 0);
  td_icd_close(&icd);
  CHECK(icd.dl == NULL);

  /* candidate list: skip the bad one, land on the mock */
  const char *cands[] = {"/no/such/icd.so", mock};
  CHECK_EQ_INT(td_icd_open_first(cands, 2, &icd), 0);
  CHECK(icd.get_proc != NULL);
  td_icd_close(&icd);

  /* all-bad candidate list fails */
  const char *bad[] = {"/no/a.so", "/no/b.so"};
  CHECK(td_icd_open_first(bad, 2, &icd) != 0);

  /* the shipped candidate table is non-empty and NULL-terminated */
  const char *const *shipped = td_render_icd_candidates();
  CHECK(shipped != NULL && shipped[0] != NULL && shipped[1] != NULL &&
        shipped[2] != NULL && shipped[3] == NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-icd: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-icd: ok\n");
  return 0;
}
