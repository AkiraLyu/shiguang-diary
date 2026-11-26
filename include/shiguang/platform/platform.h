#ifndef SHIGUANG_PLATFORM_PLATFORM_H
#define SHIGUANG_PLATFORM_PLATFORM_H

#include "shiguang/core/error.h"
#include "shiguang/core/util.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SgCancelToken SgCancelToken;
typedef void (*SgCancelCallbackFn)(void *user_data);

SgCancelToken *sg_cancel_token_new(void);
void sg_cancel_token_ref(SgCancelToken *token);
void sg_cancel_token_unref(SgCancelToken *token);
void sg_cancel_token_cancel(SgCancelToken *token);
bool sg_cancel_token_is_cancelled(SgCancelToken *token);
void sg_cancel_token_set_callback(SgCancelToken *token, SgCancelCallbackFn cb, void *user_data);

typedef struct SgKeyringStatus {
  char backend[64];
  bool available;
  bool supported;
} SgKeyringStatus;

typedef struct SgKeyring {
  void *user_data;
  SgKeyringStatus (*get_status)(void *user_data, const char *configured_store);
  bool (*get_wrapping_key)(void *user_data, const char *configured_store,
                           bool create_if_missing, uint8_t out_key[32], SgError *err);
} SgKeyring;

typedef struct SgHttpResponse {
  int status_code;
  char *content_type;
  int64_t declared_length;
  SgBuffer body;
} SgHttpResponse;

typedef struct SgHttpTransport {
  void *user_data;
  bool (*get)(void *user_data, const char *url, const char *accept_header,
              int timeout_ms, size_t max_bytes, SgCancelToken *cancel_token,
              SgHttpResponse *out_response, SgError *err);
} SgHttpTransport;

typedef struct SgPlatform {
  char *(*get_config_dir)(void *user_data);
  void *config_dir_user_data;
  SgKeyring keyring;
  SgHttpTransport http;
} SgPlatform;

void sg_http_response_free(SgHttpResponse *resp);

SgPlatform sg_platform_linux_create(void);
void sg_platform_linux_destroy(SgPlatform *platform);

#ifdef __cplusplus
}
#endif

#endif
