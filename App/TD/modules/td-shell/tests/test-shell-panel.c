/* test-shell-panel.c — td-shell --panel maps a top layer-shell panel.
 *
 * Starts a real server, execs the built td-shell --panel binary against it, and
 * checks that a TOP layer surface mapped with the requested exclusive zone.
 */
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

static uint32_t frame_sum(td_wl_server *srv) {
  uint32_t sum = 0;
  for (int y = 0; y < 320; y++) {
    for (int x = 0; x < 640; x++) {
      sum += td_wl_server_composited_pixel(srv, x, y);
    }
  }
  return sum;
}

static uint32_t sel_sum(td_wl_server *srv) {
  /* Position-sensitive hash of the selection-ordinal area. */
  uint32_t h = 2166136261u;
  for (int y = 70; y < 92; y++) {
    for (int x = 540; x < 612; x++) {
      h = (h ^ td_wl_server_composited_pixel(srv, x, y)) * 16777619u;
    }
  }
  return h;
}

static int count_color(td_wl_server *srv, uint32_t color) {
  int n = 0;
  for (int y = 0; y < 320; y++) {
    for (int x = 0; x < 640; x++) {
      if (td_wl_server_composited_pixel(srv, x, y) == color) {
        n++;
      }
    }
  }
  return n;
}

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-shell-panel: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-panel: SKIP (%s not built)\n", bin);
    return 0;
  }

  char run_dir[] = "/tmp/td-shellpanel-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);
  /* Deterministic catalog: force the seed list (no host .desktop files). */
  CHECK_EQ_INT(setenv("TD_APP_DIR", "/nonexistent/td-apps", 1), 0);
  CHECK_EQ_INT(setenv("TD_APPGRID_CONF", "/nonexistent/td-grid.conf", 1), 0);
  /* Config store: blinking caret needs the animations feature (default off). */
  char cfg_on[512];
  snprintf(cfg_on, sizeof(cfg_on), "%s/shell-on.conf", run_dir);
  FILE *cf = fopen(cfg_on, "w");
  CHECK(cf != NULL);
  if (cf != NULL) {
    fputs("animations = true\nclock.24h = true\nclock.utc-offset-min = 420\n",
          cf);
    fclose(cf);
  }
  CHECK_EQ_INT(setenv("TD_SHELL_CONFIG", cfg_on, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_output(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_layer_shell(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_set_output_geometry(srv, 640, 320, 60000), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-shellpanel"), TD_OK);
  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) {
      dup2(devnull, STDOUT_FILENO);
      close(devnull);
    }
    execl(bin, "td-shell", "--panel", "--socket", "wayland-td-shellpanel",
          "--height", "28", "--color", "0xFF112233", (char *)NULL);
    _exit(127);
  }

  /* Wallpaper maps first; wait for the panel's exclusive zone, not just any
   * layer. */
  int mapped = 0;
  int32_t top = 0, bottom = 0, left = 0, right = 0;
  for (int i = 0; i < 1500; i++) {
    CHECK(!td_wl_server_layer_exclusive(srv, &top, &bottom, &left, &right));
    if (top == 28) {
      mapped = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(mapped && "td-shell --panel did not map its exclusive panel");
  CHECK_EQ_INT(bottom, 0);
  CHECK_EQ_INT(bottom, 0);

  /* Wait for the first paint: the clock hit test uses g_clock_x, which the
   * painter sets, so clicking before the first frame would miss it. */
  int painted = 0;
  for (int i = 0; i < 500; i++) {
    CHECK(td_loop_run_once(loop, 20) >= 0);
    if (td_wl_server_composite(srv, 640, 320) == TD_OK &&
        td_wl_server_composited_pixel(srv, 1, 1) == 0x112233FFu) {
      painted = 1;
      break;
    }
  }
  CHECK(painted && "panel did not paint its background colour");

  /* Click the clock area: the calendar popover maps as an OVERLAY layer. */
  (void)td_wl_server_seat_pointer_motion(srv, 1, 600, 10);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 2, 0x110, 1), 1);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 3, 0x110, 0), 1);
  int popup = 0;
  for (int i = 0; i < 500; i++) {
    if (td_wl_server_layer_surface_count(srv) >= 2 &&
        td_wl_server_layer_visible_count(srv) >= 3) {
      popup = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(popup && "calendar popover did not map");
  CHECK_EQ_INT(td_wl_server_layer_exclusive(srv, &top, &bottom, &left, &right),
               TD_OK);
  CHECK_EQ_INT(top, 28); /* popover itself reserves nothing */

  /* Month navigation: click the popover's next arrow, the title region must
   * change; click prev and it returns. */
  int rcp = td_wl_server_composite(srv, 640, 320);
  if (rcp != TD_ERR_NOTFOUND) {
    CHECK_EQ_INT(rcp, TD_OK);
  }
  uint32_t sum_before = 0;
  for (int y = 34; y < 80; y++) {
    for (int x = 440; x < 620; x++) {
      sum_before += td_wl_server_composited_pixel(srv, x, y);
    }
  }
  (void)td_wl_server_seat_pointer_motion(srv, 10, 608, 48); /* next arrow */
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 11, 0x110, 1), 1);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 12, 0x110, 0), 1);
  for (int i = 0; i < 300; i++) {
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  if (rcp != TD_ERR_NOTFOUND) {
    CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
    uint32_t sum_after = 0;
    for (int y = 34; y < 80; y++) {
      for (int x = 440; x < 620; x++) {
        sum_after += td_wl_server_composited_pixel(srv, x, y);
      }
    }
    CHECK(sum_after != sum_before && "next month did not change the title");
    /* Prev arrow returns to the current month: today highlight is visible. */
    (void)td_wl_server_seat_pointer_motion(srv, 13, 332, 48);
    CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 14, 0x110, 1), 1);
    CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 15, 0x110, 0), 1);
    for (int i = 0; i < 300; i++) {
      CHECK(td_loop_run_once(loop, 20) >= 0);
    }
    CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
    int accent = 0;
    for (int y = 84; y < 272 && !accent; y++) {
      for (int x = 312; x < 632; x++) {
        uint32_t p = td_wl_server_composited_pixel(srv, x, y);
        if (p == 0xFF8A1EFFu || p == 0xFFFF8A1Eu) {
          accent = 1;
          break;
        }
      }
    }
    CHECK(accent && "today highlight missing");
  }

  /* The popover actually renders the month grid (white text pixels). */
  int prc = td_wl_server_composite(srv, 640, 320);
  if (prc != TD_ERR_NOTFOUND) {
    CHECK_EQ_INT(prc, TD_OK);
    int grid_text = 0;
    for (int y = 32; y < 272 && !grid_text; y++) {
      for (int x = 312; x < 632; x++) {
        if (td_wl_server_composited_pixel(srv, x, y) == 0xFFFFFFFFu) {
          grid_text = 1;
          break;
        }
      }
    }
    CHECK(grid_text && "calendar grid text missing");
  }

  /* Second click closes it again. */
  (void)td_wl_server_seat_pointer_motion(srv, 4, 600, 10);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 5, 0x110, 1), 1);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 6, 0x110, 0), 1);
  int closed = 0;
  for (int i = 0; i < 500; i++) {
    if (td_wl_server_layer_visible_count(srv) == 2) {
      closed = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(closed && "calendar popover did not unmap");

  /* Ticking clock: two alternating buffers, each handed back before reuse. */
  uint64_t commits0 = td_wl_server_commit_count(srv);
  uint64_t releases0 = td_wl_server_release_count(srv);
  for (int i = 0; i < 300; i++) {
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(td_wl_server_commit_count(srv) >= commits0 + 2);
  CHECK(td_wl_server_release_count(srv) > releases0);
  CHECK(td_wl_server_layer_mapped_count(srv) >= 1);

  /* Control Center: click the status-dot area; the overlay maps and paints
   * labels/toggles/sliders. */
  (void)td_wl_server_seat_pointer_motion(srv, 20, 10, 10);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 21, 0x110, 1), 1);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 22, 0x110, 0), 1);
  int cc_open = 0;
  for (int i = 0; i < 500; i++) {
    if (td_wl_server_layer_visible_count(srv) == 3) {
      cc_open = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(cc_open && "control center did not map");
  int ccrc = td_wl_server_composite(srv, 640, 320);
  if (ccrc != TD_ERR_NOTFOUND) {
    CHECK_EQ_INT(ccrc, TD_OK);
    int white = 0, accent = 0;
    for (int y = 34; y < 320; y++) {
      for (int x = 312; x < 632; x++) {
        uint32_t p = td_wl_server_composited_pixel(srv, x, y);
        if (p == 0xFFFFFFFFu) {
          white = 1;
        }
        if (p == 0xFF8A1EFFu) {
          accent = 1;
        }
      }
    }
    CHECK(white && "control center labels missing");
    CHECK(accent && "control center toggle/slider accent missing");
  }
  /* Toggle WIFI on: its square turns accent; clicking again turns it off. */
  (void)td_wl_server_seat_pointer_motion(srv, 30, 352, 82);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 31, 0x110, 1), 1);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 32, 0x110, 0), 1);
  for (int i = 0; i < 300; i++) {
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  if (ccrc != TD_ERR_NOTFOUND) {
    CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
    CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 329, 82), 0xFF8A1EFFu);
  }
  (void)td_wl_server_seat_pointer_motion(srv, 33, 352, 82);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 34, 0x110, 1), 1);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 35, 0x110, 0), 1);
  for (int i = 0; i < 300; i++) {
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  if (ccrc != TD_ERR_NOTFOUND) {
    CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
    CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 329, 82), 0x404048FFu);
  }

  /* Slider: click ~82% on the volume bar (50% before). */
  (void)td_wl_server_seat_pointer_motion(srv, 36, 572, 258);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 37, 0x110, 1), 1);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 38, 0x110, 0), 1);
  for (int i = 0; i < 300; i++) {
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  if (ccrc != TD_ERR_NOTFOUND) {
    CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
    CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 544, 258), 0xFF8A1EFFu);
  }

  (void)td_wl_server_seat_pointer_motion(srv, 23, 10, 10);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 24, 0x110, 1), 1);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 25, 0x110, 0), 1);
  int cc_closed = 0;
  for (int i = 0; i < 500; i++) {
    if (td_wl_server_layer_visible_count(srv) == 2) {
      cc_closed = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(cc_closed && "control center did not unmap");

  /* Overview: click the second status dot; the full-screen overlay maps and
   * paints the app grid (cards + letters + labels). */
  (void)td_wl_server_seat_pointer_motion(srv, 40, 18, 10);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 41, 0x110, 1), 1);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 42, 0x110, 0), 1);
  int ov = 0;
  for (int i = 0; i < 500; i++) {
    if (td_wl_server_layer_visible_count(srv) == 3) {
      ov = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(ov && "overview did not map");
  int orc = td_wl_server_composite(srv, 640, 320);
  if (orc != TD_ERR_NOTFOUND) {
    CHECK_EQ_INT(orc, TD_OK);
    int white = 0, accent = 0, border = 0;
    for (int y = 0; y < 320; y++) {
      for (int x = 0; x < 640; x++) {
        uint32_t p = td_wl_server_composited_pixel(srv, x, y);
        if (p == 0xFFFFFFFFu) {
          white = 1;
        } else if (p == 0xFF8A1EFFu) {
          accent = 1;
        } else if (p == 0x2A2A34FFu) {
          border = 1;
        }
      }
    }
    CHECK(white && "overview labels missing");
    CHECK(accent && "overview app letters missing");
    CHECK(border && "overview card border missing");
    /* Caret visible in the empty search field. */
    int caret_x = -1;
    for (int i = 0; i < 200 && caret_x < 0; i++) {
      CHECK(td_loop_run_once(loop, 10) >= 0);
      CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
      for (int y = 84; y < 90; y++) {
        for (int x = 42; x < 598; x++) {
          if (td_wl_server_composited_pixel(srv, x, y) == 0xFFFFFFFFu) {
            caret_x = x;
            break;
          }
        }
        if (caret_x >= 0) {
          break;
        }
      }
    }
    CHECK(caret_x >= 0 && "search caret missing");
    /* Selection: selected card's accent border starts near the left card;
     * Right moves the accent to the next card. */
    uint32_t grid_before = sel_sum(srv);
    CHECK_EQ_INT(td_wl_server_seat_key(srv, 91, 106, 1), 1); /* Right */
    CHECK_EQ_INT(td_wl_server_seat_key(srv, 92, 106, 0), 1);
    int moved = 0;
    for (int i = 0; i < 400; i++) {
      CHECK(td_loop_run_once(loop, 10) >= 0);
      CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
      if (sel_sum(srv) != grid_before) {
        moved = 1;
        break;
      }
    }
    CHECK(moved && "arrow selection did not repaint");
    uint32_t sum_right = sel_sum(srv);
    /* Down moves by one grid row (2 columns -> index 3), Up returns. */
    CHECK_EQ_INT(td_wl_server_seat_key(srv, 93, 108, 1), 1);
    CHECK_EQ_INT(td_wl_server_seat_key(srv, 94, 108, 0), 1);
    int down_changed = 0;
    for (int i = 0; i < 400; i++) {
      CHECK(td_loop_run_once(loop, 10) >= 0);
      CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
      if (sel_sum(srv) != sum_right) {
        down_changed = 1;
        break;
      }
    }
    if (!down_changed) {
      fprintf(stderr, "down: right=%u now=%u\n", sum_right, sel_sum(srv));
    }
    CHECK(down_changed && "Down did not move the grid selection");
    CHECK_EQ_INT(td_wl_server_seat_key(srv, 95, 103, 1), 1);
    CHECK_EQ_INT(td_wl_server_seat_key(srv, 96, 103, 0), 1);
    int up_restored = 0;
    for (int i = 0; i < 400; i++) {
      CHECK(td_loop_run_once(loop, 10) >= 0);
      CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
      if (sel_sum(srv) == sum_right) {
        up_restored = 1;
        break;
      }
    }
    CHECK(up_restored && "Up did not restore the selection");

    /* Blinking caret: the frame changes by itself within ~1 s without input,
     * and returns when the caret blinks back on. */
    uint32_t sum_blink0 = frame_sum(srv);
    int blinked = 0;
    for (int i = 0; i < 600; i++) {
      CHECK(td_loop_run_once(loop, 10) >= 0);
      CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
      if (frame_sum(srv) != sum_blink0) {
        blinked = 1;
        break;
      }
    }
    CHECK(blinked && "caret did not blink");
    int blinked_back = 0;
    uint32_t sum_blink1 = frame_sum(srv);
    for (int i = 0; i < 600; i++) {
      CHECK(td_loop_run_once(loop, 10) >= 0);
      CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
      uint32_t v = frame_sum(srv);
      if (v != sum_blink1) {
        blinked_back = 1;
        break;
      }
    }
    CHECK(blinked_back && "caret did not blink back");

    /* Activity resets the blink; after ~5 s idle the caret stops blinking. */
    CHECK_EQ_INT(td_wl_server_seat_key(srv, 97, 42, 1), 1); /* Shift */
    CHECK_EQ_INT(td_wl_server_seat_key(srv, 98, 42, 0), 1);
    for (int i = 0; i < 560; i++) { /* >5 s idle */
      CHECK(td_loop_run_once(loop, 10) >= 0);
      if ((i % 40) == 0) {
        CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
      }
    }
    CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
    uint32_t idle_sum = frame_sum(srv);
    int idle_stable = 1;
    for (int i = 0; i < 150; i++) { /* 1.5 s with no blink */
      CHECK(td_loop_run_once(loop, 10) >= 0);
      CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
      if (frame_sum(srv) != idle_sum) {
        idle_stable = 0;
        break;
      }
    }
    CHECK(idle_stable && "caret kept blinking while idle");
    /* The hidden panel clock must stop committing while idle.  Composite each
     * iteration: this compositor releases client buffers on composite. */
    uint64_t commits_idle = td_wl_server_commit_count(srv);
    for (int i = 0; i < 150; i++) {
      CHECK(td_loop_run_once(loop, 10) >= 0);
      CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
    }
    CHECK_EQ_INT((long)td_wl_server_commit_count(srv), (long)commits_idle);
    /* Activity resumes the clock without stalling the panel. */
    CHECK_EQ_INT(td_wl_server_seat_key(srv, 99, 42, 1), 1);
    CHECK_EQ_INT(td_wl_server_seat_key(srv, 100, 42, 0), 1);
    int clock_resumed = 0;
    for (int i = 0; i < 400; i++) {
      CHECK(td_loop_run_once(loop, 10) >= 0);
      CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
      if (td_wl_server_commit_count(srv) > commits_idle) {
        clock_resumed = 1;
        break;
      }
    }
    CHECK(clock_resumed && "panel clock did not resume after input");
  }
  /* Typing filters the grid: "git" keeps only TMGIT (one card). */
  if (orc != TD_ERR_NOTFOUND) {
    int borders_before = 0;
    for (int y = 0; y < 320; y++) {
      for (int x = 0; x < 640; x++) {
        if (td_wl_server_composited_pixel(srv, x, y) == 0x16161EFFu) {
          borders_before++;
        }
      }
    }
    CHECK(borders_before > 100);
    static const uint32_t keys[3] = {34, 23, 20}; /* G I T */
    for (int k = 0; k < 3; k++) {
      CHECK_EQ_INT(td_wl_server_seat_key(srv, 50 + k, keys[k], 1), 1);
      CHECK_EQ_INT(td_wl_server_seat_key(srv, 60 + k, keys[k], 0), 1);
      CHECK(td_loop_run_once(loop, 10) >= 0);
    }
    int borders_one = 0;
    for (int i = 0; i < 400; i++) {
      CHECK(td_loop_run_once(loop, 10) >= 0);
      CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
      borders_one = count_color(srv, 0x16161EFFu);
      if (borders_one < borders_before / 2) {
        break;
      }
    }
    CHECK(borders_one > 0 && borders_one < borders_before / 2);
    int caret_moved = 0;
    for (int i = 0; i < 300; i++) {
      CHECK(td_loop_run_once(loop, 10) >= 0);
      CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
      if (td_wl_server_composited_pixel(srv, 67, 87) == 0xFFFFFFFFu) {
        caret_moved = 1;
        break;
      }
    }
    CHECK(caret_moved && "caret did not move after typing");
    CHECK(td_wl_server_composited_pixel(srv, 50, 87) != 0xFFFFFFFFu);
    /* Backspace x3 restores the full grid. */
    for (int k = 0; k < 3; k++) {
      CHECK_EQ_INT(td_wl_server_seat_key(srv, 70 + k, 14, 1), 1);
      CHECK_EQ_INT(td_wl_server_seat_key(srv, 80 + k, 14, 0), 1);
      CHECK(td_loop_run_once(loop, 10) >= 0);
    }
    int borders_back = 0;
    for (int i = 0; i < 400; i++) {
      CHECK(td_loop_run_once(loop, 10) >= 0);
      CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
      borders_back = count_color(srv, 0x16161EFFu);
      if (borders_back > borders_before / 2) {
        break;
      }
    }
    if (borders_back != borders_before) {
      fprintf(stderr, "borders before=%d one=%d back=%d\n", borders_before,
              borders_one, borders_back);
    }
    CHECK(borders_back > borders_one * 2);
  }

  /* Click the second card: selects it (ordinal hash changes); clicking the
   * selected card again launches it.  The seeded Exec (td-tmgit) does not
   * exist, so the launch fails and the Overview shows a red status line. */
  uint32_t sel_before_click = sel_sum(srv);
  (void)td_wl_server_seat_pointer_motion(srv, 43, 330, 160);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 44, 0x110, 1), 1);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 45, 0x110, 0), 1);
  int selected_by_click = 0;
  for (int i = 0; i < 400; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
    if (sel_sum(srv) != sel_before_click) {
      selected_by_click = 1;
      break;
    }
  }
  CHECK(selected_by_click && "card click did not select");
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 46, 0x110, 1), 1);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 47, 0x110, 0), 1);
  int failed_red = 0;
  for (int i = 0; i < 400; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
    int red = 0;
    for (int y = 0; y < 320; y++) {
      for (int x = 0; x < 640; x++) {
        uint32_t p = td_wl_server_composited_pixel(srv, x, y);
        /* Some shm blit paths copy the raw ARGB word without the channel
         * swap, so accept the red status line in either byte order. */
        if (p == 0xFF5555FFu || p == 0xFFFF5555u) {
          red++;
        }
      }
    }
    if (red > 0) {
      failed_red = 1;
      break;
    }
  }
  CHECK(failed_red && "failed launch did not show a red status line");

  /* Escape closes the Overview (keyboard is owned by the overlay layer). */
  CHECK_EQ_INT(td_wl_server_seat_key(srv, 48, 1, 1), 1);
  CHECK_EQ_INT(td_wl_server_seat_key(srv, 49, 1, 0), 1);
  int ov_closed = 0;
  for (int i = 0; i < 500; i++) {
    if (td_wl_server_layer_visible_count(srv) == 2) {
      ov_closed = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(ov_closed && "escape did not close the overview");

  /* Panel pixels: theme background, accent/neutral indicators, white clock. */
  int rc = td_wl_server_composite(srv, 640, 320);
  if (rc != TD_ERR_NOTFOUND) {
    CHECK_EQ_INT(rc, TD_OK);
    int dot = 0, text = 0;
    for (int y = 0; y < 28; y++) {
      for (int x = 0; x < 640; x++) {
        uint32_t p = td_wl_server_composited_pixel(srv, x, y);
        if (x >= 6 && x < 26 && p == 0xFF8A1EFFu) {
          dot = 1;
        }
        if (x > 300 && p == 0xFFFFFFFFu) {
          text = 1;
        }
      }
    }
    CHECK(dot && "accent indicator dot missing from the panel");
    CHECK(text && "clock text missing from the panel");
    CHECK_EQ_INT(td_wl_server_composited_pixel(srv, 1, 1), 0x112233FFu);
  }

  CHECK_EQ_INT(kill(pid, SIGTERM), 0);
  int status = 0;
  int reaped = 0;
  for (int i = 0; i < 1000; i++) {
    if (waitpid(pid, &status, WNOHANG) == pid) {
      reaped = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  if (!reaped) {
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
  }
  CHECK(reaped);
  CHECK(WIFEXITED(status));
  CHECK_EQ_INT(WEXITSTATUS(status), 0);

  /* --- config store: theme colour + animations off stops the caret blink --- */
  char cfg_off[512];
  snprintf(cfg_off, sizeof(cfg_off), "%s/shell-off.conf", run_dir);
  FILE *cf2 = fopen(cfg_off, "w");
  CHECK(cf2 != NULL);
  if (cf2 != NULL) {
    fputs("animations = false\ntheme.panel-color = #102030\nclock.24h = false\n",
          cf2);
    fclose(cf2);
  }
  CHECK_EQ_INT(setenv("TD_SHELL_CONFIG", cfg_off, 1), 0);
  pid_t pid2 = fork();
  CHECK(pid2 >= 0);
  if (pid2 == 0) {
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) {
      dup2(devnull, STDOUT_FILENO);
      close(devnull);
    }
    execl(bin, "td-shell", "--panel", "--socket", "wayland-td-shellpanel",
          "--height", "28", "--color", "0xFF112233", (char *)NULL);
    _exit(127);
  }
  int mapped2 = 0;
  for (int i = 0; i < 1500; i++) {
    CHECK(td_loop_run_once(loop, 20) >= 0);
    if (td_wl_server_layer_visible_count(srv) >= 2) {
      mapped2 = 1;
      break;
    }
  }
  CHECK(mapped2 && "config panel did not map");
  int themed = 0;
  for (int i = 0; i < 600; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
    if (td_wl_server_composited_pixel(srv, 1, 1) == 0x102030FFu) {
      themed = 1;
      break;
    }
  }
  CHECK(themed && "config panel did not paint the themed colour");

  /* Live reload: rewrite the config file and the running panel must repaint
   * with the new theme colour (no restart). */
  FILE *cf3 = fopen(cfg_off, "w");
  CHECK(cf3 != NULL);
  if (cf3 != NULL) {
    fputs("animations = false\ntheme.panel-color = #304050\nclock.24h = false\n",
          cf3);
    fclose(cf3);
  }
  int reloaded = 0;
  for (int i = 0; i < 600; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
    if (td_wl_server_composited_pixel(srv, 1, 1) == 0x304050FFu) {
      reloaded = 1;
      break;
    }
  }
  CHECK(reloaded && "panel did not live-reload the theme colour");

  /* Wait until the panel finished creating all four layer surfaces: the
   * overview toggle is dropped if the click arrives during start-up. */
  int ready2 = 0;
  for (int i = 0; i < 500; i++) {
    CHECK(td_loop_run_once(loop, 20) >= 0);
    if (td_wl_server_layer_surface_count(srv) >= 4) {
      ready2 = 1;
      break;
    }
  }
  CHECK(ready2 && "config panel did not finish setup");

  /* Open the Overview with the config panel, then require a still frame:
   * animations = false must not blink the caret. */
  (void)td_wl_server_seat_pointer_motion(srv, 60, 18, 10);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 61, 0x110, 1), 1);
  CHECK_EQ_INT(td_wl_server_seat_pointer_button(srv, 62, 0x110, 0), 1);
  int ov2 = 0;
  for (int i = 0; i < 500; i++) {
    CHECK(td_loop_run_once(loop, 20) >= 0);
    if (td_wl_server_layer_visible_count(srv) >= 3) {
      ov2 = 1;
      break;
    }
  }
  CHECK(ov2 && "config overview did not map");
  CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
  uint32_t still = frame_sum(srv);
  int blinked = 0;
  for (int i = 0; i < 200; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
    if (frame_sum(srv) != still) {
      blinked = 1;
      break;
    }
  }
  CHECK(!blinked && "animations=false still blinked the caret");

  CHECK_EQ_INT(kill(pid2, SIGTERM), 0);
  int status2 = 0;
  int reaped2 = 0;
  for (int i = 0; i < 1000; i++) {
    if (waitpid(pid2, &status2, WNOHANG) == pid2) {
      reaped2 = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  if (!reaped2) {
    kill(pid2, SIGKILL);
    waitpid(pid2, &status2, 0);
  }
  CHECK(reaped2);
  CHECK(WIFEXITED(status2));

  td_wl_server_destroy(srv);
  td_loop_free(loop);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-panel: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-panel: ok\n");
  return 0;
}