#include "shiguang/core/util.h"
#include "shiguang/platform/platform.h"
#include <ctype.h>
#include <errno.h>
#include <libgen.h>
#include <math.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unicode/ucol.h>
#include <unicode/unorm2.h>
#include <unicode/ustring.h>
#include <unicode/utf8.h>

void *sg_calloc(size_t count, size_t size) {
  void *p = calloc(count ? count : 1, size ? size : 1);
  if (!p) abort();
  return p;
}

void *sg_realloc_array(void *ptr, size_t count, size_t elem_size) {
  if (count > SIZE_MAX / (elem_size ? elem_size : 1)) abort();
  void *p = realloc(ptr, count * elem_size);
  if (!p && count > 0) abort();
  return p;
}

char *sg_strdup(const char *str) {
  if (!str) return NULL;
  size_t len = strlen(str);
  char *copy = malloc(len + 1);
  if (!copy) abort();
  memcpy(copy, str, len + 1);
  return copy;
}

char *sg_strndup(const char *str, size_t len) {
  if (!str) return NULL;
  size_t actual = strnlen(str, len);
  char *copy = malloc(actual + 1);
  if (!copy) abort();
  memcpy(copy, str, actual);
  copy[actual] = '\0';
  return copy;
}

char *sg_sprintf(const char *fmt, ...) {
  va_list ap, ap2;
  va_start(ap, fmt);
  va_copy(ap2, ap);
  int needed = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);
  if (needed < 0) {
    va_end(ap2);
    return sg_strdup("");
  }
  char *buf = malloc((size_t)needed + 1);
  if (!buf) abort();
  vsnprintf(buf, (size_t)needed + 1, fmt, ap2);
  va_end(ap2);
  return buf;
}

void sg_string_list_init(SgStringList *list) {
  if (!list) return;
  list->items = NULL;
  list->count = 0;
  list->cap = 0;
}

bool sg_string_list_push_take(SgStringList *list, char *str) {
  if (!list || !str) return false;
  if (list->count == list->cap) {
    size_t next = list->cap ? list->cap * 2 : 16;
    list->items = sg_realloc_array(list->items, next, sizeof(char *));
    list->cap = next;
  }
  list->items[list->count++] = str;
  return true;
}

bool sg_string_list_push(SgStringList *list, const char *str) {
  if (!str) return false;
  return sg_string_list_push_take(list, sg_strdup(str));
}

bool sg_string_list_contains(const SgStringList *list, const char *str) {
  if (!list || !str) return false;
  for (size_t i = 0; i < list->count; i++) {
    if (strcmp(list->items[i], str) == 0) return true;
  }
  return false;
}

static int cmp_str_asc(const void *a, const void *b) {
  const char *sa = *(const char *const *)a;
  const char *sb = *(const char *const *)b;
  return strcmp(sa, sb);
}

static int cmp_str_desc(const void *a, const void *b) {
  return cmp_str_asc(b, a);
}

void sg_string_list_sort(SgStringList *list, bool descending) {
  if (!list || list->count < 2) return;
  qsort(list->items, list->count, sizeof(char *), descending ? cmp_str_desc : cmp_str_asc);
}

void sg_string_list_free(SgStringList *list) {
  if (!list) return;
  for (size_t i = 0; i < list->count; i++) free(list->items[i]);
  free(list->items);
  list->items = NULL;
  list->count = 0;
  list->cap = 0;
}

void sg_buffer_init(SgBuffer *buf) {
  if (!buf) return;
  buf->data = NULL;
  buf->len = 0;
  buf->cap = 0;
}

static bool sg_buffer_reserve(SgBuffer *buf, size_t extra) {
  if (buf->len + extra + 1 <= buf->cap) return true;
  size_t next = buf->cap ? buf->cap * 2 : 256;
  while (next < buf->len + extra + 1) {
    if (next > SIZE_MAX / 2) {
      next = buf->len + extra + 1;
      break;
    }
    next *= 2;
  }
  uint8_t *p = realloc(buf->data, next);
  if (!p) abort();
  buf->data = p;
  buf->cap = next;
  return true;
}

