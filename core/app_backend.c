#include "shiguang/core/app_backend.h"
#include "shiguang/core/util.h"
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

struct SgBackend {
  SgPlatform platform;
  char *config_path;
  char startup_password_store[32];

  pthread_mutex_t state_mutex;
  pthread_mutex_t trash_mutex;
  pthread_mutex_t location_mutex;

  SgAppConfig config;
  char *diary_root;
  uint64_t diary_generation;

  SgSearchTextCache *search_cache;
  SgAnalysisService *analysis_service;
  SgLocationStore *location_store;
  char *location_store_error;

  SgAnalysisProgressFn on_progress;
  void *progress_user_data;
};

static bool require_root_locked(SgBackend *b, char **out_root, SgError *err) {
  if (!b->diary_root || !b->diary_root[0]) {
    sg_error_set(err, EINVAL, "请先选择日记目录");
    return false;
  }
  *out_root = sg_strdup(b->diary_root);
  return true;
}

static void replace_location_store_locked(SgBackend *b, const char *root) {
  if (b->location_store) {
    sg_location_store_close(b->location_store);
    b->location_store = NULL;
  }
  free(b->location_store_error);
  b->location_store_error = NULL;
  if (!root || !root[0]) return;
  char *db_path = sg_location_database_path(root);
  bool exists = sg_file_exists(db_path);
  free(db_path);
  if (!exists) return;
  SgError err;
  sg_error_clear(&err);
  b->location_store = sg_location_store_open(root, false, &err);
  if (!b->location_store) {
    b->location_store_error = sg_strdup(err.message);
  }
}

static SgLocationStore *optional_location_store_locked(SgBackend *b, const char *root) {
  if (b->location_store) return b->location_store;
  if (!root || !root[0]) return NULL;
  char *db_path = sg_location_database_path(root);
  bool exists = sg_file_exists(db_path);
  free(db_path);
  if (!exists) return NULL;
  SgError err;
  sg_error_clear(&err);
  b->location_store = sg_location_store_open(root, false, &err);
  free(b->location_store_error);
  b->location_store_error = b->location_store ? NULL : sg_strdup(err.message);
  return b->location_store;
}

static SgLocationStore *require_location_store_locked(SgBackend *b, const char *root, SgError *err) {
  if (b->location_store) return b->location_store;
  b->location_store = sg_location_store_open(root, true, err);
  free(b->location_store_error);
  b->location_store_error = b->location_store ? NULL : sg_strdup(err->message);
  return b->location_store;
}

SgBackend *sg_backend_new(SgPlatform platform, SgAnalysisProgressFn on_progress,
                          void *progress_user_data, SgError *err) {
  SgBackend *b = sg_calloc(1, sizeof(*b));
  b->platform = platform;
  pthread_mutex_init(&b->state_mutex, NULL);
  pthread_mutex_init(&b->trash_mutex, NULL);
  pthread_mutex_init(&b->location_mutex, NULL);
  sg_app_config_init_defaults(&b->config);
  b->search_cache = sg_search_cache_new(SG_MAX_SEARCH_CACHE_BYTES);
  b->on_progress = on_progress;
  b->progress_user_data = progress_user_data;

  char *cfg_dir = platform.get_config_dir ? platform.get_config_dir(platform.config_dir_user_data) : sg_strdup(".");
  b->config_path = sg_path_join(cfg_dir, "config.json");
  free(cfg_dir);

  SgError load_err;
  sg_error_clear(&load_err);
  if (!sg_config_load(b->config_path, &b->config, &load_err)) {
    if (err) *err = load_err;
    sg_app_config_init_defaults(&b->config);
  }
  snprintf(b->startup_password_store, sizeof(b->startup_password_store), "%s",
           b->config.password_store);
  bool migrated = false;
  sg_config_migrate_legacy_key(&b->config, &b->platform.keyring, b->config_path, &migrated);

  if (b->config.diary_root && b->config.diary_root[0]) {
    b->diary_root = sg_strdup(b->config.diary_root);
    b->analysis_service = sg_analysis_service_new(b->diary_root, on_progress, progress_user_data);
    replace_location_store_locked(b, b->diary_root);
  }
  return b;
}

