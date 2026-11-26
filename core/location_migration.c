#include "shiguang/core/location_migration.h"
#include "shiguang/core/diary_files.h"
#include "shiguang/core/frontmatter.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct LocEntryList {
  SgMigrationEntryRef *items;
  size_t count;
  size_t cap;
} LocEntryList;

static void loc_entry_list_push(LocEntryList *list, const char *date,
                                const char *source_label, const char *source_key) {
  if (list->count == list->cap) {
    list->cap = list->cap ? list->cap * 2 : 32;
    list->items = sg_realloc_array(list->items, list->cap, sizeof(SgMigrationEntryRef));
  }
  SgMigrationEntryRef *e = &list->items[list->count++];
  snprintf(e->date, sizeof(e->date), "%s", date);
  e->source_label = sg_strdup(source_label);
  e->source_key = sg_strdup(source_key);
}

static void loc_entry_list_free(LocEntryList *list) {
  for (size_t i = 0; i < list->count; i++) {
    free(list->items[i].source_label);
    free(list->items[i].source_key);
  }
  free(list->items);
  memset(list, 0, sizeof(*list));
}

static bool read_location_entries(const char *diary_root, LocEntryList *out, SgError *err) {
  memset(out, 0, sizeof(*out));
  SgStringList dates;
  if (!sg_list_diary_dates(diary_root, false, false, &dates, err)) return false;

  for (size_t i = 0; i < dates.count; i++) {
    const char *date = dates.items[i];
    char *path = sg_diary_entry_path(diary_root, date, err);
    if (!path) {
      sg_string_list_free(&dates);
      loc_entry_list_free(out);
      return false;
    }
    char *content = NULL;
    SgError rerr;
    sg_error_clear(&rerr);
    if (!sg_read_text_file(path, SG_MAX_DIARY_CONTENT_BYTES, &content, &rerr)) {
      free(path);
      if (rerr.is_enoent) continue;
      if (err) *err = rerr;
      sg_string_list_free(&dates);
      loc_entry_list_free(out);
      return false;
    }
    free(path);
    SgLocationMetadata meta = sg_extract_location_metadata(content);
    free(content);
    if (meta.source_key && meta.source_key[0]) {
      loc_entry_list_push(out, date, meta.source_label, meta.source_key);
    }
    sg_location_metadata_free(&meta);
  }
  sg_string_list_free(&dates);
  return true;
}

typedef struct LabelCount {
  char *label;
  size_t count;
} LabelCount;

static int cmp_label_count(const void *a, const void *b) {
  const LabelCount *l = (const LabelCount *)a;
  const LabelCount *r = (const LabelCount *)b;
  if (r->count != l->count) return r->count > l->count ? 1 : -1;
  return sg_utf8_collate_zh(l->label, r->label);
}

static int cmp_migration_group(const void *a, const void *b) {
  const SgMigrationGroup *l = (const SgMigrationGroup *)a;
  const SgMigrationGroup *r = (const SgMigrationGroup *)b;
  if (r->entry_count != l->entry_count) return r->entry_count > l->entry_count ? 1 : -1;
  return sg_utf8_collate_zh(l->source_label, r->source_label);
}

static size_t build_groups(const LocEntryList *pending, SgMigrationGroup **out_groups) {
  *out_groups = NULL;
  if (pending->count == 0) return 0;

  size_t gcount = 0, gcap = 0;
  SgMigrationGroup *groups = NULL;

  for (size_t i = 0; i < pending->count; i++) {
    const SgMigrationEntryRef *e = &pending->items[i];
    ssize_t idx = -1;
    for (size_t g = 0; g < gcount; g++) {
      if (strcmp(groups[g].source_key, e->source_key) == 0) {
        idx = (ssize_t)g;
        break;
      }
    }
    if (idx < 0) {
      if (gcount == gcap) {
        gcap = gcap ? gcap * 2 : 16;
        groups = sg_realloc_array(groups, gcap, sizeof(SgMigrationGroup));
      }
      idx = (ssize_t)gcount++;
      memset(&groups[idx], 0, sizeof(SgMigrationGroup));
      groups[idx].source_key = sg_strdup(e->source_key);
      sg_string_list_init(&groups[idx].dates);
    }
    sg_string_list_push(&groups[idx].dates, e->date);
  }

  /* Compute most frequent source_label & sorted date range for each group */
  for (size_t g = 0; g < gcount; g++) {
    sg_string_list_sort(&groups[g].dates, false);
    groups[g].entry_count = groups[g].dates.count;
    snprintf(groups[g].first_date, sizeof(groups[g].first_date), "%s", groups[g].dates.items[0]);
    snprintf(groups[g].last_date, sizeof(groups[g].last_date), "%s",
             groups[g].dates.items[groups[g].dates.count - 1]);

    LabelCount *lcounts = NULL;
    size_t lnum = 0;
    for (size_t i = 0; i < pending->count; i++) {
      if (strcmp(pending->items[i].source_key, groups[g].source_key) != 0) continue;
      bool found = false;
      for (size_t k = 0; k < lnum; k++) {
        if (strcmp(lcounts[k].label, pending->items[i].source_label) == 0) {
          lcounts[k].count++;
          found = true;
          break;
        }
      }
      if (!found) {
        lcounts = sg_realloc_array(lcounts, lnum + 1, sizeof(LabelCount));
        lcounts[lnum].label = sg_strdup(pending->items[i].source_label);
        lcounts[lnum].count = 1;
        lnum++;
      }
    }
    if (lnum > 1) qsort(lcounts, lnum, sizeof(LabelCount), cmp_label_count);
    groups[g].source_label = lnum > 0 ? sg_strdup(lcounts[0].label) : sg_strdup(groups[g].source_key);
    for (size_t k = 0; k < lnum; k++) free(lcounts[k].label);
    free(lcounts);
  }

  if (gcount > 1) qsort(groups, gcount, sizeof(SgMigrationGroup), cmp_migration_group);
  *out_groups = groups;
  return gcount;
}