bool sg_buffer_append(SgBuffer *buf, const void *data, size_t len) {
  if (!buf) return false;
  sg_buffer_reserve(buf, len);
  if (len > 0 && data) memcpy(buf->data + buf->len, data, len);
  buf->len += len;
  buf->data[buf->len] = '\0';
  return true;
}

bool sg_buffer_append_str(SgBuffer *buf, const char *str) {
  if (!str) return true;
  return sg_buffer_append(buf, str, strlen(str));
}

bool sg_buffer_append_char(SgBuffer *buf, char ch) {
  return sg_buffer_append(buf, &ch, 1);
}

void sg_buffer_free(SgBuffer *buf) {
  if (!buf) return;
  free(buf->data);
  buf->data = NULL;
  buf->len = 0;
  buf->cap = 0;
}

bool sg_str_starts_with(const char *str, const char *prefix) {
  if (!str || !prefix) return false;
  return strncmp(str, prefix, strlen(prefix)) == 0;
}

bool sg_str_ends_with(const char *str, const char *suffix) {
  if (!str || !suffix) return false;
  size_t slen = strlen(str);
  size_t xlen = strlen(suffix);
  if (xlen > slen) return false;
  return memcmp(str + slen - xlen, suffix, xlen) == 0;
}

void sg_trim_inplace(char *str) {
  if (!str) return;
  size_t len = strlen(str);
  size_t start = 0;
  while (start < len && (unsigned char)str[start] <= ' ') start++;
  size_t end = len;
  while (end > start && (unsigned char)str[end - 1] <= ' ') end--;
  if (start > 0 && end > start) memmove(str, str + start, end - start);
  str[end - start] = '\0';
}

char *sg_path_join(const char *a, const char *b) {
  if (!a || !a[0]) return sg_strdup(b ? b : "");
  if (!b || !b[0]) return sg_strdup(a);
  size_t alen = strlen(a);
  while (alen > 1 && a[alen - 1] == '/') alen--;
  while (*b == '/') b++;
  if (alen == 1 && a[0] == '/') return sg_sprintf("/%s", b);
  return sg_sprintf("%.*s/%s", (int)alen, a, b);
}

char *sg_path_join3(const char *a, const char *b, const char *c) {
  char *ab = sg_path_join(a, b);
  char *abc = sg_path_join(ab, c);
  free(ab);
  return abc;
}

char *sg_path_dirname(const char *path) {
  if (!path || !path[0]) return sg_strdup(".");
  char *copy = sg_strdup(path);
  char *d = dirname(copy);
  char *res = sg_strdup(d);
  free(copy);
  return res;
}

const char *sg_path_basename(const char *path) {
  if (!path) return "";
  const char *slash = strrchr(path, '/');
  return slash ? slash + 1 : path;
}

const char *sg_path_extname(const char *path) {
  const char *base = sg_path_basename(path);
  const char *dot = strrchr(base, '.');
  if (!dot || dot == base) return "";
  return dot;
}

bool sg_mkdir_p(const char *path, SgError *err) {
  if (!path || !path[0]) {
    sg_error_set(err, EINVAL, "目录路径无效");
    return false;
  }
  char *copy = sg_strdup(path);
  size_t len = strlen(copy);
  while (len > 1 && copy[len - 1] == '/') copy[--len] = '\0';

  for (char *p = copy + 1; *p; p++) {
    if (*p == '/') {
      *p = '\0';
      if (mkdir(copy, 0755) != 0 && errno != EEXIST) {
        sg_error_set_errno(err, errno, "创建目录失败");
        free(copy);
        return false;
      }
      *p = '/';
    }
  }
  if (mkdir(copy, 0755) != 0 && errno != EEXIST) {
    sg_error_set_errno(err, errno, "创建目录失败");
    free(copy);
    return false;
  }
  struct stat st;
  if (stat(copy, &st) != 0 || !S_ISDIR(st.st_mode)) {
    sg_error_set(err, ENOTDIR, "目标路径不是目录");
    free(copy);
    return false;
  }
  free(copy);
  return true;
}

