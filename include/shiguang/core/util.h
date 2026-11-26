#ifndef SHIGUANG_CORE_UTIL_H
#define SHIGUANG_CORE_UTIL_H

#include "shiguang/core/error.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SgStringList {
  char **items;
  size_t count;
  size_t cap;
} SgStringList;

typedef struct SgBuffer {
  uint8_t *data;
  size_t len;
  size_t cap;
} SgBuffer;

void sg_string_list_init(SgStringList *list);
bool sg_string_list_push(SgStringList *list, const char *str);
bool sg_string_list_push_take(SgStringList *list, char *str);
bool sg_string_list_contains(const SgStringList *list, const char *str);
void sg_string_list_sort(SgStringList *list, bool descending);
void sg_string_list_free(SgStringList *list);

void sg_buffer_init(SgBuffer *buf);
bool sg_buffer_append(SgBuffer *buf, const void *data, size_t len);
bool sg_buffer_append_str(SgBuffer *buf, const char *str);
bool sg_buffer_append_char(SgBuffer *buf, char ch);
void sg_buffer_free(SgBuffer *buf);

char *sg_strdup(const char *str);
char *sg_strndup(const char *str, size_t len);
void *sg_calloc(size_t count, size_t size);
void *sg_realloc_array(void *ptr, size_t count, size_t elem_size);
char *sg_sprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

bool sg_str_starts_with(const char *str, const char *prefix);
bool sg_str_ends_with(const char *str, const char *suffix);
void sg_trim_inplace(char *str);
char *sg_path_join(const char *a, const char *b);
char *sg_path_join3(const char *a, const char *b, const char *c);
char *sg_path_dirname(const char *path);
const char *sg_path_basename(const char *path);
const char *sg_path_extname(const char *path);

bool sg_mkdir_p(const char *path, SgError *err);
bool sg_file_exists(const char *path);
bool sg_is_regular_file(const char *path);
bool sg_read_entire_file(const char *path, size_t max_bytes, SgBuffer *out, SgError *err);
bool sg_read_text_file(const char *path, size_t max_bytes, char **out_text, SgError *err);

/* UTF-8 & ICU helpers */
char *sg_utf8_normalize_nfkc(const char *src);
char *sg_utf8_normalize_nfc(const char *src);
char *sg_utf8_to_lower_zh(const char *src);
int sg_utf8_collate_zh(const char *a, const char *b);
size_t sg_utf8_codepoint_count(const char *src);
char *sg_utf8_truncate_codepoints(const char *src, size_t max_cp);
char *sg_clean_singleline_string(const char *src, size_t max_cp, bool normalize_nfkc);

/* Crypto & random helpers */
bool sg_sha256_hex(const uint8_t *data, size_t len, char out_hex[65]);
bool sg_uuid_v4(char out_uuid[37]);
char *sg_base64url_encode(const uint8_t *data, size_t len);
bool sg_base64url_decode(const char *src, uint8_t **out_data, size_t *out_len);
bool sg_aes256_gcm_encrypt(const uint8_t key[32], const uint8_t *plaintext, size_t plain_len,
                            uint8_t **out_blob, size_t *out_blob_len);
bool sg_aes256_gcm_decrypt(const uint8_t key[32], const uint8_t *blob, size_t blob_len,
                            uint8_t **out_plain, size_t *out_plain_len);
char *sg_url_encode_component(const char *src);
bool sg_url_decode_component(const char *src, char **out);

/* Date & time helpers */
int64_t sg_days_from_civil(int year, int month, int day);
int sg_weekday_monday_first(int year, int month, int day);
int sg_days_in_month(int year, int month);
void sg_today_local_date(char out[11]);
void sg_now_creation_timestamp(char out[17]);
void sg_now_iso8601_utc(char out[32]);
void sg_format_ms_iso8601_utc(int64_t ms, char out[32]);
void sg_now_filename_timestamp(char out[32]);
double sg_round_digits(double value, int digits);

#ifdef __cplusplus
}
#endif

#endif
