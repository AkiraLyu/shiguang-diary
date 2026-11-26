#include "shiguang/core/diary_files.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

bool sg_is_valid_diary_date(const char *value) {
  if (!value || strlen(value) != 10) return false;
  for (int i = 0; i < 10; i++) {
    if (i == 4 || i == 7) {
      if (value[i] != '-') return false;
    } else if (!isdigit((unsigned char)value[i])) {
      return false;
    }
  }
  int year = atoi(value);
  int month = atoi(value + 5);
  int day = atoi(value + 8);
  if (month < 1 || month > 12) return false;
  int max_day = sg_days_in_month(year, month);
  return day >= 1 && day <= max_day;
}

char *sg_diary_entry_path(const char *diary_root, const char *date, SgError *err) {
  if (!diary_root || !diary_root[0]) {
    sg_error_set(err, EINVAL, "日记目录无效");
    return NULL;
  }
  if (!sg_is_valid_diary_date(date)) {
    sg_error_set(err, EINVAL, "日期无效");
    return NULL;
  }
  char year[5];
  memcpy(year, date, 4);
  year[4] = '\0';
  char filename[16];
  snprintf(filename, sizeof(filename), "%s.md", date);
  return sg_path_join3(diary_root, year, filename);
}

static bool is_four_digit_year(const char *name) {
  if (!name || strlen(name) != 4) return false;
  for (int i = 0; i < 4; i++) {
    if (!isdigit((unsigned char)name[i])) return false;
  }
  return true;
}

static bool dir_entry_is_dir(const char *parent, const struct dirent *ent) {
  if (ent->d_type == DT_DIR) return true;
  if (ent->d_type != DT_UNKNOWN && ent->d_type != DT_LNK) return false;
  char *full = sg_path_join(parent, ent->d_name);
  struct stat st;
  bool res = (stat(full, &st) == 0 && S_ISDIR(st.st_mode));
  free(full);
  return res;
}

static bool dir_entry_is_reg(const char *parent, const struct dirent *ent) {
  if (ent->d_type == DT_REG) return true;
  if (ent->d_type != DT_UNKNOWN && ent->d_type != DT_LNK) return false;
  char *full = sg_path_join(parent, ent->d_name);
  struct stat st;
  bool res = (stat(full, &st) == 0 && S_ISREG(st.st_mode));
  free(full);
  return res;
}

bool sg_list_diary_dates(const char *diary_root, bool create_dir, bool descending,
                         SgStringList *out_dates, SgError *err) {
  sg_string_list_init(out_dates);
  if (!diary_root || !diary_root[0]) {
    sg_error_set(err, EINVAL, "日记目录无效");
    return false;
  }
  if (create_dir && !sg_mkdir_p(diary_root, err)) return false;

  DIR *root_dir = opendir(diary_root);
  if (!root_dir) {
    if (errno == ENOENT && !create_dir) return true;
    sg_error_set_errno(err, errno, "无法打开日记目录");
    return false;
  }

  struct dirent *yent;
  while ((yent = readdir(root_dir)) != NULL) {
    if (!is_four_digit_year(yent->d_name)) continue;
    if (!dir_entry_is_dir(diary_root, yent)) continue;

    char *year_path = sg_path_join(diary_root, yent->d_name);
    DIR *ydir = opendir(year_path);
    if (!ydir) {
      free(year_path);
      continue;
    }
    struct dirent *fent;
    while ((fent = readdir(ydir)) != NULL) {
      size_t nlen = strlen(fent->d_name);
      if (nlen != 13 || strcmp(fent->d_name + 10, ".md") != 0) continue;
      if (strncmp(fent->d_name, yent->d_name, 4) != 0 || fent->d_name[4] != '-') continue;
      if (!dir_entry_is_reg(year_path, fent)) continue;
      char date[11];
      memcpy(date, fent->d_name, 10);
      date[10] = '\0';
      if (sg_is_valid_diary_date(date)) sg_string_list_push(out_dates, date);
    }
    closedir(ydir);
    free(year_path);
  }
  closedir(root_dir);
  sg_string_list_sort(out_dates, descending);
  return true;
}