bool sg_file_exists(const char *path) {
  struct stat st;
  return path && stat(path, &st) == 0;
}

bool sg_is_regular_file(const char *path) {
  struct stat st;
  return path && lstat(path, &st) == 0 && S_ISREG(st.st_mode);
}

bool sg_read_entire_file(const char *path, size_t max_bytes, SgBuffer *out, SgError *err) {
  sg_buffer_init(out);
  if (!path) {
    sg_error_set(err, EINVAL, "文件路径无效");
    return false;
  }
  FILE *fp = fopen(path, "rb");
  if (!fp) {
    sg_error_set_errno(err, errno, "无法读取文件");
    return false;
  }
  uint8_t chunk[8192];
  size_t total = 0;
  for (;;) {
    size_t n = fread(chunk, 1, sizeof(chunk), fp);
    if (n > 0) {
      total += n;
      if (max_bytes > 0 && total > max_bytes) {
        fclose(fp);
        sg_buffer_free(out);
        sg_error_set(err, EFBIG, "文件超出允许的大小限制");
        return false;
      }
      sg_buffer_append(out, chunk, n);
    }
    if (n < sizeof(chunk)) {
      if (ferror(fp)) {
        int e = errno;
        fclose(fp);
        sg_buffer_free(out);
        sg_error_set_errno(err, e, "读取文件出错");
        return false;
      }
      break;
    }
  }
  fclose(fp);
  if (!out->data) sg_buffer_append(out, "", 0);
  return true;
}

bool sg_read_text_file(const char *path, size_t max_bytes, char **out_text, SgError *err) {
  SgBuffer buf;
  if (!sg_read_entire_file(path, max_bytes, &buf, err)) return false;
  *out_text = (char *)buf.data;
  return true;
}

/* --- ICU UTF-8 / UTF-16 helpers --- */

static UChar *utf8_to_utf16(const char *src, int32_t *out_len) {
  if (!src) src = "";
  UErrorCode status = U_ZERO_ERROR;
  int32_t needed = 0;
  u_strFromUTF8(NULL, 0, &needed, src, -1, &status);
  if (status != U_BUFFER_OVERFLOW_ERROR && U_FAILURE(status)) {
    *out_len = 0;
    return sg_calloc(1, sizeof(UChar));
  }
  UChar *buf = sg_calloc((size_t)needed + 1, sizeof(UChar));
  status = U_ZERO_ERROR;
  u_strFromUTF8(buf, needed + 1, &needed, src, -1, &status);
  if (U_FAILURE(status)) {
    buf[0] = 0;
    *out_len = 0;
  } else {
    *out_len = needed;
  }
  return buf;
}

static char *utf16_to_utf8(const UChar *src, int32_t len) {
  if (!src || len <= 0) return sg_strdup("");
  UErrorCode status = U_ZERO_ERROR;
  int32_t needed = 0;
  u_strToUTF8(NULL, 0, &needed, src, len, &status);
  if (status != U_BUFFER_OVERFLOW_ERROR && U_FAILURE(status)) {
    return sg_strdup("");
  }
  char *out = malloc((size_t)needed + 1);
  if (!out) abort();
  status = U_ZERO_ERROR;
  u_strToUTF8(out, needed + 1, &needed, src, len, &status);
  if (U_FAILURE(status)) {
    free(out);
    return sg_strdup("");
  }
  out[needed] = '\0';
  return out;
}