void sg_backend_free(SgBackend *backend) {
  if (!backend) return;
  sg_analysis_service_close(backend->analysis_service);
  sg_location_store_close(backend->location_store);
  sg_search_cache_free(backend->search_cache);
  sg_app_config_free(&backend->config);
  free(backend->diary_root);
  free(backend->config_path);
  free(backend->location_store_error);
  pthread_mutex_destroy(&backend->state_mutex);
  pthread_mutex_destroy(&backend->trash_mutex);
  pthread_mutex_destroy(&backend->location_mutex);
  free(backend);
}

bool sg_backend_has_directory(SgBackend *b) {
  pthread_mutex_lock(&b->state_mutex);
  bool has = b->diary_root && b->diary_root[0];
  pthread_mutex_unlock(&b->state_mutex);
  return has;
}

char *sg_backend_get_directory(SgBackend *b) {
  pthread_mutex_lock(&b->state_mutex);
  char *d = b->diary_root ? sg_strdup(b->diary_root) : NULL;
  pthread_mutex_unlock(&b->state_mutex);
  return d;
}

uint64_t sg_backend_diary_generation(SgBackend *b) {
  pthread_mutex_lock(&b->state_mutex);
  uint64_t gen = b->diary_generation;
  pthread_mutex_unlock(&b->state_mutex);
  return gen;
}

bool sg_backend_set_directory(SgBackend *b, const char *path, bool *out_created, SgError *err) {
  if (out_created) *out_created = false;
  if (!path || !path[0]) {
    sg_error_set(err, EINVAL, "日记目录无效");
    return false;
  }
  bool existed = sg_file_exists(path);
  if (!sg_mkdir_p(path, err)) return false;
  if (out_created) *out_created = !existed;

  pthread_mutex_lock(&b->state_mutex);
  free(b->diary_root);
  b->diary_root = sg_strdup(path);
  b->diary_generation++;
  sg_search_cache_clear(b->search_cache);

  SgAnalysisService *prev_svc = b->analysis_service;
  b->analysis_service = sg_analysis_service_new(b->diary_root, b->on_progress, b->progress_user_data);

  free(b->config.diary_root);
  b->config.diary_root = sg_strdup(path);
  SgAppConfig snap = b->config;
  snap.diary_root = sg_strdup(b->config.diary_root);
  snap.amap_key_encrypted = b->config.amap_key_encrypted ? sg_strdup(b->config.amap_key_encrypted) : NULL;
  snap.amap_key_legacy = b->config.amap_key_legacy ? sg_strdup(b->config.amap_key_legacy) : NULL;
  pthread_mutex_unlock(&b->state_mutex);

  if (prev_svc) sg_analysis_service_close(prev_svc);

  pthread_mutex_lock(&b->location_mutex);
  replace_location_store_locked(b, path);
  pthread_mutex_unlock(&b->location_mutex);

  bool ok = sg_config_save(b->config_path, &snap, err);
  sg_app_config_free(&snap);
  return ok;
}

SgPublicConfig sg_backend_get_public_config(SgBackend *b) {
  pthread_mutex_lock(&b->state_mutex);
  SgPublicConfig pub = sg_config_to_public(&b->config, &b->platform.keyring,
                                           b->startup_password_store);
  pthread_mutex_unlock(&b->state_mutex);
  return pub;
}

SgWindowState sg_backend_get_window_state(SgBackend *b) {
  pthread_mutex_lock(&b->state_mutex);
  SgWindowState ws = b->config.window_state;
  pthread_mutex_unlock(&b->state_mutex);
  return ws;
}

bool sg_backend_set_window_state(SgBackend *b, const SgWindowState *state, SgError *err) {
  if (!state) return true;
  pthread_mutex_lock(&b->state_mutex);
  if (sg_same_window_state(&b->config.window_state, state)) {
    pthread_mutex_unlock(&b->state_mutex);
    return true;
  }
  b->config.window_state = *state;
  bool ok = sg_config_save(b->config_path, &b->config, err);
  pthread_mutex_unlock(&b->state_mutex);
  return ok;
}

