#ifndef SHIGUANG_CORE_LOCATION_STORE_H
#define SHIGUANG_CORE_LOCATION_STORE_H

#include "shiguang/core/error.h"
#include "shiguang/core/frontmatter.h"
#include "shiguang/core/util.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SG_LOCATION_DIRECTORY_NAME ".shiguang"
#define SG_LOCATION_DATABASE_NAME "locations.sqlite3"
#define SG_LOCATION_SCHEMA_VERSION 2

typedef struct SgSavedLocation {
  char provider[32];
  char poi_id[129];
  char display_name[512];
  char address[1024];
  char district[512];
  char adcode[16];
  double longitude;
  double latitude;
  char coordinate_system[16];
  char source_label[512];
  char source_key[512];
  char binding_mode[24];
  char resolution_method[32];
  char migration_run_id[84];
  char selected_at[40];
} SgSavedLocation;

typedef struct SgDatedLocation {
  char date[11];
  SgSavedLocation location;
} SgDatedLocation;

typedef struct SgLocationSaveOptions {
  const char *source_label;
  const char *source_key;
  const char *binding_mode;
  const char *resolution_method;
  const char *migration_run_id;
} SgLocationSaveOptions;

typedef struct SgMigrationRun {
  char run_id[84];
  char started_at[40];
  char completed_at[40];
  char undone_at[40];
  char status[24];
  char *backup_path;
  size_t created_count;
  size_t alias_count;
  size_t removed_count;
  size_t removed_alias_count;
} SgMigrationRun;

typedef struct SgMigrationExclusion {
  char date[11];
  char *source_label;
  char *source_key;
  char *skipped_at;
} SgMigrationExclusion;

typedef struct SgMigrationEntryRef {
  char date[11];
  char *source_label;
  char *source_key;
} SgMigrationEntryRef;

typedef enum SgMigrationScopeType {
  SG_MIG_SCOPE_ALL = 0,
  SG_MIG_SCOPE_RANGE,
  SG_MIG_SCOPE_SINGLE
} SgMigrationScopeType;

typedef struct SgMigrationScope {
  SgMigrationScopeType type;
  char date[11];
  char start_date[11];
  char end_date[11];
} SgMigrationScope;

typedef struct SgLocationStore SgLocationStore;

char *sg_location_database_path(const char *diary_root);
bool sg_normalize_saved_location(const SgSavedLocation *in, SgSavedLocation *out, SgError *err);
bool sg_location_matches_source(const SgSavedLocation *location, const SgLocationMetadata *meta);
bool sg_same_saved_location(const SgSavedLocation *left, const SgSavedLocation *right);

SgLocationStore *sg_location_store_open(const char *diary_root, bool create, SgError *err);
void sg_location_store_close(SgLocationStore *store);
const char *sg_location_store_path(const SgLocationStore *store);
int sg_location_store_schema_version(SgLocationStore *store);

bool sg_location_store_get(SgLocationStore *store, const char *date,
                           bool *out_found, SgSavedLocation *out, SgError *err);
bool sg_location_store_list(SgLocationStore *store, SgDatedLocation **out_items,
                            size_t *out_count, SgError *err);
bool sg_location_store_latest(SgLocationStore *store, bool *out_found,
                              SgSavedLocation *out, SgError *err);
bool sg_location_store_save(SgLocationStore *store, const char *date,
                            const SgSavedLocation *value, const SgLocationSaveOptions *opts,
                            SgSavedLocation *out_saved, SgError *err);
bool sg_location_store_remove(SgLocationStore *store, const char *date,
                              bool *out_removed, SgError *err);

bool sg_location_store_move_to_trash(SgLocationStore *store, const char *date,
                                     const char *trash_id, bool *out_removed, SgError *err);
bool sg_location_store_restore_from_trash(SgLocationStore *store, const char *trash_id,
                                          const char *date, bool *out_restored, SgError *err);
bool sg_location_store_remove_trash_entries(SgLocationStore *store, const SgStringList *ids,
                                            size_t *out_removed, SgError *err);

bool sg_location_store_get_exclusions(SgLocationStore *store,
                                      SgMigrationExclusion **out_items, size_t *out_count,
                                      SgError *err);
bool sg_location_store_skip_migration(SgLocationStore *store,
                                      const SgMigrationEntryRef *entries, size_t count,
                                      SgError *err);
bool sg_location_store_reset_skips(SgLocationStore *store, size_t *out_changes, SgError *err);
bool sg_location_store_backup_to(SgLocationStore *store, const char *target_path, SgError *err);
bool sg_location_store_apply_migration(SgLocationStore *store,
                                       const SgMigrationEntryRef *entries, size_t entry_count,
                                       const SgSavedLocation *candidate,
                                       const SgMigrationScope *scope,
                                       const char *backup_path,
                                       SgMigrationRun *out_run, SgError *err);
bool sg_location_store_latest_completed_migration(SgLocationStore *store, bool *out_found,
                                                  SgMigrationRun *out_run, SgError *err);
bool sg_location_store_undo_latest_migration(SgLocationStore *store,
                                             SgMigrationRun *out_undone, SgError *err);

void sg_migration_run_free(SgMigrationRun *run);
void sg_migration_exclusions_free(SgMigrationExclusion *items, size_t count);

#ifdef __cplusplus
}
#endif

#endif
