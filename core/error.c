#include "shiguang/core/error.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

void sg_error_clear(SgError *err) {
  if (!err) return;
  memset(err, 0, sizeof(*err));
}

void sg_error_set(SgError *err, int code, const char *message) {
  if (!err) return;
  err->code = code;
  err->http_status = 0;
  err->is_enoent = (code == ENOENT);
  err->is_conflict = false;
  err->is_cancelled = false;
  if (message) {
    snprintf(err->message, sizeof(err->message), "%s", message);
  } else {
    err->message[0] = '\0';
  }
}

void sg_error_setf(SgError *err, int code, const char *fmt, ...) {
  if (!err) return;
  err->code = code;
  err->http_status = 0;
  err->is_enoent = (code == ENOENT);
  err->is_conflict = false;
  err->is_cancelled = false;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(err->message, sizeof(err->message), fmt, ap);
  va_end(ap);
}

void sg_error_set_errno(SgError *err, int errnum, const char *context) {
  if (!err) return;
  err->code = errnum;
  err->http_status = 0;
  err->is_enoent = (errnum == ENOENT);
  err->is_conflict = (errnum == EEXIST);
  err->is_cancelled = false;
  const char *sys = strerror(errnum);
  if (context && context[0]) {
    snprintf(err->message, sizeof(err->message), "%s: %s", context, sys ? sys : "未知错误");
  } else {
    snprintf(err->message, sizeof(err->message), "%s", sys ? sys : "未知错误");
  }
}