bool sg_backend_update_config(SgBackend *b, const SgConfigPatch *patch,
                              SgPublicConfig *out_public, SgError *err) {
  pthread_mutex_lock(&b->state_mutex);
  bool ok = sg_config_apply_patch(&b->config, &b->platform.keyring,
                                  b->startup_password_store, patch, err);
  if (ok) ok = sg_config_save(b->config_path, &b->config, err);
  if (ok && out_public) {
    *out_public = sg_config_to_public(&b->config, &b->platform.keyring,
                                      b->startup_password_store);
  }
  pthread_mutex_unlock(&b->state_mutex);
  return ok;
}

bool sg_backend_list_entries(SgBackend *b, char **out_root,
                             SgEntrySummary **out_entries, size_t *out_count, SgError *err) {
  if (out_root) *out_root = NULL;
  *out_entries = NULL;
  *out_count = 0;

  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) return false;

  SgStringList dates;
  if (!sg_list_diary_dates(root, true, true, &dates, err)) {
    free(root);
    return false;
  }
  sg_search_cache_prune(b->search_cache, &dates);

  SgDatedLocation *locs = NULL;
  size_t loc_count = 0;
  pthread_mutex_lock(&b->location_mutex);
  SgLocationStore *lstore = optional_location_store_locked(b, root);
  if (lstore) {
    SgError lerr;
    sg_error_clear(&lerr);
    sg_location_store_list(lstore, &locs, &loc_count, &lerr);
  }
  pthread_mutex_unlock(&b->location_mutex);

  size_t entry_count = dates.count;
  SgEntrySummary *entries = entry_count ? sg_calloc(entry_count, sizeof(SgEntrySummary)) : NULL;
  for (size_t i = 0; i < entry_count; i++) {
    snprintf(entries[i].date, sizeof(entries[i].date), "%s", dates.items[i]);
    for (size_t k = 0; k < loc_count; k++) {
      if (strcmp(locs[k].date, dates.items[i]) == 0) {
        entries[i].has_saved_location = true;
        entries[i].saved_location = locs[k].location;
        break;
      }
    }
  }
  free(locs);
  sg_string_list_free(&dates);

  if (out_root) *out_root = root;
  else free(root);
  *out_entries = entries;
  *out_count = entry_count;
  return true;
}

bool sg_backend_list_images(SgBackend *b, SgDiaryImageEntry **out_entries,
                            size_t *out_count, SgError *err) {
  *out_entries = NULL;
  *out_count = 0;
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) return false;

  SgStringList dates;
  if (!sg_list_diary_dates(root, true, true, &dates, err)) {
    free(root);
    return false;
  }
  bool ok = sg_list_diary_image_entries(root, &dates, out_entries, out_count, err);
  sg_string_list_free(&dates);
  free(root);
  return ok;
}

bool sg_backend_read_entry(SgBackend *b, const char *date,
                           SgReadEntryResult *out_entry, SgError *err) {
  memset(out_entry, 0, sizeof(*out_entry));
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) return false;

  char *path = sg_diary_entry_path(root, date, err);
  if (!path) {
    free(root);
    return false;
  }
  char *content = NULL;
  if (!sg_read_text_file(path, SG_MAX_DIARY_CONTENT_BYTES, &content, err)) {
    free(path);
    free(root);
    return false;
  }
  free(path);

  char *raw_search = sg_sprintf("%s\n%s", date, content);
  char *lower_search = sg_utf8_to_lower_zh(raw_search);
  sg_search_cache_set(b->search_cache, date, lower_search);
  free(lower_search);
  free(raw_search);

  SgSavedLocation saved_loc = {0};
  bool found_loc = false;
  pthread_mutex_lock(&b->location_mutex);
  SgLocationStore *lstore = optional_location_store_locked(b, root);
  if (lstore) {
    SgError lerr;
    sg_error_clear(&lerr);
    sg_location_store_get(lstore, date, &found_loc, &saved_loc, &lerr);
  }
  pthread_mutex_unlock(&b->location_mutex);
  free(root);

  SgLocationMetadata meta = sg_extract_location_metadata(content);
  bool matches = found_loc && sg_location_matches_source(&saved_loc, &meta);
  sg_location_metadata_free(&meta);

  snprintf(out_entry->date, sizeof(out_entry->date), "%s", date);
  out_entry->content = content;
  out_entry->has_saved_location = matches;
  if (matches) out_entry->saved_location = saved_loc;
  return true;
}