static char *normalize_with_instance(const char *src, const UNormalizer2 *norm) {
  if (!src) return sg_strdup("");
  int32_t u16_len = 0;
  UChar *u16 = utf8_to_utf16(src, &u16_len);
  UErrorCode status = U_ZERO_ERROR;
  int32_t cap = u16_len + 16;
  UChar *dst = sg_calloc((size_t)cap + 1, sizeof(UChar));
  int32_t res_len = unorm2_normalize(norm, u16, u16_len, dst, cap, &status);
  if (status == U_BUFFER_OVERFLOW_ERROR) {
    free(dst);
    cap = res_len + 1;
    dst = sg_calloc((size_t)cap + 1, sizeof(UChar));
    status = U_ZERO_ERROR;
    res_len = unorm2_normalize(norm, u16, u16_len, dst, cap, &status);
  }
  char *utf8 = U_SUCCESS(status) ? utf16_to_utf8(dst, res_len) : sg_strdup(src);
  free(dst);
  free(u16);
  return utf8;
}

char *sg_utf8_normalize_nfkc(const char *src) {
  UErrorCode status = U_ZERO_ERROR;
  const UNormalizer2 *norm = unorm2_getNFKCInstance(&status);
  if (U_FAILURE(status) || !norm) return sg_strdup(src ? src : "");
  return normalize_with_instance(src, norm);
}

char *sg_utf8_normalize_nfc(const char *src) {
  UErrorCode status = U_ZERO_ERROR;
  const UNormalizer2 *norm = unorm2_getNFCInstance(&status);
  if (U_FAILURE(status) || !norm) return sg_strdup(src ? src : "");
  return normalize_with_instance(src, norm);
}

char *sg_utf8_to_lower_zh(const char *src) {
  if (!src || !src[0]) return sg_strdup("");
  int32_t u16_len = 0;
  UChar *u16 = utf8_to_utf16(src, &u16_len);
  UErrorCode status = U_ZERO_ERROR;
  int32_t cap = u16_len + 16;
  UChar *dst = sg_calloc((size_t)cap + 1, sizeof(UChar));
  int32_t res_len = u_strToLower(dst, cap, u16, u16_len, "zh_CN", &status);
  if (status == U_BUFFER_OVERFLOW_ERROR) {
    free(dst);
    cap = res_len + 1;
    dst = sg_calloc((size_t)cap + 1, sizeof(UChar));
    status = U_ZERO_ERROR;
    res_len = u_strToLower(dst, cap, u16, u16_len, "zh_CN", &status);
  }
  char *utf8 = U_SUCCESS(status) ? utf16_to_utf8(dst, res_len) : sg_strdup(src);
  free(dst);
  free(u16);
  return utf8;
}

static pthread_mutex_t g_collator_mutex = PTHREAD_MUTEX_INITIALIZER;
static UCollator *g_zh_collator = NULL;

int sg_utf8_collate_zh(const char *a, const char *b) {
  if (!a) a = "";
  if (!b) b = "";
  int32_t alen = 0, blen = 0;
  UChar *ua = utf8_to_utf16(a, &alen);
  UChar *ub = utf8_to_utf16(b, &blen);
  pthread_mutex_lock(&g_collator_mutex);
  if (!g_zh_collator) {
    UErrorCode status = U_ZERO_ERROR;
    g_zh_collator = ucol_open("zh_CN", &status);
  }
  int result = 0;
  if (g_zh_collator) {
    UCollationResult r = ucol_strcoll(g_zh_collator, ua, alen, ub, blen);
    result = (r == UCOL_LESS) ? -1 : (r == UCOL_GREATER) ? 1 : 0;
  } else {
    result = strcmp(a, b);
  }
  pthread_mutex_unlock(&g_collator_mutex);
  free(ua);
  free(ub);
  return result;
}

size_t sg_utf8_codepoint_count(const char *src) {
  if (!src) return 0;
  size_t count = 0;
  int32_t i = 0;
  while (src[i]) {
    UChar32 c;
    U8_NEXT_UNSAFE(src, i, c);
    (void)c;
    count++;
  }
  return count;
}

