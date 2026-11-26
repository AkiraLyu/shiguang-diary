#ifndef SHIGUANG_CORE_ERROR_H
#define SHIGUANG_CORE_ERROR_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SgError {
  int code;
  int http_status;
  bool is_enoent;
  bool is_conflict;
  bool is_cancelled;
  char message[512];
} SgError;

void sg_error_clear(SgError *err);
void sg_error_set(SgError *err, int code, const char *message);
void sg_error_setf(SgError *err, int code, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
void sg_error_set_errno(SgError *err, int errnum, const char *context);

#ifdef __cplusplus
}
#endif

#endif