bool sg_write_file_atomically(const char *target_path, const void *content, size_t len,
                              SgError *err) {
  if (!target_path || !target_path[0]) {
    sg_error_set(err, EINVAL, "目标路径无效");
    return false;
  }
  char *dir = sg_path_dirname(target_path);
  if (!sg_mkdir_p(dir, err)) {
    free(dir);
    return false;
  }
  char uuid[37];
  if (!sg_uuid_v4(uuid)) {
    free(dir);
    sg_error_set(err, EIO, "生成临时文件名失败");
    return false;
  }
  char *tmp = sg_sprintf("%s/.%ld.%s.tmp", dir, (long)getpid(), uuid);
  free(dir);

  int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0644);
  if (fd < 0) {
    sg_error_set_errno(err, errno, "创建临时文件失败");
    free(tmp);
    return false;
  }
  const uint8_t *bytes = (const uint8_t *)(content ? content : "");
  size_t written = 0;
  while (written < len) {
    ssize_t n = write(fd, bytes + written, len - written);
    if (n < 0) {
      if (errno == EINTR) continue;
      int e = errno;
      close(fd);
      unlink(tmp);
      free(tmp);
      sg_error_set_errno(err, e, "写入文件失败");
      return false;
    }
    written += (size_t)n;
  }
  if (fsync(fd) != 0) {
    /* Non-fatal on filesystems without fsync, but check real I/O errors */
    if (errno == EIO) {
      int e = errno;
      close(fd);
      unlink(tmp);
      free(tmp);
      sg_error_set_errno(err, e, "同步文件到磁盘失败");
      return false;
    }
  }
  if (close(fd) != 0) {
    int e = errno;
    unlink(tmp);
    free(tmp);
    sg_error_set_errno(err, e, "关闭文件失败");
    return false;
  }
  if (rename(tmp, target_path) != 0) {
    int e = errno;
    unlink(tmp);
    free(tmp);
    sg_error_set_errno(err, e, "重命名文件失败");
    return false;
  }
  free(tmp);
  return true;
}

const char *sg_diary_image_mime_type(const char *ext) {
  if (!ext) return NULL;
  if (strcasecmp(ext, ".png") == 0) return "image/png";
  if (strcasecmp(ext, ".jpg") == 0 || strcasecmp(ext, ".jpeg") == 0) return "image/jpeg";
  if (strcasecmp(ext, ".gif") == 0) return "image/gif";
  if (strcasecmp(ext, ".webp") == 0) return "image/webp";
  if (strcasecmp(ext, ".avif") == 0) return "image/avif";
  return NULL;
}

void sg_diary_supported_image_extensions(SgStringList *out_exts) {
  sg_string_list_init(out_exts);
  const char *exts[] = {"png", "jpg", "jpeg", "gif", "webp", "avif"};
  for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
    sg_string_list_push(out_exts, exts[i]);
  }
}

static char *normalize_lexical_path(const char *raw_abs) {
  if (!raw_abs || raw_abs[0] != '/') return NULL;
  SgStringList segs;
  sg_string_list_init(&segs);
  const char *p = raw_abs;
  while (*p) {
    while (*p == '/') p++;
    if (!*p) break;
    const char *end = strchr(p, '/');
    size_t len = end ? (size_t)(end - p) : strlen(p);
    if (len == 1 && p[0] == '.') {
      /* skip */
    } else if (len == 2 && p[0] == '.' && p[1] == '.') {
      if (segs.count > 0) {
        free(segs.items[--segs.count]);
      }
    } else {
      sg_string_list_push_take(&segs, sg_strndup(p, len));
    }
    p += len;
  }
  SgBuffer out;
  sg_buffer_init(&out);
  if (segs.count == 0) {
    sg_buffer_append_char(&out, '/');
  } else {
    for (size_t i = 0; i < segs.count; i++) {
      sg_buffer_append_char(&out, '/');
      sg_buffer_append_str(&out, segs.items[i]);
    }
  }
  sg_string_list_free(&segs);
  return (char *)out.data;
}

static char *resolve_absolute_lexical(const char *path) {
  if (!path || !path[0]) return NULL;
  if (path[0] == '/') return normalize_lexical_path(path);
  char cwd[PATH_MAX];
  if (!getcwd(cwd, sizeof(cwd))) return NULL;
  char *joined = sg_path_join(cwd, path);
  char *norm = normalize_lexical_path(joined);
  free(joined);
  return norm;
}

static bool path_is_inside_root(const char *root, const char *target) {
  size_t rlen = strlen(root);
  if (strcmp(root, target) == 0) return true;
  if (strncmp(target, root, rlen) != 0) return false;
  return (rlen == 1 && root[0] == '/') || target[rlen] == '/';
}