char *sg_utf8_truncate_codepoints(const char *src, size_t max_cp) {
  if (!src) return sg_strdup("");
  int32_t i = 0;
  size_t cp = 0;
  while (src[i] && cp < max_cp) {
    UChar32 c;
    U8_NEXT(src, i, -1, c);
    (void)c;
    cp++;
  }
  return sg_strndup(src, (size_t)i);
}

char *sg_clean_singleline_string(const char *src, size_t max_cp, bool normalize_nfkc) {
  if (!src) return sg_strdup("");
  char *norm = normalize_nfkc ? sg_utf8_normalize_nfkc(src) : sg_strdup(src);
  SgBuffer buf;
  sg_buffer_init(&buf);
  bool in_space = true;
  for (size_t i = 0; norm[i]; i++) {
    unsigned char c = (unsigned char)norm[i];
    if (c == '\r' || c == '\n' || c == ' ' || c == '\t' || c == '\v' || c == '\f') {
      if (!in_space) {
        sg_buffer_append_char(&buf, ' ');
        in_space = true;
      }
    } else {
      sg_buffer_append_char(&buf, (char)c);
      in_space = false;
    }
  }
  free(norm);
  if (!buf.data) return sg_strdup("");
  sg_trim_inplace((char *)buf.data);
  char *truncated = sg_utf8_truncate_codepoints((const char *)buf.data, max_cp);
  sg_buffer_free(&buf);
  return truncated;
}

/* --- Crypto & encoding --- */

bool sg_sha256_hex(const uint8_t *data, size_t len, char out_hex[65]) {
  unsigned char hash[32];
  unsigned int hlen = 0;
  if (!EVP_Digest(data ? data : (const uint8_t *)"", len, hash, &hlen, EVP_sha256(), NULL)) {
    return false;
  }
  static const char hex[] = "0123456789abcdef";
  for (unsigned int i = 0; i < 32; i++) {
    out_hex[i * 2] = hex[(hash[i] >> 4) & 0xf];
    out_hex[i * 2 + 1] = hex[hash[i] & 0xf];
  }
  out_hex[64] = '\0';
  return true;
}

bool sg_uuid_v4(char out_uuid[37]) {
  uint8_t bytes[16];
  if (RAND_bytes(bytes, sizeof(bytes)) != 1) return false;
  bytes[6] = (uint8_t)((bytes[6] & 0x0f) | 0x40);
  bytes[8] = (uint8_t)((bytes[8] & 0x3f) | 0x80);
  snprintf(out_uuid, 37,
           "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
           bytes[0], bytes[1], bytes[2], bytes[3],
           bytes[4], bytes[5], bytes[6], bytes[7],
           bytes[8], bytes[9], bytes[10], bytes[11],
           bytes[12], bytes[13], bytes[14], bytes[15]);
  return true;
}

char *sg_base64url_encode(const uint8_t *data, size_t len) {
  static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  size_t out_len = ((len + 2) / 3) * 4;
  char *out = malloc(out_len + 1);
  if (!out) abort();
  size_t j = 0;
  for (size_t i = 0; i < len; i += 3) {
    uint32_t a = data[i];
    uint32_t b = (i + 1 < len) ? data[i + 1] : 0;
    uint32_t c = (i + 2 < len) ? data[i + 2] : 0;
    uint32_t triple = (a << 16) | (b << 8) | c;
    out[j++] = tbl[(triple >> 18) & 0x3f];
    out[j++] = tbl[(triple >> 12) & 0x3f];
    if (i + 1 < len) out[j++] = tbl[(triple >> 6) & 0x3f];
    if (i + 2 < len) out[j++] = tbl[triple & 0x3f];
  }
  out[j] = '\0';
  return out;
}

static int b64url_val(unsigned char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '-') return 62;
  if (c == '_') return 63;
  return -1;
}

