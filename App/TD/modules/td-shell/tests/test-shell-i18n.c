/* test-shell-i18n.c — end-to-end: the real td-shell program drives the en/th
 * UI-string model (default language, code/parse of locales, full en+th tables,
 * out-of-range/fallback handling) (phase M4/M7: i18n hosted in a program).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"

static int run_i18n(const char *bin, char *out, size_t cap) {
  int fds[2];
  if (pipe(fds) != 0) {
    return -1;
  }
  pid_t pid = fork();
  if (pid < 0) {
    close(fds[0]);
    close(fds[1]);
    return -1;
  }
  if (pid == 0) {
    close(fds[0]);
    dup2(fds[1], STDOUT_FILENO);
    dup2(fds[1], STDERR_FILENO);
    close(fds[1]);
    execl(bin, "td-shell", "--i18n", (char *)NULL);
    _exit(127);
  }
  close(fds[1]);
  size_t used = 0;
  for (;;) {
    if (used >= cap - 1) {
      break;
    }
    ssize_t r = read(fds[0], out + used, cap - 1 - used);
    if (r <= 0) {
      break;
    }
    used += (size_t)r;
  }
  out[used] = '\0';
  close(fds[0]);
  int status = 0;
  if (waitpid(pid, &status, 0) != pid) {
    return -1;
  }
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-shell-i18n: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-i18n: SKIP (%s not built)\n", bin);
    return 0;
  }

  char out[8192];
  int st = run_i18n(bin, out, sizeof(out));
  printf("--- td-shell --i18n ---\n%s"
         "-----------------------\n",
         out);
  CHECK_EQ_INT(st, 0);

  /* Default language is English; codes round-trip; bad code is NULL. */
  CHECK(strstr(out, "i18n default=en code-en=en code-th=th "
                    "code-bad-null=1") != NULL);

  /* Locale parse matches the primary subtag, case-insensitively; bad or
   * malformed input (">2-char primary subtag", empty) is INVALID. */
  CHECK(strstr(out, "i18n parse 'en' rc=0 val=0") != NULL);
  CHECK(strstr(out, "i18n parse 'th-TH' rc=0 val=1") != NULL);
  CHECK(strstr(out, "i18n parse 'TH' rc=0 val=1") != NULL);
  CHECK(strstr(out, "i18n parse 'en_US' rc=0 val=0") != NULL);
  CHECK(strstr(out, "i18n parse 'th' rc=0 val=1") != NULL);
  CHECK(strstr(out, "i18n parse 'fr' rc=-1 val=-1") != NULL);
  CHECK(strstr(out, "i18n parse '' rc=-1 val=-1") != NULL);
  CHECK(strstr(out, "i18n parse 'e' rc=-1 val=-1") != NULL);
  CHECK(strstr(out, "i18n parse 'eng' rc=-1 val=-1") != NULL);

  /* Spot-check strings in both languages (Thai is UTF-8). */
  CHECK(strstr(out, "i18n en overview='Overview' control-center='Control "
                    "Center' power-off='Power Off'") != NULL);
  CHECK(strstr(out, "i18n th overview='ภาพรวม' power-off='ปิดเครื่อง'") != NULL);

  /* The full tables are complete in both languages. */
  CHECK(strstr(out, "i18n en-table: Overview Control Center Apps Search Wi-Fi "
                    "Bluetooth Dark Mode Do Not Disturb Airplane Volume "
                    "Brightness Power Log Out Restart Power Off Cancel "
                    "Screenshot") != NULL);
  CHECK(strstr(out, "i18n th-table: ภาพรวม ศูนย์ควบคุม แอป ค้นหา ไวไฟ บลูทูธ "
                    "โหมดมืด ห้ามรบกวน เครื่องบิน เสียง ความสว่าง พลังงาน "
                    "ออกจากระบบ รีสตาร์ท ปิดเครื่อง ยกเลิก จับภาพหน้าจอ") != NULL);
  CHECK(strstr(out, "i18n nonnull en=17 th=17 count=17") != NULL);

  /* Out-of-range id and language return NULL. */
  CHECK(strstr(out, "i18n out-of-range id-null=1 lang-null=1") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-i18n: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-i18n: ok\n");
  return 0;
}