bool sg_scan_location_migration(const char *diary_root, SgLocationStore *store,
                                const char *database_error,
                                SgLocationMigrationStatus *out_status, SgError *err) {
  memset(out_status, 0, sizeof(*out_status));
  if (!diary_root || !diary_root[0]) {
    sg_error_set(err, EINVAL, "日记目录无效");
    return false;
  }

  LocEntryList entries;
  if (!read_location_entries(diary_root, &entries, err)) return false;

  SgDatedLocation *saved_list = NULL;
  size_t saved_count = 0;
  SgMigrationExclusion *exclusions = NULL;
  size_t excl_count = 0;

  if (store) {
    if (!sg_location_store_list(store, &saved_list, &saved_count, err)
        || !sg_location_store_get_exclusions(store, &exclusions, &excl_count, err)) {
      free(saved_list);
      sg_migration_exclusions_free(exclusions, excl_count);
      loc_entry_list_free(&entries);
      return false;
    }
  }

  LocEntryList pending = {0};
  size_t resolved_count = 0;
  size_t skipped_count = 0;
  size_t conflict_cap = 0;

  for (size_t i = 0; i < entries.count; i++) {
    const SgMigrationEntryRef *e = &entries.items[i];
    const SgSavedLocation *saved = NULL;
    for (size_t s = 0; s < saved_count; s++) {
      if (strcmp(saved_list[s].date, e->date) == 0) {
        saved = &saved_list[s].location;
        break;
      }
    }
    if (saved) {
      SgLocationMetadata meta = {
        .present = true,
        .source_label = e->source_label,
        .source_key = e->source_key,
      };
      if (sg_location_matches_source(saved, &meta)) {
        resolved_count++;
      } else {
        if (out_status->conflict_count == conflict_cap) {
          conflict_cap = conflict_cap ? conflict_cap * 2 : 8;
          out_status->conflicts = sg_realloc_array(
            out_status->conflicts, conflict_cap, sizeof(SgMigrationConflict));
        }
        SgMigrationConflict *c = &out_status->conflicts[out_status->conflict_count++];
        snprintf(c->date, sizeof(c->date), "%s", e->date);
        c->source_label = sg_strdup(e->source_label);
        c->source_key = sg_strdup(e->source_key);
        c->saved_source_label = sg_strdup(saved->source_label);
        c->saved_display_name = sg_strdup(saved->display_name);
      }
      continue;
    }

    const SgMigrationExclusion *excl = NULL;
    for (size_t x = 0; x < excl_count; x++) {
      if (strcmp(exclusions[x].date, e->date) == 0) {
        excl = &exclusions[x];
        break;
      }
    }
    if (excl && strcmp(excl->source_key, e->source_key) == 0) {
      skipped_count++;
    } else {
      loc_entry_list_push(&pending, e->date, e->source_label, e->source_key);
    }
  }

  free(saved_list);
  sg_migration_exclusions_free(exclusions, excl_count);

  out_status->group_count = build_groups(&pending, &out_status->groups);
  out_status->summary.location_entry_count = entries.count;
  out_status->summary.confirmed_entry_count = resolved_count;
  out_status->summary.pending_entry_count = pending.count;
  out_status->summary.pending_group_count = out_status->group_count;
  out_status->summary.skipped_entry_count = skipped_count;
  out_status->summary.conflict_entry_count = out_status->conflict_count;
  out_status->db_available = (store != NULL);
  out_status->db_path = store
    ? sg_strdup(sg_location_store_path(store))
    : sg_location_database_path(diary_root);
  out_status->db_error = sg_strdup(database_error ? database_error : "");

  if (store) {
    SgError merr;
    sg_error_clear(&merr);
    sg_location_store_latest_completed_migration(store, &out_status->has_latest_migration,
                                                 &out_status->latest_migration, &merr);
  }

  loc_entry_list_free(&pending);
  loc_entry_list_free(&entries);
  return true;
}