bool sg_base64url_decode(const char *src, uint8_t **out_data, size_t *out_len) {
  if (!src) return false;
  size_t len = strlen(src);
  if (len % 4 == 1) return false;
  size_t cap = (len / 4) * 3 + 3;
  uint8_t *buf = malloc(cap ? cap : 1);
  if (!buf) abort();
  size_t j = 0;
  for (size_t i = 0; i < len; i += 4) {
    int v0 = b64url_val((unsigned char)src[i]);
    int v1 = b64url_val((unsigned char)src[i + 1]);
    if (v0 < 0 || v1 < 0) {
      free(buf);
      return false;
    }
    int v2 = (i + 2 < len) ? b64url_val((unsigned char)src[i + 2]) : -2;
    int v3 = (i + 3 < len) ? b64url_val((unsigned char)src[i + 3]) : -2;
    if (v2 == -1 || v3 == -1) {
      free(buf);
      return false;
    }
    uint32_t triple = ((uint32_t)v0 << 18) | ((uint32_t)v1 << 12)
      | ((uint32_t)(v2 >= 0 ? v2 : 0) << 6) | (uint32_t)(v3 >= 0 ? v3 : 0);
    buf[j++] = (uint8_t)((triple >> 16) & 0xff);
    if (v2 >= 0) buf[j++] = (uint8_t)((triple >> 8) & 0xff);
    if (v3 >= 0) buf[j++] = (uint8_t)(triple & 0xff);
  }
  *out_data = buf;
  *out_len = j;
  return true;
}

bool sg_aes256_gcm_encrypt(const uint8_t key[32], const uint8_t *plaintext, size_t plain_len,
                            uint8_t **out_blob, size_t *out_blob_len) {
  if (!key || !plaintext || !out_blob || !out_blob_len) return false;
  uint8_t iv[12];
  if (RAND_bytes(iv, sizeof(iv)) != 1) return false;

  uint8_t *blob = malloc(12 + plain_len + 16);
  if (!blob) abort();
  memcpy(blob, iv, 12);

  EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
  if (!ctx) {
    free(blob);
    return false;
  }
  int len = 0, total = 0;
  bool ok = EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, NULL, NULL) == 1
    && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, NULL) == 1
    && EVP_EncryptInit_ex(ctx, NULL, NULL, key, iv) == 1
    && EVP_EncryptUpdate(ctx, blob + 12, &len, plaintext, (int)plain_len) == 1;
  total = len;
  if (ok) ok = EVP_EncryptFinal_ex(ctx, blob + 12 + total, &len) == 1;
  total += len;
  if (ok) ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, blob + 12 + total) == 1;
  EVP_CIPHER_CTX_free(ctx);

  if (!ok) {
    free(blob);
    return false;
  }
  *out_blob = blob;
  *out_blob_len = 12 + (size_t)total + 16;
  return true;
}

bool sg_aes256_gcm_decrypt(const uint8_t key[32], const uint8_t *blob, size_t blob_len,
                            uint8_t **out_plain, size_t *out_plain_len) {
  if (!key || !blob || blob_len < 12 + 16 || !out_plain || !out_plain_len) return false;
  const uint8_t *iv = blob;
  size_t cipher_len = blob_len - 12 - 16;
  const uint8_t *cipher = blob + 12;
  const uint8_t *tag = blob + 12 + cipher_len;

  uint8_t *plain = malloc(cipher_len + 1);
  if (!plain) abort();

  EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
  if (!ctx) {
    free(plain);
    return false;
  }
  int len = 0, total = 0;
  bool ok = EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, NULL, NULL) == 1
    && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, NULL) == 1
    && EVP_DecryptInit_ex(ctx, NULL, NULL, key, iv) == 1
    && EVP_DecryptUpdate(ctx, plain, &len, cipher, (int)cipher_len) == 1;
  total = len;
  if (ok) ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, (void *)tag) == 1;
  if (ok) ok = EVP_DecryptFinal_ex(ctx, plain + total, &len) == 1;
  total += len;
  EVP_CIPHER_CTX_free(ctx);

  if (!ok) {
    free(plain);
    return false;
  }
  plain[total] = '\0';
  *out_plain = plain;
  *out_plain_len = (size_t)total;
  return true;
}

