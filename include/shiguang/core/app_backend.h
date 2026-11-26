#ifndef SHIGUANG_CORE_APP_BACKEND_H
#define SHIGUANG_CORE_APP_BACKEND_H

#include "shiguang/core/analysis_service.h"
#include "shiguang/core/config.h"
#include "shiguang/core/diary_files.h"
#include "shiguang/core/error.h"
#include "shiguang/core/frontmatter.h"
#include "shiguang/core/location_migration.h"
#include "shiguang/core/location_service.h"
#include "shiguang/core/location_store.h"
#include "shiguang/core/media_import.h"
#include "shiguang/core/trash_store.h"
#include "shiguang/platform/platform.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SgEntrySummary {
  char date[11];
  bool has_saved_location;
  SgSavedLocation saved_location;
} SgEntrySummary;

typedef struct SgReadEntryResult {
  char date[11];
  char *content;
  bool has_saved_location;
  SgSavedLocation saved_location;
} SgReadEntryResult;

typedef struct SgWriteEntryResult {
  bool saved;
  bool has_saved_location;
  SgSavedLocation saved_location;
} SgWriteEntryResult;

typedef struct SgBackend SgBackend;

SgBackend *sg_backend_new(SgPlatform platform, SgAnalysisProgressFn on_progress,
                          void *progress_user_data, SgError *err);
void sg_backend_free(SgBackend *backend);

bool sg_backend_has_directory(SgBackend *backend);
char *sg_backend_get_directory(SgBackend *backend);
bool sg_backend_set_directory(SgBackend *backend, const char *path, bool *out_created, SgError *err);
uint64_t sg_backend_diary_generation(SgBackend *backend);

SgPublicConfig sg_backend_get_public_config(SgBackend *backend);
SgWindowState sg_backend_get_window_state(SgBackend *backend);
bool sg_backend_set_window_state(SgBackend *backend, const SgWindowState *state, SgError *err);
bool sg_backend_update_config(SgBackend *backend, const SgConfigPatch *patch,
                              SgPublicConfig *out_public, SgError *err);

bool sg_backend_list_entries(SgBackend *backend, char **out_root,
                             SgEntrySummary **out_entries, size_t *out_count, SgError *err);
bool sg_backend_list_images(SgBackend *backend, SgDiaryImageEntry **out_entries,
                            size_t *out_count, SgError *err);
bool sg_backend_read_entry(SgBackend *backend, const char *date,
                           SgReadEntryResult *out_entry, SgError *err);
bool sg_backend_resolve_image(SgBackend *backend, const char *date, const char *source,
                              char **out_target, const char **out_mime, SgError *err);
bool sg_backend_write_entry(SgBackend *backend, const char *date, const char *content,
                            bool update_location, const SgSavedLocation *saved_location,
                            SgWriteEntryResult *out_res, SgError *err);
bool sg_backend_delete_entry(SgBackend *backend, const char *date,
                             SgTrashMoveResult *out_res, SgError *err);
bool sg_backend_search_entries(SgBackend *backend, const char *query,
                               SgStringList *out_dates, SgError *err);
bool sg_backend_import_image(SgBackend *backend, const char *date, const char *source_path,
                             SgImportedMedia *out_media, SgError *err);

bool sg_backend_list_trash(SgBackend *backend, SgTrashEntry **out_entries,
                           size_t *out_count, SgError *err);
bool sg_backend_restore_trash(SgBackend *backend, const char *id,
                              SgTrashRestoreResult *out_res, SgError *err);
bool sg_backend_delete_trash(SgBackend *backend, const char *id,
                             SgTrashDeleteResult *out_res, SgError *err);
bool sg_backend_empty_trash(SgBackend *backend, SgTrashEmptyResult *out_res, SgError *err);

bool sg_backend_get_insights(SgBackend *backend, const char *start_date, const char *end_date,
                             int term_limit, bool force_reindex,
                             SgAnalysisInsights *out_insights, SgError *err);

bool sg_backend_search_locations(SgBackend *backend, const char *query, const char *city,
                                 bool city_limit, bool use_latest_adcode,
                                 SgCancelToken *cancel_token,
                                 SgSavedLocation **out_candidates, size_t *out_count,
                                 SgError *err);
bool sg_backend_get_entry_location_url(SgBackend *backend, const char *date,
                                       char **out_url, SgError *err);
bool sg_backend_create_location_map(SgBackend *backend, const SgMapPoint *points, size_t count,
                                    SgCancelToken *cancel_token,
                                    SgStaticMapResult *out_image, SgError *err);

bool sg_backend_location_migration_status(SgBackend *backend,
                                          SgLocationMigrationStatus *out_status, SgError *err);
bool sg_backend_location_migration_apply(SgBackend *backend, const char *source_key,
                                         const SgSavedLocation *candidate,
                                         const SgMigrationScope *scope,
                                         SgMigrationApplyResult *out_result, SgError *err);
bool sg_backend_location_migration_skip(SgBackend *backend, const char *source_key,
                                        const SgMigrationScope *scope,
                                        SgLocationMigrationStatus *out_status, SgError *err);
bool sg_backend_location_migration_reset_skips(SgBackend *backend,
                                               SgLocationMigrationStatus *out_status, SgError *err);
bool sg_backend_location_migration_undo(SgBackend *backend,
                                        SgMigrationUndoResult *out_result, SgError *err);

void sg_read_entry_result_free(SgReadEntryResult *res);

#ifdef __cplusplus
}
#endif

#endif