static bool validate_scope(const SgMigrationScope *in, SgMigrationScope *out, SgError *err) {
  memset(out, 0, sizeof(*out));
  if (!in || in->type == SG_MIG_SCOPE_ALL) {
    out->type = SG_MIG_SCOPE_ALL;
    return true;
  }
  if (in->type == SG_MIG_SCOPE_SINGLE) {
    if (!sg_is_valid_diary_date(in->date)) {
      sg_error_set(err, EINVAL, "请选择要迁移的日记日期");
      return false;
    }
    out->type = SG_MIG_SCOPE_SINGLE;
    snprintf(out->date, sizeof(out->date), "%s", in->date);
    return true;
  }
  if (in->type == SG_MIG_SCOPE_RANGE) {
    if (!sg_is_valid_diary_date(in->start_date)
        || !sg_is_valid_diary_date(in->end_date)
        || strcmp(in->start_date, in->end_date) > 0) {
      sg_error_set(err, EINVAL, "迁移日期范围无效");
      return false;
    }
    out->type = SG_MIG_SCOPE_RANGE;
    snprintf(out->start_date, sizeof(out->start_date), "%s", in->start_date);
    snprintf(out->end_date, sizeof(out->end_date), "%s", in->end_date);
    return true;
  }
  out->type = SG_MIG_SCOPE_ALL;
  return true;
}

static bool entry_in_scope(const char *date, const SgMigrationScope *scope) {
  if (scope->type == SG_MIG_SCOPE_SINGLE) return strcmp(date, scope->date) == 0;
  if (scope->type == SG_MIG_SCOPE_RANGE) {
    return strcmp(date, scope->start_date) >= 0 && strcmp(date, scope->end_date) <= 0;
  }
  return true;
}

static bool collect_migration_targets(const char *diary_root, SgLocationStore *store,
                                      const char *source_key, const SgMigrationScope *scope,
                                      LocEntryList *out_targets, SgError *err) {
  memset(out_targets, 0, sizeof(*out_targets));
  char *norm_key = sg_normalize_location_key(source_key);
  if (!norm_key[0]) {
    free(norm_key);
    sg_error_set(err, EINVAL, "待迁移地点无效");
    return false;
  }
  LocEntryList all;
  if (!read_location_entries(diary_root, &all, err)) {
    free(norm_key);
    return false;
  }

  size_t in_scope_count = 0;
  for (size_t i = 0; i < all.count; i++) {
    if (strcmp(all.items[i].source_key, norm_key) != 0) continue;
    if (!entry_in_scope(all.items[i].date, scope)) continue;
    in_scope_count++;
    bool found = false;
    if (!sg_location_store_get(store, all.items[i].date, &found, NULL, err)) {
      free(norm_key);
      loc_entry_list_free(&all);
      loc_entry_list_free(out_targets);
      return false;
    }
    if (!found) {
      loc_entry_list_push(out_targets, all.items[i].date,
                          all.items[i].source_label, all.items[i].source_key);
    }
  }
  free(norm_key);
  loc_entry_list_free(&all);

  if (in_scope_count == 0) {
    loc_entry_list_free(out_targets);
    sg_error_set(err, ENOENT, "没有找到符合范围的旧地点记录");
    return false;
  }
  if (out_targets->count == 0) {
    loc_entry_list_free(out_targets);
    sg_error_set(err, EEXIST, "所选地点记录已经有坐标或存在冲突");
    return false;
  }
  return true;
}

static bool verify_targets(const char *diary_root, const LocEntryList *targets, SgError *err) {
  for (size_t i = 0; i < targets->count; i++) {
    char *path = sg_diary_entry_path(diary_root, targets->items[i].date, err);
    if (!path) return false;
    char *content = NULL;
    bool ok = sg_read_text_file(path, SG_MAX_DIARY_CONTENT_BYTES, &content, err);
    free(path);
    if (!ok) return false;
    SgLocationMetadata cur = sg_extract_location_metadata(content);
    free(content);
    bool match = cur.source_key && strcmp(cur.source_key, targets->items[i].source_key) == 0;
    sg_location_metadata_free(&cur);
    if (!match) {
      sg_error_setf(err, EAGAIN, "%s 的地点文字在迁移期间发生变化，请重新扫描",
                    targets->items[i].date);
      return false;
    }
  }
  return true;
}