bool sg_backend_resolve_image(SgBackend *b, const char *date, const char *source,
                              char **out_target, const char **out_mime, SgError *err) {
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) return false;

  char *target = NULL;
  const char *mime = NULL;
  if (!sg_resolve_diary_image_path(root, date, source, &target, &mime)) {
    free(root);
    sg_error_set(err, EINVAL, "图片路径无效或格式不受支持");
    return false;
  }
  free(root);
  struct stat st;
  if (stat(target, &st) != 0 || !S_ISREG(st.st_mode) || (size_t)st.st_size > SG_MAX_DIARY_IMAGE_BYTES) {
    free(target);
    sg_error_set(err, EFBIG, "图片不能超过 12 MB");
    return false;
  }
  if (out_target) *out_target = target;
  else free(target);
  if (out_mime) *out_mime = mime;
  return true;
}

bool sg_backend_write_entry(SgBackend *b, const char *date, const char *content,
                            bool update_location, const SgSavedLocation *saved_location,
                            SgWriteEntryResult *out_res, SgError *err) {
  if (out_res) memset(out_res, 0, sizeof(*out_res));
  if (!content) {
    sg_error_set(err, EINVAL, "日记内容无效");
    return false;
  }
  size_t clen = strlen(content);
  if (clen > SG_MAX_DIARY_CONTENT_BYTES) {
    sg_error_set(err, EFBIG, "日记内容不能超过 2 MB");
    return false;
  }

  SgSavedLocation prepared = {0};
  bool has_prepared = (update_location && saved_location != NULL);
  if (has_prepared && !sg_normalize_saved_location(saved_location, &prepared, err)) return false;

  SgLocationMetadata meta = sg_extract_location_metadata(content);
  if (has_prepared && (!meta.source_key || !meta.source_key[0])) {
    sg_location_metadata_free(&meta);
    sg_error_set(err, EINVAL, "请先填写地点文字再保存坐标");
    return false;
  }

  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  SgAnalysisService *asvc = b->analysis_service;
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) {
    sg_location_metadata_free(&meta);
    return false;
  }

  char *target = sg_diary_entry_path(root, date, err);
  if (!target) {
    sg_location_metadata_free(&meta);
    free(root);
    return false;
  }
  if (!sg_write_file_atomically(target, content, clen, err)) {
    free(target);
    sg_location_metadata_free(&meta);
    free(root);
    return false;
  }
  free(target);

  SgSavedLocation persisted = {0};
  bool has_persisted = false;
  pthread_mutex_lock(&b->location_mutex);
  SgLocationStore *existing_store = optional_location_store_locked(b, root);
  if (existing_store) {
    SgError lerr;
    sg_error_clear(&lerr);
    sg_location_store_get(existing_store, date, &has_persisted, &persisted, &lerr);
  }
  if (update_location && !saved_location) {
    if (existing_store) {
      SgError lerr;
      sg_error_clear(&lerr);
      sg_location_store_remove(existing_store, date, NULL, &lerr);
    }
    has_persisted = false;
  } else if (has_prepared) {
    if (!has_persisted
        || !sg_same_saved_location(&persisted, &prepared)
        || !sg_location_matches_source(&persisted, &meta)) {
      SgLocationStore *req_store = require_location_store_locked(b, root, err);
      if (!req_store) {
        pthread_mutex_unlock(&b->location_mutex);
        sg_location_metadata_free(&meta);
        free(root);
        return false;
      }
      SgLocationSaveOptions opts = {
        .source_label = meta.source_label,
        .source_key = meta.source_key,
        .binding_mode = "frontmatter",
        .resolution_method = "editor",
      };
      if (!sg_location_store_save(req_store, date, &prepared, &opts, &persisted, err)) {
        pthread_mutex_unlock(&b->location_mutex);
        sg_location_metadata_free(&meta);
        free(root);
        return false;
      }
      has_persisted = true;
    }
  }
  pthread_mutex_unlock(&b->location_mutex);
  sg_location_metadata_free(&meta);
  free(root);

  char *raw_search = sg_sprintf("%s\n%s", date, content);
  char *lower_search = sg_utf8_to_lower_zh(raw_search);
  sg_search_cache_set(b->search_cache, date, lower_search);
  free(lower_search);
  free(raw_search);

  if (asvc) sg_analysis_service_index_date_async(asvc, date);

  if (out_res) {
    out_res->saved = true;
    out_res->has_saved_location = has_persisted;
    if (has_persisted) out_res->saved_location = persisted;
  }
  return true;
}