char *sg_url_encode_component(const char *src) {
  if (!src) return sg_strdup("");
  static const char hex[] = "0123456789ABCDEF";
  SgBuffer buf;
  sg_buffer_init(&buf);
  for (const unsigned char *p = (const unsigned char *)src; *p; p++) {
    unsigned char c = *p;
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')
        || c == '-' || c == '_' || c == '.' || c == '~') {
      sg_buffer_append_char(&buf, (char)c);
    } else {
      char enc[3] = {'%', hex[(c >> 4) & 0xf], hex[c & 0xf]};
      sg_buffer_append(&buf, enc, 3);
    }
  }
  if (!buf.data) return sg_strdup("");
  return (char *)buf.data;
}

static int hex_val(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool sg_url_decode_component(const char *src, char **out) {
  if (!src || !out) return false;
  SgBuffer buf;
  sg_buffer_init(&buf);
  for (size_t i = 0; src[i]; i++) {
    if (src[i] == '%') {
      int hi = src[i + 1] ? hex_val(src[i + 1]) : -1;
      int lo = (src[i + 1] && src[i + 2]) ? hex_val(src[i + 2]) : -1;
      if (hi < 0 || lo < 0) {
        sg_buffer_free(&buf);
        return false;
      }
      unsigned char byte = (unsigned char)((hi << 4) | lo);
      if (byte == 0) {
        sg_buffer_free(&buf);
        return false;
      }
      sg_buffer_append_char(&buf, (char)byte);
      i += 2;
    } else {
      sg_buffer_append_char(&buf, src[i]);
    }
  }
  if (!buf.data) sg_buffer_append(&buf, "", 0);
  *out = (char *)buf.data;
  return true;
}

/* --- Date & time helpers --- */

int64_t sg_days_from_civil(int year, int month, int day) {
  int y = year - (month <= 2 ? 1 : 0);
  int era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = (unsigned)(y - era * 400);
  unsigned doy = (153u * (unsigned)(month + (month > 2 ? -3 : 9)) + 2u) / 5u + (unsigned)day - 1u;
  unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
  return (int64_t)era * 146097LL + (int64_t)doe - 719468LL;
}

int sg_weekday_monday_first(int year, int month, int day) {
  /* 1970-01-01 (day 0) was Thursday (index 3 in Mon=0..Sun=6) */
  int64_t d = sg_days_from_civil(year, month, day);
  int w = (int)((d + 3) % 7);
  if (w < 0) w += 7;
  return w;
}

int sg_days_in_month(int year, int month) {
  static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (month < 1 || month > 12) return 0;
  if (month == 2) {
    bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
    return leap ? 29 : 28;
  }
  return days[month - 1];
}

static void copy_truncated(char *dst, size_t dst_size, const char *src) {
  size_t len = strlen(src);
  size_t cp = len < dst_size - 1 ? len : dst_size - 1;
  memcpy(dst, src, cp);
  dst[cp] = '\0';
}

void sg_today_local_date(char out[11]) {
  time_t now = time(NULL);
  struct tm tm_now;
  localtime_r(&now, &tm_now);
  char buf[64];
  snprintf(buf, sizeof(buf), "%04d-%02d-%02d",
           tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday);
  copy_truncated(out, 11, buf);
}

void sg_now_creation_timestamp(char out[17]) {
  time_t now = time(NULL);
  struct tm tm_now;
  localtime_r(&now, &tm_now);
  char buf[64];
  snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d",
           tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
           tm_now.tm_hour, tm_now.tm_min);
  copy_truncated(out, 17, buf);
}

