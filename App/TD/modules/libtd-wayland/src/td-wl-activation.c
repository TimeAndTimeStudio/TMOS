/* td-wl-activation.c — xdg-activation (xdg_activation_v1) server.
 *
 * xdg-activation lets a client that has user interaction "lend" that focus to
 * another surface: the initiator creates an xdg_activation_token_v1, sets the
 * app_id/surface, and commits; the server replies with `done(token)`.  The
 * initiator hands the token to the target app out of band, and the target calls
 * `activate(token, surface)`.  We validate the token and raise + focus the
 * target's window (the same path click-to-focus uses), then consume the token.
 *
 * Unknown or already-used tokens are ignored, which the protocol explicitly
 * permits.
 */
#include "td-wl-internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-error.h"
#include "xdg-activation-v1-server-protocol.h"

/* ------------------------------------------------------------------ token */

static void token_resource_destroy(struct wl_resource *res) {
  struct td_wl_activation_token *tok = wl_resource_get_user_data(res);
  if (tok == NULL) {
    return;
  }
  tok->resource = NULL;
  wl_list_remove(&tok->link);
  wl_list_init(&tok->link);
  free(tok);
}

static void token_set_serial(struct wl_client *client, struct wl_resource *res,
                             uint32_t serial, struct wl_resource *seat) {
  (void)client;
  (void)seat;
  struct td_wl_activation_token *tok = wl_resource_get_user_data(res);
  tok->serial = serial;
}

static void token_set_app_id(struct wl_client *client, struct wl_resource *res,
                             const char *app_id) {
  (void)client;
  struct td_wl_activation_token *tok = wl_resource_get_user_data(res);
  if (app_id == NULL) {
    return;
  }
  snprintf(tok->app_id, sizeof(tok->app_id), "%s", app_id);
}

static void token_set_surface(struct wl_client *client, struct wl_resource *res,
                              struct wl_resource *surface) {
  (void)client;
  (void)res;
  (void)surface;
  /* We resolve the target surface from the later `activate` request instead, so
   * the token never holds a surface pointer that could dangle. */
}

static void token_commit(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  struct td_wl_activation_token *tok = wl_resource_get_user_data(res);
  if (tok->committed) {
    return; /* done is sent exactly once */
  }
  struct td_wl_server *srv = tok->srv;
  tok->committed = 1;

  char token[TD_WL_TOKEN_LEN];
  snprintf(token, sizeof(token), "td-act-%llu",
           (unsigned long long)++srv->activation_token_seq);

  struct td_wl_issued_token *issued = calloc(1, sizeof(*issued));
  if (issued != NULL) {
    issued->srv = srv;
    snprintf(issued->token, sizeof(issued->token), "%s", token);
    snprintf(issued->app_id, sizeof(issued->app_id), "%s", tok->app_id);
    wl_list_init(&issued->link);
    wl_list_insert(srv->issued_tokens.prev, &issued->link);
  }

  xdg_activation_token_v1_send_done(res, token);
  srv->activation_tokens_done++;
  srv->have_activation = 1;
  snprintf(srv->last_activation_token, sizeof(srv->last_activation_token), "%s",
           token);
  snprintf(srv->last_activation_app_id, sizeof(srv->last_activation_app_id),
           "%s", tok->app_id);
}

static void token_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static const struct xdg_activation_token_v1_interface token_impl = {
    .set_serial = token_set_serial,
    .set_app_id = token_set_app_id,
    .set_surface = token_set_surface,
    .commit = token_commit,
    .destroy = token_destroy,
};

/* --------------------------------------------------------------- manager */

static void activation_resource_destroy(struct wl_resource *res) {
  struct td_wl_activation *act = wl_resource_get_user_data(res);
  if (act == NULL) {
    return;
  }
  act->resource = NULL;
  wl_list_remove(&act->link);
  wl_list_init(&act->link);
  free(act);
}

static void find_and_remove_issued(struct td_wl_server *srv, const char *token,
                                   char *app_id_out, size_t app_id_len) {
  struct td_wl_issued_token *it, *tmp;
  wl_list_for_each_safe(it, tmp, &srv->issued_tokens, link) {
    if (strcmp(it->token, token) == 0) {
      snprintf(app_id_out, app_id_len, "%s", it->app_id);
      wl_list_remove(&it->link);
      free(it);
      return;
    }
  }
  app_id_out[0] = '\0';
}