bool sg_backend_delete_entry(SgBackend *b, const char *date,
                             SgTrashMoveResult *out_res, SgError *err) {
  if (!sg_is_valid_diary_date(date)) {
    sg_error_set(err, EINVAL, "日期无效");
    return false;
  }
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  SgAnalysisService *asvc = b->analysis_service;
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) return false;

  pthread_mutex_lock(&b->trash_mutex);
  bool ok = sg_move_entry_to_trash(root, date, out_res, err);
  pthread_mutex_unlock(&b->trash_mutex);
  if (!ok) {
    free(root);
    return false;
  }

  pthread_mutex_lock(&b->location_mutex);
  SgLocationStore *lstore = optional_location_store_locked(b, root);
  if (lstore) {
    SgError lerr;
    sg_error_clear(&lerr);
    if (!sg_location_store_move_to_trash(lstore, date, out_res->id, NULL, &lerr)) {
      sg_location_store_remove(lstore, date, NULL, &lerr);
    }
  }
  pthread_mutex_unlock(&b->location_mutex);
  free(root);

  sg_search_cache_delete(b->search_cache, date);
  if (asvc) sg_analysis_service_remove_date_async(asvc, date);
  return true;
}

bool sg_backend_search_entries(SgBackend *b, const char *query,
                               SgStringList *out_dates, SgError *err) {
  sg_string_list_init(out_dates);
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  uint64_t gen = b->diary_generation;
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) return false;

  SgStringList dates;
  if (!sg_list_diary_dates(root, true, true, &dates, err)) {
    free(root);
    return false;
  }

  char *trimmed = sg_strdup(query ? query : "");
  sg_trim_inplace(trimmed);
  char *lower = sg_utf8_to_lower_zh(trimmed);
  char *needle = sg_utf8_truncate_codepoints(lower, 200);
  free(lower);
  free(trimmed);

  if (!needle[0]) {
    free(needle);
    free(root);
    *out_dates = dates;
    return true;
  }

  for (size_t i = 0; i < dates.count; i++) {
    const char *date = dates.items[i];
    char *searchable = sg_search_cache_get(b->search_cache, date);
    if (!searchable) {
      char *path = sg_diary_entry_path(root, date, NULL);
      if (!path) continue;
      char *content = NULL;
      SgError rerr;
      sg_error_clear(&rerr);
      if (!sg_read_text_file(path, SG_MAX_DIARY_CONTENT_BYTES, &content, &rerr)) {
        free(path);
        continue;
      }
      free(path);
      char *raw = sg_sprintf("%s\n%s", date, content);
      free(content);
      searchable = sg_utf8_to_lower_zh(raw);
      free(raw);
      pthread_mutex_lock(&b->state_mutex);
      bool same_gen = (gen == b->diary_generation);
      pthread_mutex_unlock(&b->state_mutex);
      if (same_gen) sg_search_cache_set(b->search_cache, date, searchable);
    }
    if (strstr(searchable, needle) != NULL) {
      sg_string_list_push(out_dates, date);
    }
    free(searchable);
  }
  free(needle);
  sg_string_list_free(&dates);
  free(root);
  return true;
}

bool sg_backend_import_image(SgBackend *b, const char *date, const char *source_path,
                             SgImportedMedia *out_media, SgError *err) {
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) return false;
  bool ok = sg_copy_image_into_diary(root, date, source_path, SG_MAX_DIARY_IMAGE_BYTES, out_media, err);
  free(root);
  return ok;
}

