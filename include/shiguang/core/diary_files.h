#ifndef SHIGUANG_CORE_DIARY_FILES_H
#define SHIGUANG_CORE_DIARY_FILES_H

#include "shiguang/core/error.h"
#include "shiguang/core/markdown.h"
#include "shiguang/core/util.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SG_DIARY_IO_CONCURRENCY 12
#define SG_MAX_DIARY_CONTENT_BYTES (2u * 1024u * 1024u)
#define SG_MAX_DIARY_IMAGE_BYTES (12u * 1024u * 1024u)
#define SG_MAX_SEARCH_CACHE_BYTES (64u * 1024u * 1024u)

typedef struct SgDiaryImageEntry {
  char date[11];
  SgMdImage *images;
  size_t image_count;
} SgDiaryImageEntry;

typedef struct SgSearchTextCache SgSearchTextCache;

bool sg_is_valid_diary_date(const char *value);
char *sg_diary_entry_path(const char *diary_root, const char *date, SgError *err);
bool sg_list_diary_dates(const char *diary_root, bool create_dir, bool descending,
                         SgStringList *out_dates, SgError *err);
bool sg_write_file_atomically(const char *target_path, const void *content, size_t len,
                              SgError *err);
bool sg_resolve_diary_image_path(const char *diary_root, const char *date, const char *source,
                                 char **out_target, const char **out_mime);
const char *sg_diary_image_mime_type(const char *ext);
void sg_diary_supported_image_extensions(SgStringList *out_exts);

bool sg_list_diary_image_entries(const char *diary_root, const SgStringList *dates,
                                 SgDiaryImageEntry **out_entries, size_t *out_count,
                                 SgError *err);
void sg_diary_image_entries_free(SgDiaryImageEntry *entries, size_t count);

SgSearchTextCache *sg_search_cache_new(size_t maximum_bytes);
void sg_search_cache_free(SgSearchTextCache *cache);
char *sg_search_cache_get(SgSearchTextCache *cache, const char *key);
bool sg_search_cache_set(SgSearchTextCache *cache, const char *key, const char *text);
bool sg_search_cache_delete(SgSearchTextCache *cache, const char *key);
void sg_search_cache_clear(SgSearchTextCache *cache);
void sg_search_cache_prune(SgSearchTextCache *cache, const SgStringList *available_keys);

#ifdef __cplusplus
}
#endif

#endif