void sg_now_iso8601_utc(char out[32]) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  int64_t ms = (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000L);
  sg_format_ms_iso8601_utc(ms, out);
}

void sg_format_ms_iso8601_utc(int64_t ms, char out[32]) {
  time_t sec = (time_t)(ms / 1000LL);
  int rem_ms = (int)(ms % 1000LL);
  if (rem_ms < 0) {
    rem_ms += 1000;
    sec -= 1;
  }
  struct tm tm_utc;
  gmtime_r(&sec, &tm_utc);
  char buf[64];
  snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
           tm_utc.tm_year + 1900, tm_utc.tm_mon + 1, tm_utc.tm_mday,
           tm_utc.tm_hour, tm_utc.tm_min, tm_utc.tm_sec, rem_ms);
  copy_truncated(out, 32, buf);
}

void sg_now_filename_timestamp(char out[32]) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  time_t sec = ts.tv_sec;
  int rem_ms = (int)(ts.tv_nsec / 1000000L);
  struct tm tm_utc;
  gmtime_r(&sec, &tm_utc);
  char buf[64];
  snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d-%02d-%02d-%03dZ",
           tm_utc.tm_year + 1900, tm_utc.tm_mon + 1, tm_utc.tm_mday,
           tm_utc.tm_hour, tm_utc.tm_min, tm_utc.tm_sec, rem_ms);
  copy_truncated(out, 32, buf);
}

double sg_round_digits(double value, int digits) {
  if (!isfinite(value)) return 0.0;
  double factor = pow(10.0, digits);
  double r = round(value * factor) / factor;
  return (r == 0.0) ? 0.0 : r;
}

struct SgCancelToken {
  pthread_mutex_t mutex;
  int ref_count;
  bool cancelled;
  SgCancelCallbackFn callback;
  void *user_data;
};

SgCancelToken *sg_cancel_token_new(void) {
  SgCancelToken *t = sg_calloc(1, sizeof(*t));
  pthread_mutex_init(&t->mutex, NULL);
  t->ref_count = 1;
  return t;
}

void sg_cancel_token_ref(SgCancelToken *token) {
  if (!token) return;
  pthread_mutex_lock(&token->mutex);
  token->ref_count++;
  pthread_mutex_unlock(&token->mutex);
}

void sg_cancel_token_unref(SgCancelToken *token) {
  if (!token) return;
  pthread_mutex_lock(&token->mutex);
  int rc = --token->ref_count;
  pthread_mutex_unlock(&token->mutex);
  if (rc <= 0) {
    pthread_mutex_destroy(&token->mutex);
    free(token);
  }
}

void sg_cancel_token_cancel(SgCancelToken *token) {
  if (!token) return;
  pthread_mutex_lock(&token->mutex);
  token->cancelled = true;
  SgCancelCallbackFn cb = token->callback;
  void *ud = token->user_data;
  pthread_mutex_unlock(&token->mutex);
  if (cb) cb(ud);
}

bool sg_cancel_token_is_cancelled(SgCancelToken *token) {
  if (!token) return false;
  pthread_mutex_lock(&token->mutex);
  bool c = token->cancelled;
  pthread_mutex_unlock(&token->mutex);
  return c;
}

void sg_cancel_token_set_callback(SgCancelToken *token, SgCancelCallbackFn cb, void *user_data) {
  if (!token) return;
  pthread_mutex_lock(&token->mutex);
  token->callback = cb;
  token->user_data = user_data;
  bool already = token->cancelled;
  pthread_mutex_unlock(&token->mutex);
  if (already && cb) cb(user_data);
}

void sg_http_response_free(SgHttpResponse *resp) {
  if (!resp) return;
  free(resp->content_type);
  sg_buffer_free(&resp->body);
  memset(resp, 0, sizeof(*resp));
}