bool sg_backend_list_trash(SgBackend *b, SgTrashEntry **out_entries,
                           size_t *out_count, SgError *err) {
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) return false;
  bool ok = sg_list_trash_entries(root, out_entries, out_count, err);
  free(root);
  return ok;
}

bool sg_backend_restore_trash(SgBackend *b, const char *id,
                              SgTrashRestoreResult *out_res, SgError *err) {
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  SgAnalysisService *asvc = b->analysis_service;
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) return false;

  pthread_mutex_lock(&b->trash_mutex);
  bool ok = sg_restore_trash_entry(root, id, out_res, err);
  pthread_mutex_unlock(&b->trash_mutex);
  if (!ok) {
    free(root);
    return false;
  }

  pthread_mutex_lock(&b->location_mutex);
  SgLocationStore *lstore = optional_location_store_locked(b, root);
  if (lstore) {
    SgError lerr;
    sg_error_clear(&lerr);
    sg_location_store_restore_from_trash(lstore, id, out_res->date, NULL, &lerr);
  }
  pthread_mutex_unlock(&b->location_mutex);
  free(root);

  if (asvc) sg_analysis_service_index_date_async(asvc, out_res->date);
  return true;
}

bool sg_backend_delete_trash(SgBackend *b, const char *id,
                             SgTrashDeleteResult *out_res, SgError *err) {
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) return false;

  pthread_mutex_lock(&b->trash_mutex);
  bool ok = sg_delete_trash_entry(root, id, out_res, err);
  pthread_mutex_unlock(&b->trash_mutex);
  if (ok) {
    pthread_mutex_lock(&b->location_mutex);
    SgLocationStore *lstore = optional_location_store_locked(b, root);
    if (lstore) {
      SgStringList ids;
      sg_string_list_init(&ids);
      sg_string_list_push(&ids, out_res->id);
      SgError lerr;
      sg_error_clear(&lerr);
      sg_location_store_remove_trash_entries(lstore, &ids, NULL, &lerr);
      sg_string_list_free(&ids);
    }
    pthread_mutex_unlock(&b->location_mutex);
  }
  free(root);
  return ok;
}

bool sg_backend_empty_trash(SgBackend *b, SgTrashEmptyResult *out_res, SgError *err) {
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) return false;

  pthread_mutex_lock(&b->trash_mutex);
  bool ok = sg_empty_trash_entries(root, out_res, err);
  pthread_mutex_unlock(&b->trash_mutex);
  if (ok && out_res->ids.count > 0) {
    pthread_mutex_lock(&b->location_mutex);
    SgLocationStore *lstore = optional_location_store_locked(b, root);
    if (lstore) {
      SgError lerr;
      sg_error_clear(&lerr);
      sg_location_store_remove_trash_entries(lstore, &out_res->ids, NULL, &lerr);
    }
    pthread_mutex_unlock(&b->location_mutex);
  }
  free(root);
  return ok;
}

bool sg_backend_get_insights(SgBackend *b, const char *start_date, const char *end_date,
                             int term_limit, bool force_reindex,
                             SgAnalysisInsights *out_insights, SgError *err) {
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  if (has && !b->analysis_service) {
    b->analysis_service = sg_analysis_service_new(root, b->on_progress, b->progress_user_data);
  }
  SgAnalysisService *asvc = b->analysis_service;
  pthread_mutex_unlock(&b->state_mutex);
  free(root);
  if (!has) return false;

  return force_reindex
    ? sg_analysis_service_reindex_sync(asvc, start_date, end_date, term_limit, out_insights, err)
    : sg_analysis_service_insights_sync(asvc, start_date, end_date, term_limit, out_insights, err);
}

static bool get_current_amap_key_locked(SgBackend *b, char **out_key, SgError *err) {
  return sg_config_current_amap_key(&b->config, &b->platform.keyring, out_key, err);
}

