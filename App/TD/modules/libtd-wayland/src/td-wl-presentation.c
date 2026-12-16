/* td-wl-presentation.c — presentation-time (wp_presentation) for libtd-wayland.
 *
 * Implements the v1 presentation feedback flow:
 *
 *   wp_presentation.feedback(surface) -> wp_presentation_feedback
 *
 * A feedback object is queued on the surface and fires on its next
 * wl_surface.commit: a commit with a buffer sends `presented`, a commit without
 * one sends `discarded`.
 *
 * Headless servers (tests, no display) use a synthetic CLOCK_MONOTONIC stamp at
 * commit time.  When the compositor binds a real scanout clock through
 * td_wl_server_presentation_use_scanout(), a feedback from a buffer commit is
 * deferred until td_wl_server_presentation_page_flipped() reports the kernel
 * drm_event_vblank timestamp of the page flip that displayed it.
 */
#include "td-wl-internal.h"

#include <stdlib.h>
#include <time.h>

#include "presentation-time-server-protocol.h"
#include "td-error.h"

#define TD_PRESENTATION_FLAGS WP_PRESENTATION_FEEDBACK_KIND_VSYNC

static void feedback_resource_destroy(struct wl_resource *res) {
  struct td_wl_presentation_feedback *fb = wl_resource_get_user_data(res);
  if (fb == NULL) {
    return;
  }
  fb->resource = NULL;
  if (fb->surface != NULL) {
    wl_list_remove(&fb->link);
    fb->surface = NULL;
  }
  if (fb->queued) {
    wl_list_remove(&fb->pending_link);
    fb->queued = 0;
  }
  free(fb);
}

/* wp_presentation_feedback has no requests (the client destroys the proxy
 * locally), so no implementation struct is generated: pass NULL. */