static bool has_uri_scheme_or_backslash(const char *s) {
  if (!s || !s[0]) return true;
  if (strchr(s, '\\') != NULL) return true;
  if (isalpha((unsigned char)s[0])) {
    size_t i = 1;
    while (isalpha((unsigned char)s[i])) i++;
    if (s[i] == ':') return true;
  }
  return false;
}

bool sg_resolve_diary_image_path(const char *diary_root, const char *date, const char *source,
                                 char **out_target, const char **out_mime) {
  if (!diary_root || !diary_root[0] || !sg_is_valid_diary_date(date)) return false;
  if (has_uri_scheme_or_backslash(source)) return false;

  /* Strip #fragment and ?query */
  size_t prefix_len = strcspn(source, "#?");
  char *encoded_rel = sg_strndup(source, prefix_len);
  char *relative = NULL;
  bool decoded_ok = sg_url_decode_component(encoded_rel, &relative);
  free(encoded_rel);
  if (!decoded_ok || !relative || !relative[0] || strchr(relative, '\\') != NULL) {
    free(relative);
    return false;
  }

  char *norm_root = resolve_absolute_lexical(diary_root);
  if (!norm_root) {
    free(relative);
    return false;
  }
  char year[5];
  memcpy(year, date, 4);
  year[4] = '\0';
  char *entry_dir = sg_path_join(norm_root, year);
  char *combined = relative[0] == '/' ? sg_strdup(relative) : sg_path_join(entry_dir, relative);
  char *target = normalize_lexical_path(combined);
  free(combined);
  free(entry_dir);
  free(relative);

  if (!target || !path_is_inside_root(norm_root, target)) {
    free(norm_root);
    free(target);
    return false;
  }

  /* Verify symlink containment if root exists on disk */
  char *real_root = realpath(norm_root, NULL);
  if (real_root) {
    char *probe = sg_strdup(target);
    char *real_target = NULL;
    while (probe && probe[0]) {
      real_target = realpath(probe, NULL);
      if (real_target) break;
      char *parent = sg_path_dirname(probe);
      if (strcmp(parent, probe) == 0) {
        free(parent);
        break;
      }
      free(probe);
      probe = parent;
    }
    free(probe);
    if (real_target && !path_is_inside_root(real_root, real_target)) {
      free(real_target);
      free(real_root);
      free(norm_root);
      free(target);
      return false;
    }
    free(real_target);
    free(real_root);
  }
  free(norm_root);

  const char *mime = sg_diary_image_mime_type(sg_path_extname(target));
  if (!mime) {
    free(target);
    return false;
  }
  if (out_target) *out_target = target;
  else free(target);
  if (out_mime) *out_mime = mime;
  return true;
}

/* --- Image listing --- */

typedef struct ImageListWorkerCtx {
  const char *diary_root;
  const SgStringList *dates;
  size_t next_index;
  pthread_mutex_t mutex;
  SgDiaryImageEntry *results;
  bool failed;
  SgError err;
} ImageListWorkerCtx;

static void *image_list_worker(void *arg) {
  ImageListWorkerCtx *ctx = arg;
  for (;;) {
    pthread_mutex_lock(&ctx->mutex);
    if (ctx->failed || ctx->next_index >= ctx->dates->count) {
      pthread_mutex_unlock(&ctx->mutex);
      break;
    }
    size_t idx = ctx->next_index++;
    pthread_mutex_unlock(&ctx->mutex);

    const char *date = ctx->dates->items[idx];
    SgError local_err;
    sg_error_clear(&local_err);
    char *path = sg_diary_entry_path(ctx->diary_root, date, &local_err);
    if (!path) {
      pthread_mutex_lock(&ctx->mutex);
      if (!ctx->failed) {
        ctx->failed = true;
        ctx->err = local_err;
      }
      pthread_mutex_unlock(&ctx->mutex);
      break;
    }
    char *content = NULL;
    if (!sg_read_text_file(path, SG_MAX_DIARY_CONTENT_BYTES, &content, &local_err)) {
      free(path);
      if (local_err.is_enoent) continue;
      pthread_mutex_lock(&ctx->mutex);
      if (!ctx->failed) {
        ctx->failed = true;
        ctx->err = local_err;
      }
      pthread_mutex_unlock(&ctx->mutex);
      break;
    }
    free(path);

    SgMdImage *imgs = NULL;
    size_t img_count = 0;
    sg_markdown_extract_images(content, &imgs, &img_count);
    free(content);
    if (img_count > 0) {
      snprintf(ctx->results[idx].date, sizeof(ctx->results[idx].date), "%s", date);
      ctx->results[idx].images = imgs;
      ctx->results[idx].image_count = img_count;
    } else {
      sg_md_image_list_free(imgs, img_count);
    }
  }
  return NULL;
}