bool sg_backend_search_locations(SgBackend *b, const char *query, const char *city,
                                 bool city_limit, bool use_latest_adcode,
                                 SgCancelToken *cancel_token,
                                 SgSavedLocation **out_candidates, size_t *out_count,
                                 SgError *err) {
  char *api_key = NULL;
  pthread_mutex_lock(&b->state_mutex);
  char *root = b->diary_root ? sg_strdup(b->diary_root) : NULL;
  bool k_ok = get_current_amap_key_locked(b, &api_key, err);
  pthread_mutex_unlock(&b->state_mutex);

  /* Short query returns empty without failing for missing key */
  char *norm_q = sg_normalize_location_query(query);
  if (sg_utf8_codepoint_count(norm_q) < 2) {
    free(norm_q);
    free(api_key);
    free(root);
    *out_candidates = NULL;
    *out_count = 0;
    return true;
  }
  free(norm_q);
  if (!k_ok) {
    free(root);
    return false;
  }

  char adcode_buf[16] = {0};
  if (city && city[0]) {
    snprintf(adcode_buf, sizeof(adcode_buf), "%s", city);
  } else if (use_latest_adcode && root) {
    pthread_mutex_lock(&b->location_mutex);
    SgLocationStore *lstore = optional_location_store_locked(b, root);
    if (lstore) {
      bool found = false;
      SgSavedLocation latest = {0};
      SgError lerr;
      sg_error_clear(&lerr);
      if (sg_location_store_latest(lstore, &found, &latest, &lerr) && found) {
        snprintf(adcode_buf, sizeof(adcode_buf), "%s", latest.adcode);
      }
    }
    pthread_mutex_unlock(&b->location_mutex);
  }
  free(root);

  bool ok = sg_amap_search(&b->platform.http, api_key, query, adcode_buf, city_limit,
                           cancel_token, out_candidates, out_count, err);
  free(api_key);
  return ok;
}

bool sg_backend_get_entry_location_url(SgBackend *b, const char *date,
                                       char **out_url, SgError *err) {
  *out_url = NULL;
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) return false;

  SgSavedLocation loc = {0};
  bool found = false;
  pthread_mutex_lock(&b->location_mutex);
  SgLocationStore *lstore = optional_location_store_locked(b, root);
  if (lstore) {
    SgError lerr;
    sg_error_clear(&lerr);
    sg_location_store_get(lstore, date, &found, &loc, &lerr);
  }
  pthread_mutex_unlock(&b->location_mutex);

  if (!found) {
    free(root);
    sg_error_set(err, ENOENT, "这篇日记还没有可打开的坐标");
    return false;
  }

  char *path = sg_diary_entry_path(root, date, err);
  free(root);
  if (!path) return false;
  char *content = NULL;
  bool rok = sg_read_text_file(path, SG_MAX_DIARY_CONTENT_BYTES, &content, err);
  free(path);
  if (!rok) return false;

  SgLocationMetadata meta = sg_extract_location_metadata(content);
  free(content);
  bool match = sg_location_matches_source(&loc, &meta);
  sg_location_metadata_free(&meta);
  if (!match) {
    sg_error_set(err, EINVAL, "地点文字已变化，请重新搜索并确认坐标");
    return false;
  }

  *out_url = sg_build_amap_marker_url(&loc, err);
  return *out_url != NULL;
}

