/* test-tmt-vt.c — VT parser/grid: text, wrapping, cursor, erase, SGR, OSC. */
#include "test.h"
#include "td-tmt-test-util.h"

int main(void) {
  char out[16384];
  int status = -1;

  char *version[] = {"td-tmt", "--version", NULL};
  CHECK_EQ_INT(tmt_run(version, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "td-tmt 0.1.0") != NULL);

  /* LF keeps the column; CR returns to column 0. */
  char *text[] = {"td-tmt", "--vt", "10", "4", "hi\nthere\r\nX", NULL};
  CHECK_EQ_INT(tmt_run(text, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "row0=hi\n") != NULL);
  CHECK(strstr(out, "row1=  there\n") != NULL);
  CHECK(strstr(out, "row2=X\n") != NULL);
  CHECK(strstr(out, "cursor=2,1\n") != NULL);
  CHECK(strstr(out, "cursor-visible=1\n") != NULL);

  /* Deferred autowrap at the last column. */
  char *wrap[] = {"td-tmt", "--vt", "5", "2", "abcdefg", NULL};
  CHECK_EQ_INT(tmt_run(wrap, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "row0=abcde\n") != NULL);
  CHECK(strstr(out, "row1=fg\n") != NULL);
  CHECK(strstr(out, "cursor=1,2\n") != NULL);

  /* Backspace overwrites the previous cell. */
  char *bs[] = {"td-tmt", "--vt", "5", "1", "ab\bX", NULL};
  CHECK_EQ_INT(tmt_run(bs, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "row0=aX\n") != NULL);

  /* Cursor addressing + erase-to-end-of-line. */
  char *erase[] = {"td-tmt", "--vt", "10", "3",
                   "abcdef\r\033[3C\033[K", NULL};
  CHECK_EQ_INT(tmt_run(erase, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "row0=abc\n") != NULL);

  char *ed[] = {"td-tmt", "--vt", "10", "3", "abc\033[2J", NULL};
  CHECK_EQ_INT(tmt_run(ed, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "row0=\n") != NULL);
  CHECK(strstr(out, "row1=\n") != NULL);

  /* Cursor position (1-based) and relative move. */
  char *cup[] = {"td-tmt", "--vt", "10", "3", "\033[2;5Hxy", NULL};
  CHECK_EQ_INT(tmt_run(cup, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "row1=    xy\n") != NULL);
  CHECK(strstr(out, "cursor=1,6\n") != NULL);

  char *up[] = {"td-tmt", "--vt", "10", "3", "\033[3;3H\033[2A\033[3DZ", NULL};
  CHECK_EQ_INT(tmt_run(up, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "row0=Z\n") != NULL);

  /* SGR: bold + red on blue, then reset. */
  char *sgr[] = {"td-tmt", "--vt-attr", "10", "2", "0", "0",
                 "\033[1;31;44mX", NULL};
  CHECK_EQ_INT(tmt_run(sgr, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "attr cp=U+0058 fg=1 bg=4 bold=1 underline=0 inverse=0 "
                    "width=1\n") != NULL);

  char *reset[] = {"td-tmt", "--vt-attr", "10", "2", "0", "1",
                   "\033[31mA\033[0mB", NULL};
  CHECK_EQ_INT(tmt_run(reset, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "attr cp=U+0042 fg=256 bg=257 bold=0 underline=0 "
                    "inverse=0 width=1\n") != NULL);

  /* OSC title (BEL terminated) and hyperlink (ST terminated). */
  char *title[] = {"td-tmt", "--vt", "10", "2", "\033]0;Hello\007x", NULL};
  CHECK_EQ_INT(tmt_run(title, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "title=Hello\n") != NULL);
  CHECK(strstr(out, "row0=x\n") != NULL);

  char *link[] = {"td-tmt", "--vt", "20", "2",
                  "\033]8;;https://example.com\033\\L", NULL};
  CHECK_EQ_INT(tmt_run(link, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "link=https://example.com\n") != NULL);
  CHECK(strstr(out, "row0=L\n") != NULL);

  char *ftp[] = {"td-tmt", "--vt", "20", "2",
                 "\033]8;;ftp://example.com\033\\L", NULL};
  CHECK_EQ_INT(tmt_run(ftp, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "link=\n") != NULL);

  /* Alternate screen: enter, write, leave restores the main screen. */
  char *alt[] = {"td-tmt", "--vt", "10", "2",
                 "main\033[?1049hALT\033[?1049l", NULL};
  CHECK_EQ_INT(tmt_run(alt, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "alt=0\n") != NULL);
  CHECK(strstr(out, "row0=main\n") != NULL);

  char *alt_on[] = {"td-tmt", "--vt", "10", "2", "m\033[?1049hALT", NULL};
  CHECK_EQ_INT(tmt_run(alt_on, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "alt=1\n") != NULL);
  CHECK(strstr(out, "row0=ALT\n") != NULL);

  /* DEC modes: cursor visibility, mouse tracking, bracketed paste. */
  char *modes[] = {"td-tmt", "--vt", "10", "2",
                   "\033[?25l\033[?1002h\033[?1006h\033[?2004h", NULL};
  CHECK_EQ_INT(tmt_run(modes, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "cursor-visible=0\n") != NULL);
  CHECK(strstr(out, "mouse=1002\n") != NULL);
  CHECK(strstr(out, "sgr-mouse=1\n") != NULL);
  CHECK(strstr(out, "paste=1\n") != NULL);

  char *modes_off[] = {"td-tmt", "--vt", "10", "2",
                       "\033[?1003h\033[?1003l\033[?25h", NULL};
  CHECK_EQ_INT(tmt_run(modes_off, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "mouse=0\n") != NULL);
  CHECK(strstr(out, "cursor-visible=1\n") != NULL);

  /* Wide character occupies two cells; the continuation has width 0. */
  char *wide[] = {"td-tmt", "--vt", "10", "2", "あb", NULL};
  CHECK_EQ_INT(tmt_run(wide, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "row0=あb\n") != NULL);
  CHECK(strstr(out, "cursor=0,3\n") != NULL);

  char *wide_cont[] = {"td-tmt", "--vt-attr", "10", "2", "0", "1", "あ", NULL};
  CHECK_EQ_INT(tmt_run(wide_cont, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "attr cp=U+0000 fg=256 bg=257 bold=0 underline=0 "
                    "inverse=0 width=0\n") != NULL);

  /* Thai text decodes as one column per character. */
  char *thai[] = {"td-tmt", "--vt", "10", "2", "กข", NULL};
  CHECK_EQ_INT(tmt_run(thai, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "row0=กข\n") != NULL);
  CHECK(strstr(out, "cursor=0,2\n") != NULL);

  /* Invalid grid sizes are rejected. */
  char *bad[] = {"td-tmt", "--vt", "0", "2", "x", NULL};
  CHECK_EQ_INT(tmt_run(bad, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmt-vt: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmt-vt: ok\n");
  return 0;
}