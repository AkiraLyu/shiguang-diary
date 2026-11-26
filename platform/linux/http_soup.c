#include "shiguang/platform/platform.h"
#include "shiguang/core/util.h"
#include <errno.h>
#include <libsoup/soup.h>
#include <stdlib.h>
#include <string.h>

typedef struct SoupHttpContext {
  SoupSession *session;
} SoupHttpContext;

static void on_cancel_token(void *ud) {
  GCancellable *cancellable = ud;
  if (cancellable) g_cancellable_cancel(cancellable);
}

static bool soup_http_get(void *user_data, const char *url, const char *accept_header,
                          int timeout_ms, size_t max_bytes, SgCancelToken *cancel_token,
                          SgHttpResponse *out_response, SgError *err) {
  memset(out_response, 0, sizeof(*out_response));
  SoupHttpContext *ctx = user_data;
  if (!ctx || !ctx->session || !url) {
    sg_error_set(err, EINVAL, "HTTP 请求参数无效");
    return false;
  }

  SoupMessage *msg = soup_message_new("GET", url);
  if (!msg) {
    sg_error_set(err, EINVAL, "请求地址无效");
    return false;
  }
  if (accept_header && accept_header[0]) {
    soup_message_headers_append(soup_message_get_request_headers(msg), "Accept", accept_header);
  }

  guint timeout_sec = (guint)((timeout_ms > 0 ? timeout_ms + 999 : 8000) / 1000);
  if (timeout_sec < 1) timeout_sec = 1;
  soup_session_set_timeout(ctx->session, timeout_sec);

  GCancellable *cancellable = g_cancellable_new();
  if (cancel_token) {
    sg_cancel_token_set_callback(cancel_token, on_cancel_token, cancellable);
    if (sg_cancel_token_is_cancelled(cancel_token)) g_cancellable_cancel(cancellable);
  }

  GError *gerr = NULL;
  GBytes *bytes = soup_session_send_and_read(ctx->session, msg, cancellable, &gerr);
  if (cancel_token) sg_cancel_token_set_callback(cancel_token, NULL, NULL);

  if (!bytes) {
    bool cancelled = g_error_matches(gerr, G_IO_ERROR, G_IO_ERROR_CANCELLED)
      || g_error_matches(gerr, G_IO_ERROR, G_IO_ERROR_TIMED_OUT)
      || g_cancellable_is_cancelled(cancellable);
    if (cancelled) {
      sg_error_set(err, ECANCELED, "请求已取消或超时");
      if (err) err->is_cancelled = true;
    } else {
      sg_error_set(err, EIO, gerr ? gerr->message : "网络请求失败");
    }
    g_clear_error(&gerr);
    g_object_unref(cancellable);
    g_object_unref(msg);
    return false;
  }

  g_object_unref(cancellable);
  out_response->status_code = (int)soup_message_get_status(msg);
  SoupMessageHeaders *hdrs = soup_message_get_response_headers(msg);
  const char *ct = soup_message_headers_get_content_type(hdrs, NULL);
  out_response->content_type = ct ? sg_strdup(ct) : sg_strdup("");
  goffset cl = soup_message_headers_get_content_length(hdrs);
  out_response->declared_length = cl > 0 ? (int64_t)cl : -1;

  gsize len = 0;
  const void *data = g_bytes_get_data(bytes, &len);
  if (max_bytes > 0 && len > max_bytes) {
    g_bytes_unref(bytes);
    g_object_unref(msg);
    sg_http_response_free(out_response);
    sg_error_set(err, EFBIG, "响应数据超出大小限制");
    return false;
  }

  sg_buffer_init(&out_response->body);
  sg_buffer_append(&out_response->body, data, (size_t)len);
  g_bytes_unref(bytes);
  g_object_unref(msg);
  return true;
}

SgHttpTransport sg_linux_http_create(void) {
  SoupHttpContext *ctx = sg_calloc(1, sizeof(*ctx));
  ctx->session = soup_session_new();
  soup_session_set_user_agent(ctx->session, "shiguang-diary/1.0");
  return (SgHttpTransport){
    .user_data = ctx,
    .get = soup_http_get,
  };
}

void sg_linux_http_destroy(SgHttpTransport *http) {
  if (!http) return;
  SoupHttpContext *ctx = http->user_data;
  if (ctx) {
    if (ctx->session) g_object_unref(ctx->session);
    free(ctx);
  }
  memset(http, 0, sizeof(*http));
}