static void presentation_destroy(struct wl_client *client,
                                 struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static void presentation_feedback(struct wl_client *client,
                                  struct wl_resource *res,
                                  struct wl_resource *surface,
                                  uint32_t callback) {
  struct td_wl_server *srv = wl_resource_get_user_data(res);
  struct td_wl_surface *surf =
      surface != NULL ? wl_resource_get_user_data(surface) : NULL;
  if (surf == NULL) {
    wl_client_post_implementation_error(client, "feedback on unknown surface");
    return;
  }
  struct wl_resource *fres = wl_resource_create(
      client, &wp_presentation_feedback_interface,
      wl_resource_get_version(res), callback);
  if (fres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  struct td_wl_presentation_feedback *fb = calloc(1, sizeof(*fb));
  if (fb == NULL) {
    wl_resource_destroy(fres);
    wl_client_post_no_memory(client);
    return;
  }
  fb->srv = srv;
  fb->resource = fres;
  fb->surface = surf;
  wl_list_init(&fb->pending_link);
  wl_list_insert(&surf->presentation_feedbacks, &fb->link);
  wl_resource_set_implementation(fres, NULL, fb, feedback_resource_destroy);
  srv->presentation_requests++;
}

static const struct wp_presentation_interface presentation_impl = {
    .destroy = presentation_destroy,
    .feedback = presentation_feedback,
};

static void bind_presentation(struct wl_client *client, void *data,
                              uint32_t version, uint32_t id) {
  struct td_wl_server *srv = data;
  if (version > 1) {
    version = 1; /* v2 adds clock_id, v3 adds fixed/variable rate hints */
  }
  struct wl_resource *res = wl_resource_create(
      client, &wp_presentation_interface, (int)version, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(res, &presentation_impl, srv, NULL);
}

/* ---------------------------------------------------------------- hooks */

void td_wl_presentation_on_commit(struct td_wl_surface *surf, int had_buffer) {
  if (wl_list_empty(&surf->presentation_feedbacks)) {
    return;
  }
  struct td_wl_server *srv = surf->srv;

  /* Real scanout clock: defer buffer feedbacks to the page flip; a commit with
   * no buffer was not displayed at all, so discard immediately. */
  if (srv->presentation_scanout) {
    struct td_wl_presentation_feedback *fb;
    struct td_wl_presentation_feedback *tmp;
    wl_list_for_each_safe(fb, tmp, &surf->presentation_feedbacks, link) {
      wl_list_remove(&fb->link);
      fb->surface = NULL;
      if (!had_buffer) {
        fb->done = 1;
        if (fb->resource != NULL) {
          wp_presentation_feedback_send_discarded(fb->resource);
          srv->presentation_discarded++;
          wl_resource_destroy(fb->resource);
        }
        continue;
      }
      fb->queued = 1;
      wl_list_insert(srv->presentation_pending.prev, &fb->pending_link);
    }
    return;
  }

  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  uint64_t seq = srv->presentation_seq + 1;
  uint64_t sec = (uint64_t)ts.tv_sec;

  struct td_wl_presentation_feedback *fb;
  struct td_wl_presentation_feedback *tmp;
  wl_list_for_each_safe(fb, tmp, &surf->presentation_feedbacks, link) {
    wl_list_remove(&fb->link);
    fb->surface = NULL;
    fb->done = 1;
    if (!had_buffer) {
      if (fb->resource != NULL) {
        wp_presentation_feedback_send_discarded(fb->resource);
        srv->presentation_discarded++;
        wl_resource_destroy(fb->resource);
      }
      continue;
    }
    if (fb->resource != NULL) {
      wp_presentation_feedback_send_presented(
          fb->resource, (uint32_t)(sec >> 32), (uint32_t)sec,
          (uint32_t)ts.tv_nsec, srv->presentation_refresh_ns,
          (uint32_t)(seq >> 32), (uint32_t)seq, TD_PRESENTATION_FLAGS);
      srv->presentation_presented++;
      wl_resource_destroy(fb->resource);
    }
  }

  if (had_buffer) {
    srv->presentation_seq = seq;
    srv->have_presentation = 1;
    srv->last_presentation.tv_sec = sec;
    srv->last_presentation.tv_nsec = (uint32_t)ts.tv_nsec;
    srv->last_presentation.refresh_ns = srv->presentation_refresh_ns;
    srv->last_presentation.seq = seq;
    srv->last_presentation.flags = TD_PRESENTATION_FLAGS;
  }
}

void td_wl_presentation_on_destroy(struct td_wl_surface *surf) {
  struct td_wl_presentation_feedback *fb;
  struct td_wl_presentation_feedback *tmp;
  wl_list_for_each_safe(fb, tmp, &surf->presentation_feedbacks, link) {
    wl_list_remove(&fb->link);
    fb->surface = NULL;
    fb->done = 1;
    if (fb->resource != NULL) {
      wp_presentation_feedback_send_discarded(fb->resource);
      fb->srv->presentation_discarded++;
      wl_resource_destroy(fb->resource);
    }
  }
}

void td_wl_server_presentation_use_scanout(td_wl_server *srv) {
  if (srv == NULL) {
    return;
  }
  srv->presentation_scanout = 1;
}

int td_wl_server_presentation_page_flipped(td_wl_server *srv, uint64_t tv_nsec,
                                           uint32_t refresh_ns, uint64_t seq) {
  if (srv == NULL) {
    return TD_ERR_INVALID;
  }
  srv->presentation_vblanks++;
  uint64_t sec = tv_nsec / 1000000000ull;
  uint32_t nsec = (uint32_t)(tv_nsec % 1000000000ull);
  if (refresh_ns == 0) {
    refresh_ns = srv->presentation_refresh_ns;
  }
  int sent = 0;
  struct td_wl_presentation_feedback *fb;
  struct td_wl_presentation_feedback *tmp;
  wl_list_for_each_safe(fb, tmp, &srv->presentation_pending, pending_link) {
    wl_list_remove(&fb->pending_link);
    fb->queued = 0;
    fb->done = 1;
    if (fb->resource != NULL) {
      wp_presentation_feedback_send_presented(
          fb->resource, (uint32_t)(sec >> 32), (uint32_t)sec, nsec, refresh_ns,
          (uint32_t)(seq >> 32), (uint32_t)seq, TD_PRESENTATION_FLAGS);
      srv->presentation_presented++;
      wl_resource_destroy(fb->resource);
    }
    sent++;
  }
  if (sent > 0) {
    srv->presentation_seq = seq;
    srv->have_presentation = 1;
    srv->last_presentation.tv_sec = sec;
    srv->last_presentation.tv_nsec = nsec;
    srv->last_presentation.refresh_ns = refresh_ns;
    srv->last_presentation.seq = seq;
    srv->last_presentation.flags = TD_PRESENTATION_FLAGS;
  }
  return sent;
}

/* --------------------------------------------------------------- install */

int td_wl_server_install_presentation(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->presentation_installed) {
    return TD_ERR_BUSY;
  }
  srv->presentation_global = wl_global_create(
      srv->display, &wp_presentation_interface, 1, srv, bind_presentation);
  if (srv->presentation_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->presentation_refresh_ns = TD_WL_PRESENTATION_REFRESH_NS;
  srv->presentation_installed = 1;
  return TD_OK;
}

uint64_t td_wl_server_presentation_feedback_count(const td_wl_server *srv) {
  return srv != NULL ? srv->presentation_requests : 0;
}

uint64_t td_wl_server_presentation_vblank_count(const td_wl_server *srv) {
  return srv != NULL ? srv->presentation_vblanks : 0;
}

uint64_t td_wl_server_presentation_presented_count(const td_wl_server *srv) {
  return srv != NULL ? srv->presentation_presented : 0;
}

uint64_t td_wl_server_presentation_discarded_count(const td_wl_server *srv) {
  return srv != NULL ? srv->presentation_discarded : 0;
}

int td_wl_server_last_presentation(const td_wl_server *srv,
                                   td_wl_presentation_info *out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (!srv->have_presentation) {
    return TD_ERR_NOTFOUND;
  }
  *out = srv->last_presentation;
  return TD_OK;
}