bool sg_list_diary_image_entries(const char *diary_root, const SgStringList *dates,
                                 SgDiaryImageEntry **out_entries, size_t *out_count,
                                 SgError *err) {
  *out_entries = NULL;
  *out_count = 0;
  if (!dates || dates->count == 0) return true;

  ImageListWorkerCtx ctx = {
    .diary_root = diary_root,
    .dates = dates,
    .next_index = 0,
    .mutex = PTHREAD_MUTEX_INITIALIZER,
    .results = sg_calloc(dates->count, sizeof(SgDiaryImageEntry)),
    .failed = false,
  };
  sg_error_clear(&ctx.err);

  size_t nthreads = dates->count < SG_DIARY_IO_CONCURRENCY ? dates->count : SG_DIARY_IO_CONCURRENCY;
  if (nthreads <= 1) {
    image_list_worker(&ctx);
  } else {
    pthread_t *threads = sg_calloc(nthreads, sizeof(pthread_t));
    for (size_t i = 0; i < nthreads; i++) pthread_create(&threads[i], NULL, image_list_worker, &ctx);
    for (size_t i = 0; i < nthreads; i++) pthread_join(threads[i], NULL);
    free(threads);
  }
  pthread_mutex_destroy(&ctx.mutex);

  if (ctx.failed) {
    if (err) *err = ctx.err;
    sg_diary_image_entries_free(ctx.results, dates->count);
    return false;
  }

  size_t non_empty = 0;
  for (size_t i = 0; i < dates->count; i++) {
    if (ctx.results[i].image_count > 0) non_empty++;
  }
  if (non_empty == 0) {
    free(ctx.results);
    return true;
  }
  SgDiaryImageEntry *compact = sg_calloc(non_empty, sizeof(SgDiaryImageEntry));
  size_t pos = 0;
  for (size_t i = 0; i < dates->count; i++) {
    if (ctx.results[i].image_count > 0) compact[pos++] = ctx.results[i];
  }
  free(ctx.results);
  *out_entries = compact;
  *out_count = non_empty;
  return true;
}

void sg_diary_image_entries_free(SgDiaryImageEntry *entries, size_t count) {
  if (!entries) return;
  for (size_t i = 0; i < count; i++) {
    sg_md_image_list_free(entries[i].images, entries[i].image_count);
  }
  free(entries);
}

/* --- LRU SearchTextCache --- */

typedef struct CacheNode {
  char *key;
  char *text;
  size_t size;
  struct CacheNode *prev;
  struct CacheNode *next;
  struct CacheNode *hash_next;
} CacheNode;

struct SgSearchTextCache {
  size_t max_bytes;
  size_t byte_size;
  size_t bucket_count;
  CacheNode **buckets;
  CacheNode *head; /* LRU */
  CacheNode *tail; /* MRU */
  pthread_mutex_t mutex;
};

static size_t fnv1a(const char *s) {
  size_t h = 14695981039346656037ULL;
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    h ^= *p;
    h *= 1099511628211ULL;
  }
  return h;
}

SgSearchTextCache *sg_search_cache_new(size_t maximum_bytes) {
  if (maximum_bytes == 0) maximum_bytes = SG_MAX_SEARCH_CACHE_BYTES;
  SgSearchTextCache *cache = sg_calloc(1, sizeof(*cache));
  cache->max_bytes = maximum_bytes;
  cache->bucket_count = 4096;
  cache->buckets = sg_calloc(cache->bucket_count, sizeof(CacheNode *));
  pthread_mutex_init(&cache->mutex, NULL);
  return cache;
}

static void unlink_list(SgSearchTextCache *c, CacheNode *n) {
  if (n->prev) n->prev->next = n->next;
  else c->head = n->next;
  if (n->next) n->next->prev = n->prev;
  else c->tail = n->prev;
  n->prev = NULL;
  n->next = NULL;
}

static void append_mru(SgSearchTextCache *c, CacheNode *n) {
  n->prev = c->tail;
  n->next = NULL;
  if (c->tail) c->tail->next = n;
  else c->head = n;
  c->tail = n;
}