static void manager_activate(struct wl_client *client, struct wl_resource *res,
                             const char *token,
                             struct wl_resource *surface) {
  (void)client;
  struct td_wl_activation *act = wl_resource_get_user_data(res);
  struct td_wl_server *srv = act->srv;
  srv->activation_requests++;
  if (token == NULL || surface == NULL) {
    return;
  }

  char app_id[64];
  find_and_remove_issued(srv, token, app_id, sizeof(app_id));
  if (app_id[0] == '\0') {
    return; /* unknown / already used: ignore, as the protocol allows */
  }

  struct td_wl_surface *surf = wl_resource_get_user_data(surface);
  if (surf != NULL && surf->window != NULL) {
    td_wl_window_raise(surf->window);
    td_wl_focus_window(srv, surf->window);
  }
  srv->have_activation = 1;
  snprintf(srv->last_activation_token, sizeof(srv->last_activation_token), "%s",
           token);
  snprintf(srv->last_activation_app_id, sizeof(srv->last_activation_app_id),
           "%s", app_id);
}

static void manager_get_activation_token(struct wl_client *client,
                                         struct wl_resource *res, uint32_t id) {
  struct td_wl_activation *act = wl_resource_get_user_data(res);
  struct td_wl_server *srv = act->srv;
  int version = wl_resource_get_version(res);
  struct wl_resource *tres = wl_resource_create(
      client, &xdg_activation_token_v1_interface, version, id);
  if (tres == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  struct td_wl_activation_token *tok = calloc(1, sizeof(*tok));
  if (tok == NULL) {
    wl_resource_destroy(tres);
    wl_client_post_no_memory(client);
    return;
  }
  tok->srv = srv;
  tok->resource = tres;
  wl_list_init(&tok->link);
  wl_list_insert(srv->activation_tokens.prev, &tok->link);
  wl_resource_set_implementation(tres, &token_impl, tok, token_resource_destroy);
  srv->activation_tokens_created++;
}

static void manager_destroy(struct wl_client *client, struct wl_resource *res) {
  (void)client;
  wl_resource_destroy(res);
}

static const struct xdg_activation_v1_interface manager_impl = {
    .destroy = manager_destroy,
    .get_activation_token = manager_get_activation_token,
    .activate = manager_activate,
};

static void bind_activation(struct wl_client *client, void *data,
                            uint32_t version, uint32_t id) {
  struct td_wl_server *srv = data;
  if (version > 1) {
    version = 1;
  }
  struct wl_resource *res =
      wl_resource_create(client, &xdg_activation_v1_interface, (int)version, id);
  if (res == NULL) {
    wl_client_post_no_memory(client);
    return;
  }
  struct td_wl_activation *act = calloc(1, sizeof(*act));
  if (act == NULL) {
    wl_resource_destroy(res);
    wl_client_post_no_memory(client);
    return;
  }
  act->srv = srv;
  act->resource = res;
  wl_list_init(&act->link);
  wl_list_insert(srv->activations.prev, &act->link);
  wl_resource_set_implementation(res, &manager_impl, act,
                                 activation_resource_destroy);
}

int td_wl_server_install_activation(td_wl_server *srv) {
  if (srv == NULL || srv->display == NULL) {
    return TD_ERR_INVALID;
  }
  if (srv->activation_installed) {
    return TD_ERR_BUSY;
  }
  srv->activation_global = wl_global_create(
      srv->display, &xdg_activation_v1_interface, 1, srv, bind_activation);
  if (srv->activation_global == NULL) {
    return TD_ERR_NOMEM;
  }
  srv->activation_installed = 1;
  return TD_OK;
}

uint64_t td_wl_server_activation_token_count(const td_wl_server *srv) {
  if (srv == NULL) {
    return 0;
  }
  uint64_t n = 0;
  struct td_wl_activation_token *tok;
  wl_list_for_each(tok, (struct wl_list *)&srv->activation_tokens, link) {
    (void)tok;
    n++;
  }
  return n;
}

uint64_t td_wl_server_activation_token_done_count(const td_wl_server *srv) {
  return srv != NULL ? srv->activation_tokens_done : 0;
}

uint64_t td_wl_server_activation_request_count(const td_wl_server *srv) {
  return srv != NULL ? srv->activation_requests : 0;
}

int td_wl_server_last_activation(const td_wl_server *srv,
                                 td_wl_activation_info *out) {
  if (srv == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (!srv->have_activation) {
    return TD_ERR_NOTFOUND;
  }
  snprintf(out->token, sizeof(out->token), "%s", srv->last_activation_token);
  snprintf(out->app_id, sizeof(out->app_id), "%s", srv->last_activation_app_id);
  return TD_OK;
}