bool sg_backend_create_location_map(SgBackend *b, const SgMapPoint *points, size_t count,
                                    SgCancelToken *cancel_token,
                                    SgStaticMapResult *out_image, SgError *err) {
  memset(out_image, 0, sizeof(*out_image));
  if (!points || count == 0 || count > SG_MAX_STATIC_MAP_POINTS) {
    sg_error_set(err, EINVAL, "每张地图需要 1 至 10 个坐标点");
    return false;
  }

  char *api_key = NULL;
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  bool k_ok = has && get_current_amap_key_locked(b, &api_key, err);
  pthread_mutex_unlock(&b->state_mutex);
  if (!has || !k_ok) {
    free(root);
    free(api_key);
    return false;
  }

  /* Authorize points against location database */
  SgDatedLocation *saved = NULL;
  size_t saved_count = 0;
  pthread_mutex_lock(&b->location_mutex);
  SgLocationStore *lstore = optional_location_store_locked(b, root);
  if (lstore) {
    SgError lerr;
    sg_error_clear(&lerr);
    sg_location_store_list(lstore, &saved, &saved_count, &lerr);
  }
  pthread_mutex_unlock(&b->location_mutex);
  free(root);

  if (saved_count == 0) {
    free(api_key);
    sg_error_set(err, ENOENT, "没有可显示的已确认坐标");
    return false;
  }

  for (size_t i = 0; i < count; i++) {
    char p_id[64];
    snprintf(p_id, sizeof(p_id), "%.6f,%.6f,%s", points[i].longitude, points[i].latitude,
             points[i].coordinate_system[0] ? points[i].coordinate_system : "gcj02");
    bool matched = false;
    for (size_t k = 0; k < saved_count; k++) {
      char s_id[64];
      snprintf(s_id, sizeof(s_id), "%.6f,%.6f,%s",
               saved[k].location.longitude, saved[k].location.latitude,
               saved[k].location.coordinate_system);
      if (strcmp(p_id, s_id) == 0) {
        matched = true;
        break;
      }
    }
    if (!matched) {
      free(saved);
      free(api_key);
      sg_error_set(err, EACCES, "地图坐标与当前日记库不匹配");
      return false;
    }
  }
  free(saved);

  bool ok = sg_amap_static_map(&b->platform.http, api_key, points, count,
                               1024, 680, 1, cancel_token, out_image, err);
  free(api_key);
  return ok;
}

bool sg_backend_location_migration_status(SgBackend *b,
                                          SgLocationMigrationStatus *out_status, SgError *err) {
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) return false;

  pthread_mutex_lock(&b->location_mutex);
  SgLocationStore *lstore = optional_location_store_locked(b, root);
  bool ok = sg_scan_location_migration(root, lstore, b->location_store_error, out_status, err);
  pthread_mutex_unlock(&b->location_mutex);
  free(root);
  return ok;
}

bool sg_backend_location_migration_apply(SgBackend *b, const char *source_key,
                                         const SgSavedLocation *candidate,
                                         const SgMigrationScope *scope,
                                         SgMigrationApplyResult *out_result, SgError *err) {
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) return false;

  pthread_mutex_lock(&b->location_mutex);
  SgLocationStore *lstore = require_location_store_locked(b, root, err);
  bool ok = lstore != NULL && sg_apply_location_migration(root, lstore, source_key, candidate,
                                                          scope, out_result, err);
  pthread_mutex_unlock(&b->location_mutex);
  free(root);
  return ok;
}

bool sg_backend_location_migration_skip(SgBackend *b, const char *source_key,
                                        const SgMigrationScope *scope,
                                        SgLocationMigrationStatus *out_status, SgError *err) {
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) return false;

  pthread_mutex_lock(&b->location_mutex);
  SgLocationStore *lstore = require_location_store_locked(b, root, err);
  bool ok = lstore != NULL && sg_skip_location_migration(root, lstore, source_key, scope,
                                                         out_status, err);
  pthread_mutex_unlock(&b->location_mutex);
  free(root);
  return ok;
}

bool sg_backend_location_migration_reset_skips(SgBackend *b,
                                               SgLocationMigrationStatus *out_status, SgError *err) {
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) return false;

  pthread_mutex_lock(&b->location_mutex);
  SgLocationStore *lstore = optional_location_store_locked(b, root);
  bool ok = sg_reset_location_migration_skips(root, lstore, out_status, err);
  pthread_mutex_unlock(&b->location_mutex);
  free(root);
  return ok;
}

bool sg_backend_location_migration_undo(SgBackend *b,
                                        SgMigrationUndoResult *out_result, SgError *err) {
  pthread_mutex_lock(&b->state_mutex);
  char *root = NULL;
  bool has = require_root_locked(b, &root, err);
  pthread_mutex_unlock(&b->state_mutex);
  if (!has) return false;

  pthread_mutex_lock(&b->location_mutex);
  SgLocationStore *lstore = optional_location_store_locked(b, root);
  bool ok = sg_undo_latest_location_migration(root, lstore, out_result, err);
  pthread_mutex_unlock(&b->location_mutex);
  free(root);
  return ok;
}

void sg_read_entry_result_free(SgReadEntryResult *res) {
  if (!res) return;
  free(res->content);
  memset(res, 0, sizeof(*res));
}