static CacheNode *find_node(SgSearchTextCache *c, const char *key, size_t *out_bucket) {
  size_t b = fnv1a(key) & (c->bucket_count - 1);
  if (out_bucket) *out_bucket = b;
  for (CacheNode *n = c->buckets[b]; n; n = n->hash_next) {
    if (strcmp(n->key, key) == 0) return n;
  }
  return NULL;
}

static bool delete_locked(SgSearchTextCache *c, const char *key) {
  size_t b = 0;
  CacheNode *prev_hash = NULL;
  b = fnv1a(key) & (c->bucket_count - 1);
  for (CacheNode *n = c->buckets[b]; n; prev_hash = n, n = n->hash_next) {
    if (strcmp(n->key, key) == 0) {
      if (prev_hash) prev_hash->hash_next = n->hash_next;
      else c->buckets[b] = n->hash_next;
      unlink_list(c, n);
      c->byte_size -= n->size;
      free(n->key);
      free(n->text);
      free(n);
      return true;
    }
  }
  return false;
}

static void clear_locked(SgSearchTextCache *c) {
  CacheNode *cur = c->head;
  while (cur) {
    CacheNode *next = cur->next;
    free(cur->key);
    free(cur->text);
    free(cur);
    cur = next;
  }
  memset(c->buckets, 0, c->bucket_count * sizeof(CacheNode *));
  c->head = NULL;
  c->tail = NULL;
  c->byte_size = 0;
}

void sg_search_cache_free(SgSearchTextCache *cache) {
  if (!cache) return;
  pthread_mutex_lock(&cache->mutex);
  clear_locked(cache);
  pthread_mutex_unlock(&cache->mutex);
  pthread_mutex_destroy(&cache->mutex);
  free(cache->buckets);
  free(cache);
}

char *sg_search_cache_get(SgSearchTextCache *cache, const char *key) {
  if (!cache || !key) return NULL;
  pthread_mutex_lock(&cache->mutex);
  CacheNode *n = find_node(cache, key, NULL);
  if (!n) {
    pthread_mutex_unlock(&cache->mutex);
    return NULL;
  }
  unlink_list(cache, n);
  append_mru(cache, n);
  char *copy = sg_strdup(n->text);
  pthread_mutex_unlock(&cache->mutex);
  return copy;
}

bool sg_search_cache_set(SgSearchTextCache *cache, const char *key, const char *text) {
  if (!cache || !key) return false;
  if (!text) text = "";
  size_t size = strlen(text);
  pthread_mutex_lock(&cache->mutex);
  delete_locked(cache, key);
  if (size > cache->max_bytes) {
    pthread_mutex_unlock(&cache->mutex);
    return false;
  }
  while (cache->byte_size + size > cache->max_bytes && cache->head) {
    char *victim_key = sg_strdup(cache->head->key);
    delete_locked(cache, victim_key);
    free(victim_key);
  }
  size_t b = fnv1a(key) & (cache->bucket_count - 1);
  CacheNode *n = sg_calloc(1, sizeof(*n));
  n->key = sg_strdup(key);
  n->text = sg_strdup(text);
  n->size = size;
  n->hash_next = cache->buckets[b];
  cache->buckets[b] = n;
  append_mru(cache, n);
  cache->byte_size += size;
  pthread_mutex_unlock(&cache->mutex);
  return true;
}

bool sg_search_cache_delete(SgSearchTextCache *cache, const char *key) {
  if (!cache || !key) return false;
  pthread_mutex_lock(&cache->mutex);
  bool removed = delete_locked(cache, key);
  pthread_mutex_unlock(&cache->mutex);
  return removed;
}

void sg_search_cache_clear(SgSearchTextCache *cache) {
  if (!cache) return;
  pthread_mutex_lock(&cache->mutex);
  clear_locked(cache);
  pthread_mutex_unlock(&cache->mutex);
}

void sg_search_cache_prune(SgSearchTextCache *cache, const SgStringList *available_keys) {
  if (!cache) return;
  pthread_mutex_lock(&cache->mutex);
  CacheNode *cur = cache->head;
  while (cur) {
    CacheNode *next = cur->next;
    if (!available_keys || !sg_string_list_contains(available_keys, cur->key)) {
      char *victim = sg_strdup(cur->key);
      delete_locked(cache, victim);
      free(victim);
    }
    cur = next;
  }
  pthread_mutex_unlock(&cache->mutex);
}