bool sg_apply_location_migration(const char *diary_root, SgLocationStore *store,
                                 const char *source_key, const SgSavedLocation *candidate,
                                 const SgMigrationScope *scope,
                                 SgMigrationApplyResult *out_result, SgError *err) {
  memset(out_result, 0, sizeof(*out_result));
  if (!store) {
    sg_error_set(err, EINVAL, "地点数据库不可用");
    return false;
  }
  SgMigrationScope norm_scope;
  if (!validate_scope(scope, &norm_scope, err)) return false;

  LocEntryList targets;
  if (!collect_migration_targets(diary_root, store, source_key, &norm_scope, &targets, err)) {
    return false;
  }

  char ts[32], uuid[37];
  sg_now_filename_timestamp(ts);
  sg_uuid_v4(uuid);
  char *backup_name = sg_sprintf("locations-before-%s-%.8s.sqlite3", ts, uuid);
  char *backup_path = sg_path_join3(diary_root, ".shiguang/backups", backup_name);
  free(backup_name);

  if (!sg_location_store_backup_to(store, backup_path, err)
      || !verify_targets(diary_root, &targets, err)
      || !sg_location_store_apply_migration(store, targets.items, targets.count,
                                            candidate, &norm_scope, backup_path,
                                            &out_result->run, err)) {
    free(backup_path);
    loc_entry_list_free(&targets);
    return false;
  }
  free(backup_path);
  loc_entry_list_free(&targets);

  return sg_scan_location_migration(diary_root, store, "", &out_result->status, err);
}

bool sg_skip_location_migration(const char *diary_root, SgLocationStore *store,
                                const char *source_key, const SgMigrationScope *scope,
                                SgLocationMigrationStatus *out_status, SgError *err) {
  memset(out_status, 0, sizeof(*out_status));
  if (!store) {
    sg_error_set(err, EINVAL, "地点数据库不可用");
    return false;
  }
  SgMigrationScope norm_scope;
  if (!validate_scope(scope, &norm_scope, err)) return false;
  LocEntryList targets;
  if (!collect_migration_targets(diary_root, store, source_key, &norm_scope, &targets, err)) {
    return false;
  }
  bool ok = sg_location_store_skip_migration(store, targets.items, targets.count, err);
  loc_entry_list_free(&targets);
  if (!ok) return false;
  return sg_scan_location_migration(diary_root, store, "", out_status, err);
}

bool sg_reset_location_migration_skips(const char *diary_root, SgLocationStore *store,
                                       SgLocationMigrationStatus *out_status, SgError *err) {
  memset(out_status, 0, sizeof(*out_status));
  if (store && !sg_location_store_reset_skips(store, NULL, err)) return false;
  return sg_scan_location_migration(diary_root, store, "", out_status, err);
}

bool sg_undo_latest_location_migration(const char *diary_root, SgLocationStore *store,
                                       SgMigrationUndoResult *out_result, SgError *err) {
  memset(out_result, 0, sizeof(*out_result));
  if (!store) {
    sg_error_set(err, ENOENT, "没有可撤销的地点迁移");
    return false;
  }
  if (!sg_location_store_undo_latest_migration(store, &out_result->undone, err)) return false;
  return sg_scan_location_migration(diary_root, store, "", &out_result->status, err);
}

void sg_location_migration_status_free(SgLocationMigrationStatus *status) {
  if (!status) return;
  for (size_t i = 0; i < status->group_count; i++) {
    free(status->groups[i].source_key);
    free(status->groups[i].source_label);
    sg_string_list_free(&status->groups[i].dates);
  }
  free(status->groups);
  for (size_t i = 0; i < status->conflict_count; i++) {
    free(status->conflicts[i].source_label);
    free(status->conflicts[i].source_key);
    free(status->conflicts[i].saved_source_label);
    free(status->conflicts[i].saved_display_name);
  }
  free(status->conflicts);
  free(status->db_path);
  free(status->db_error);
  sg_migration_run_free(&status->latest_migration);
  memset(status, 0, sizeof(*status));
}

void sg_migration_apply_result_free(SgMigrationApplyResult *res) {
  if (!res) return;
  sg_migration_run_free(&res->run);
  sg_location_migration_status_free(&res->status);
}

void sg_migration_undo_result_free(SgMigrationUndoResult *res) {
  if (!res) return;
  sg_migration_run_free(&res->undone);
  sg_location_migration_status_free(&res->status);
}
