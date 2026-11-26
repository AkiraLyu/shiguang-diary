#ifndef SHIGUANG_CORE_LOCATION_MIGRATION_H
#define SHIGUANG_CORE_LOCATION_MIGRATION_H

#include "shiguang/core/error.h"
#include "shiguang/core/location_store.h"
#include "shiguang/core/util.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SgMigrationSummary {
  size_t location_entry_count;
  size_t confirmed_entry_count;
  size_t pending_entry_count;
  size_t pending_group_count;
  size_t skipped_entry_count;
  size_t conflict_entry_count;
} SgMigrationSummary;

typedef struct SgMigrationGroup {
  char *source_key;
  char *source_label;
  size_t entry_count;
  char first_date[11];
  char last_date[11];
  SgStringList dates;
} SgMigrationGroup;

typedef struct SgMigrationConflict {
  char date[11];
  char *source_label;
  char *source_key;
  char *saved_source_label;
  char *saved_display_name;
} SgMigrationConflict;

typedef struct SgLocationMigrationStatus {
  SgMigrationSummary summary;
  SgMigrationGroup *groups;
  size_t group_count;
  SgMigrationConflict *conflicts;
  size_t conflict_count;
  bool db_available;
  char *db_path;
  char *db_error;
  bool has_latest_migration;
  SgMigrationRun latest_migration;
} SgLocationMigrationStatus;

typedef struct SgMigrationApplyResult {
  SgMigrationRun run;
  SgLocationMigrationStatus status;
} SgMigrationApplyResult;

typedef struct SgMigrationUndoResult {
  SgMigrationRun undone;
  SgLocationMigrationStatus status;
} SgMigrationUndoResult;

bool sg_scan_location_migration(const char *diary_root, SgLocationStore *store,
                                const char *database_error,
                                SgLocationMigrationStatus *out_status, SgError *err);
bool sg_apply_location_migration(const char *diary_root, SgLocationStore *store,
                                 const char *source_key, const SgSavedLocation *candidate,
                                 const SgMigrationScope *scope,
                                 SgMigrationApplyResult *out_result, SgError *err);
bool sg_skip_location_migration(const char *diary_root, SgLocationStore *store,
                                const char *source_key, const SgMigrationScope *scope,
                                SgLocationMigrationStatus *out_status, SgError *err);
bool sg_reset_location_migration_skips(const char *diary_root, SgLocationStore *store,
                                       SgLocationMigrationStatus *out_status, SgError *err);
bool sg_undo_latest_location_migration(const char *diary_root, SgLocationStore *store,
                                       SgMigrationUndoResult *out_result, SgError *err);

void sg_location_migration_status_free(SgLocationMigrationStatus *status);
void sg_migration_apply_result_free(SgMigrationApplyResult *res);
void sg_migration_undo_result_free(SgMigrationUndoResult *res);

#ifdef __cplusplus
}
#endif

#endif
