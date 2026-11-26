#include "shiguang/core/location_store.h"
#include "shiguang/core/diary_files.h"
#include <errno.h>
#include <math.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *LOCATION_COLUMNS =
  "provider, poi_id, display_name, address, district, adcode, "
  "longitude, latitude, coordinate_system, source_label, source_key, "
  "binding_mode, resolution_method, migration_run_id, selected_at";

struct SgLocationStore {
  sqlite3 *db;
  char *path;
};

static bool is_allowed_coord_sys(const char *s) {
  return s && (strcmp(s, "gcj02") == 0 || strcmp(s, "wgs84") == 0 || strcmp(s, "bd09") == 0);
}

static bool is_allowed_provider(const char *s) {
  return s && (strcmp(s, "amap") == 0 || strcmp(s, "manual") == 0 || strcmp(s, "gps") == 0);
}

static bool is_allowed_binding_mode(const char *s) {
  return s && (strcmp(s, "frontmatter") == 0 || strcmp(s, "sqlite_only") == 0);
}

static bool is_allowed_resolution_method(const char *s) {
  return s && (strcmp(s, "editor") == 0 || strcmp(s, "migration_single") == 0
               || strcmp(s, "migration_range") == 0 || strcmp(s, "migration_group") == 0);
}

static bool is_six_digits(const char *s) {
  if (!s || strlen(s) != 6) return false;
  for (int i = 0; i < 6; i++) {
    if (s[i] < '0' || s[i] > '9') return false;
  }
  return true;
}

static void clean_into(char *dst, size_t dst_size, const char *src, size_t max_cp) {
  char *clean = sg_clean_singleline_string(src ? src : "", max_cp, true);
  snprintf(dst, dst_size, "%s", clean);
  free(clean);
}

char *sg_location_database_path(const char *diary_root) {
  return sg_path_join3(diary_root, SG_LOCATION_DIRECTORY_NAME, SG_LOCATION_DATABASE_NAME);
}

bool sg_normalize_saved_location(const SgSavedLocation *in, SgSavedLocation *out, SgError *err) {
  if (!in || !out) {
    sg_error_set(err, EINVAL, "地点信息无效");
    return false;
  }
  SgSavedLocation tmp = {0};
  clean_into(tmp.display_name, sizeof(tmp.display_name), in->display_name, 160);
  clean_into(tmp.provider, sizeof(tmp.provider), in->provider[0] ? in->provider : "amap", 32);
  if (!tmp.provider[0]) snprintf(tmp.provider, sizeof(tmp.provider), "%s", "amap");
  clean_into(tmp.coordinate_system, sizeof(tmp.coordinate_system),
             in->coordinate_system[0] ? in->coordinate_system : "gcj02", 16);
  if (!tmp.coordinate_system[0]) snprintf(tmp.coordinate_system, sizeof(tmp.coordinate_system), "%s", "gcj02");

  if (!tmp.display_name[0]) {
    sg_error_set(err, EINVAL, "地点名称不能为空");
    return false;
  }
  if (!isfinite(in->longitude) || in->longitude < -180.0 || in->longitude > 180.0) {
    sg_error_set(err, EINVAL, "地点经度无效");
    return false;
  }
  if (!isfinite(in->latitude) || in->latitude < -90.0 || in->latitude > 90.0) {
    sg_error_set(err, EINVAL, "地点纬度无效");
    return false;
  }
  if (!is_allowed_provider(tmp.provider)) {
    sg_error_set(err, EINVAL, "地点来源无效");
    return false;
  }
  if (!is_allowed_coord_sys(tmp.coordinate_system)) {
    sg_error_set(err, EINVAL, "地点坐标系无效");
    return false;
  }

  clean_into(tmp.poi_id, sizeof(tmp.poi_id), in->poi_id, 128);
  clean_into(tmp.address, sizeof(tmp.address), in->address, 400);
  clean_into(tmp.district, sizeof(tmp.district), in->district, 200);
  char adcode_clean[32];
  clean_into(adcode_clean, sizeof(adcode_clean), in->adcode, 12);
  if (is_six_digits(adcode_clean)) {
    snprintf(tmp.adcode, sizeof(tmp.adcode), "%.15s", adcode_clean);
  }
  tmp.longitude = in->longitude;
  tmp.latitude = in->latitude;

  snprintf(tmp.source_label, sizeof(tmp.source_label), "%s", in->source_label);
  snprintf(tmp.source_key, sizeof(tmp.source_key), "%s", in->source_key);
  snprintf(tmp.binding_mode, sizeof(tmp.binding_mode), "%s", in->binding_mode);
  snprintf(tmp.resolution_method, sizeof(tmp.resolution_method), "%s", in->resolution_method);
  snprintf(tmp.migration_run_id, sizeof(tmp.migration_run_id), "%s", in->migration_run_id);
  snprintf(tmp.selected_at, sizeof(tmp.selected_at), "%s", in->selected_at);

  *out = tmp;
  return true;
}

static bool normalize_binding(const SgSavedLocation *loc, const SgLocationSaveOptions *opts,
                              SgSavedLocation *target, SgError *err) {
  const char *bm = (opts && is_allowed_binding_mode(opts->binding_mode))
    ? opts->binding_mode : "frontmatter";
  const char *rm = (opts && is_allowed_resolution_method(opts->resolution_method))
    ? opts->resolution_method : "editor";
  const char *raw_label = (opts && opts->source_label) ? opts->source_label : loc->display_name;
  clean_into(target->source_label, sizeof(target->source_label), raw_label, 160);
  const char *raw_key = (opts && opts->source_key && opts->source_key[0])
    ? opts->source_key : target->source_label;
  char *key_norm = sg_normalize_location_key(raw_key);
  snprintf(target->source_key, sizeof(target->source_key), "%s", key_norm);
  free(key_norm);

  if (strcmp(bm, "frontmatter") == 0 && !target->source_key[0]) {
    sg_error_set(err, EINVAL, "原始地点文字不能为空");
    return false;
  }
  snprintf(target->binding_mode, sizeof(target->binding_mode), "%s", bm);
  snprintf(target->resolution_method, sizeof(target->resolution_method), "%s", rm);
  clean_into(target->migration_run_id, sizeof(target->migration_run_id),
             (opts && opts->migration_run_id) ? opts->migration_run_id : "", 80);
  return true;
}

bool sg_location_matches_source(const SgSavedLocation *location, const SgLocationMetadata *meta) {
  if (!location) return false;
  if (strcmp(location->binding_mode, "sqlite_only") == 0) {
    return !meta || !meta->source_key || !meta->source_key[0];
  }
  if (!meta || !meta->source_key || !meta->source_key[0]) return false;
  char *loc_key = sg_normalize_location_key(location->source_key);
  bool eq = strcmp(loc_key, meta->source_key) == 0;
  free(loc_key);
  return eq;
}

bool sg_same_saved_location(const SgSavedLocation *left, const SgSavedLocation *right) {
  if (!left || !right) return false;
  return strcmp(left->provider, right->provider) == 0
    && strcmp(left->poi_id, right->poi_id) == 0
    && strcmp(left->display_name, right->display_name) == 0
    && left->longitude == right->longitude
    && left->latitude == right->latitude
    && strcmp(left->coordinate_system, right->coordinate_system) == 0;
}

static void set_sqlite_err(SgError *err, sqlite3 *db, const char *prefix) {
  sg_error_setf(err, EIO, "%s: %s", prefix, db ? sqlite3_errmsg(db) : "SQLite 错误");
}

static bool exec_sql(sqlite3 *db, const char *sql, SgError *err) {
  char *errmsg = NULL;
  int rc = sqlite3_exec(db, sql, NULL, NULL, &errmsg);
  if (rc != SQLITE_OK) {
    sg_error_setf(err, EIO, "%s", errmsg ? errmsg : sqlite3_errmsg(db));
    sqlite3_free(errmsg);
    return false;
  }
  return true;
}

static bool table_has_column(sqlite3 *db, const char *table, const char *col) {
  char *sql = sg_sprintf("PRAGMA table_info(%s);", table);
  sqlite3_stmt *stmt = NULL;
  bool found = false;
  if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
    while (sqlite3_step(stmt) == SQLITE_ROW) {
      const char *name = (const char *)sqlite3_column_text(stmt, 1);
      if (name && strcmp(name, col) == 0) {
        found = true;
        break;
      }
    }
    sqlite3_finalize(stmt);
  }
  free(sql);
  return found;
}

static bool ensure_binding_columns(sqlite3 *db, const char *table, SgError *err) {
  static const char *cols[][2] = {
    {"source_label", "TEXT NOT NULL DEFAULT ''"},
    {"source_key", "TEXT NOT NULL DEFAULT ''"},
    {"binding_mode", "TEXT NOT NULL DEFAULT 'frontmatter'"},
    {"resolution_method", "TEXT NOT NULL DEFAULT 'editor'"},
    {"migration_run_id", "TEXT NOT NULL DEFAULT ''"},
  };
  for (size_t i = 0; i < sizeof(cols) / sizeof(cols[0]); i++) {
    if (!table_has_column(db, table, cols[i][0])) {
      char *sql = sg_sprintf("ALTER TABLE %s ADD COLUMN %s %s;", table, cols[i][0], cols[i][1]);
      bool ok = exec_sql(db, sql, err);
      free(sql);
      if (!ok) return false;
    }
  }
  return true;
}

static bool backfill_bindings(sqlite3 *db, const char *table, const char *id_col, SgError *err) {
  char *sel_sql = sg_sprintf(
    "SELECT %s, display_name, source_label, source_key FROM %s WHERE source_label = '' OR source_key = '';",
    id_col, table);
  sqlite3_stmt *sel = NULL;
  if (sqlite3_prepare_v2(db, sel_sql, -1, &sel, NULL) != SQLITE_OK) {
    free(sel_sql);
    set_sqlite_err(err, db, "准备回填查询失败");
    return false;
  }
  free(sel_sql);

  char *upd_sql = sg_sprintf("UPDATE %s SET source_label = ?, source_key = ? WHERE %s = ?;",
                             table, id_col);
  sqlite3_stmt *upd = NULL;
  if (sqlite3_prepare_v2(db, upd_sql, -1, &upd, NULL) != SQLITE_OK) {
    free(upd_sql);
    sqlite3_finalize(sel);
    set_sqlite_err(err, db, "准备回填更新失败");
    return false;
  }
  free(upd_sql);

  while (sqlite3_step(sel) == SQLITE_ROW) {
    const char *id = (const char *)sqlite3_column_text(sel, 0);
    const char *dname = (const char *)sqlite3_column_text(sel, 1);
    const char *sl = (const char *)sqlite3_column_text(sel, 2);
    const char *sk = (const char *)sqlite3_column_text(sel, 3);
    const char *label_src = (sl && sl[0]) ? sl : (dname ? dname : "");
    char *clean_label = sg_clean_singleline_string(label_src, 160, true);
    char *clean_key = sg_normalize_location_key((sk && sk[0]) ? sk : clean_label);

    sqlite3_reset(upd);
    sqlite3_bind_text(upd, 1, clean_label, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(upd, 2, clean_key, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(upd, 3, id ? id : "", -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(upd);
    free(clean_label);
    free(clean_key);
    if (rc != SQLITE_DONE) {
      sqlite3_finalize(upd);
      sqlite3_finalize(sel);
      set_sqlite_err(err, db, "回填地点绑定失败");
      return false;
    }
  }
  sqlite3_finalize(upd);
  sqlite3_finalize(sel);
  return true;
}

static bool initialize_location_db(sqlite3 *db, SgError *err) {
  if (!exec_sql(db,
      "PRAGMA journal_mode = WAL;"
      "PRAGMA synchronous = NORMAL;"
      "PRAGMA busy_timeout = 5000;"
      "PRAGMA foreign_keys = ON;"
      "CREATE TABLE IF NOT EXISTS metadata (key TEXT PRIMARY KEY, value TEXT NOT NULL);",
      err)) {
    return false;
  }

  sqlite3_stmt *vstmt = NULL;
  int current_version = 0;
  if (sqlite3_prepare_v2(db, "SELECT value FROM metadata WHERE key = 'schema_version';", -1, &vstmt, NULL) == SQLITE_OK) {
    if (sqlite3_step(vstmt) == SQLITE_ROW) {
      const char *v = (const char *)sqlite3_column_text(vstmt, 0);
      if (v) current_version = atoi(v);
    }
    sqlite3_finalize(vstmt);
  }
  if (current_version > SG_LOCATION_SCHEMA_VERSION) {
    sg_error_set(err, EINVAL, "地点数据库来自更新版本，当前应用无法读取");
    return false;
  }

  if (!exec_sql(db,
      "CREATE TABLE IF NOT EXISTS entry_locations ("
      "  entry_date TEXT PRIMARY KEY,"
      "  provider TEXT NOT NULL,"
      "  poi_id TEXT NOT NULL DEFAULT '',"
      "  display_name TEXT NOT NULL,"
      "  address TEXT NOT NULL DEFAULT '',"
      "  district TEXT NOT NULL DEFAULT '',"
      "  adcode TEXT NOT NULL DEFAULT '',"
      "  longitude REAL NOT NULL,"
      "  latitude REAL NOT NULL,"
      "  coordinate_system TEXT NOT NULL,"
      "  source_label TEXT NOT NULL DEFAULT '',"
      "  source_key TEXT NOT NULL DEFAULT '',"
      "  binding_mode TEXT NOT NULL DEFAULT 'frontmatter',"
      "  resolution_method TEXT NOT NULL DEFAULT 'editor',"
      "  migration_run_id TEXT NOT NULL DEFAULT '',"
      "  selected_at TEXT NOT NULL"
      ");"
      "CREATE TABLE IF NOT EXISTS trashed_entry_locations ("
      "  trash_id TEXT PRIMARY KEY,"
      "  original_date TEXT NOT NULL,"
      "  provider TEXT NOT NULL,"
      "  poi_id TEXT NOT NULL DEFAULT '',"
      "  display_name TEXT NOT NULL,"
      "  address TEXT NOT NULL DEFAULT '',"
      "  district TEXT NOT NULL DEFAULT '',"
      "  adcode TEXT NOT NULL DEFAULT '',"
      "  longitude REAL NOT NULL,"
      "  latitude REAL NOT NULL,"
      "  coordinate_system TEXT NOT NULL,"
      "  source_label TEXT NOT NULL DEFAULT '',"
      "  source_key TEXT NOT NULL DEFAULT '',"
      "  binding_mode TEXT NOT NULL DEFAULT 'frontmatter',"
      "  resolution_method TEXT NOT NULL DEFAULT 'editor',"
      "  migration_run_id TEXT NOT NULL DEFAULT '',"
      "  selected_at TEXT NOT NULL"
      ");", err)) {
    return false;
  }

  if (!ensure_binding_columns(db, "entry_locations", err)) return false;
  if (!ensure_binding_columns(db, "trashed_entry_locations", err)) return false;

  if (!exec_sql(db,
      "CREATE INDEX IF NOT EXISTS entry_locations_selected_at ON entry_locations(selected_at DESC);"
      "CREATE INDEX IF NOT EXISTS entry_locations_source_key ON entry_locations(source_key, entry_date);"
      "CREATE TABLE IF NOT EXISTS migration_runs ("
      "  run_id TEXT PRIMARY KEY,"
      "  started_at TEXT NOT NULL,"
      "  completed_at TEXT NOT NULL DEFAULT '',"
      "  undone_at TEXT NOT NULL DEFAULT '',"
      "  status TEXT NOT NULL,"
      "  backup_path TEXT NOT NULL DEFAULT '',"
      "  created_count INTEGER NOT NULL DEFAULT 0,"
      "  alias_count INTEGER NOT NULL DEFAULT 0"
      ");"
      "CREATE TABLE IF NOT EXISTS location_aliases ("
      "  alias_id INTEGER PRIMARY KEY AUTOINCREMENT,"
      "  source_label TEXT NOT NULL,"
      "  source_key TEXT NOT NULL,"
      "  valid_from TEXT NOT NULL DEFAULT '',"
      "  valid_to TEXT NOT NULL DEFAULT '',"
      "  provider TEXT NOT NULL,"
      "  poi_id TEXT NOT NULL DEFAULT '',"
      "  display_name TEXT NOT NULL,"
      "  address TEXT NOT NULL DEFAULT '',"
      "  district TEXT NOT NULL DEFAULT '',"
      "  adcode TEXT NOT NULL DEFAULT '',"
      "  longitude REAL NOT NULL,"
      "  latitude REAL NOT NULL,"
      "  coordinate_system TEXT NOT NULL,"
      "  migration_run_id TEXT NOT NULL,"
      "  confirmed_at TEXT NOT NULL"
      ");"
      "CREATE INDEX IF NOT EXISTS location_aliases_source_key ON location_aliases(source_key, valid_from, valid_to);"
      "CREATE TABLE IF NOT EXISTS migration_exclusions ("
      "  entry_date TEXT PRIMARY KEY,"
      "  source_label TEXT NOT NULL,"
      "  source_key TEXT NOT NULL,"
      "  skipped_at TEXT NOT NULL"
      ");", err)) {
    return false;
  }

  if (!exec_sql(db, "BEGIN IMMEDIATE;", err)) return false;
  bool ok = backfill_bindings(db, "entry_locations", "entry_date", err)
    && backfill_bindings(db, "trashed_entry_locations", "trash_id", err);
  if (ok) {
    char *meta_sql = sg_sprintf(
      "INSERT INTO metadata(key, value) VALUES('schema_version', '%d') "
      "ON CONFLICT(key) DO UPDATE SET value = excluded.value;"
      "PRAGMA user_version = %d;",
      SG_LOCATION_SCHEMA_VERSION, SG_LOCATION_SCHEMA_VERSION);
    ok = exec_sql(db, meta_sql, err);
    free(meta_sql);
  }
  if (!ok) {
    sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
    return false;
  }
  return exec_sql(db, "COMMIT;", err);
}

SgLocationStore *sg_location_store_open(const char *diary_root, bool create, SgError *err) {
  if (!diary_root || !diary_root[0]) {
    sg_error_set(err, EINVAL, "diaryRoot is required");
    return NULL;
  }
  char *path = sg_location_database_path(diary_root);
  if (!create && !sg_file_exists(path)) {
    free(path);
    sg_error_set(err, ENOENT, "地点数据库不存在");
    return NULL;
  }
  if (create) {
    char *dir = sg_path_dirname(path);
    bool mk = sg_mkdir_p(dir, err);
    free(dir);
    if (!mk) {
      free(path);
      return NULL;
    }
  }
  sqlite3 *db = NULL;
  if (sqlite3_open(path, &db) != SQLITE_OK) {
    set_sqlite_err(err, db, "无法打开地点数据库");
    if (db) sqlite3_close(db);
    free(path);
    return NULL;
  }
  if (!initialize_location_db(db, err)) {
    sqlite3_close(db);
    free(path);
    return NULL;
  }
  SgLocationStore *store = sg_calloc(1, sizeof(*store));
  store->db = db;
  store->path = path;
  return store;
}

void sg_location_store_close(SgLocationStore *store) {
  if (!store) return;
  if (store->db) sqlite3_close(store->db);
  free(store->path);
  free(store);
}

const char *sg_location_store_path(const SgLocationStore *store) {
  return store ? store->path : "";
}

int sg_location_store_schema_version(SgLocationStore *store) {
  if (!store || !store->db) return 0;
  sqlite3_stmt *stmt = NULL;
  int ver = 0;
  if (sqlite3_prepare_v2(store->db, "SELECT value FROM metadata WHERE key = 'schema_version';", -1, &stmt, NULL) == SQLITE_OK) {
    if (sqlite3_step(stmt) == SQLITE_ROW) {
      const char *v = (const char *)sqlite3_column_text(stmt, 0);
      if (v) ver = atoi(v);
    }
    sqlite3_finalize(stmt);
  }
  return ver;
}

static void col_str(sqlite3_stmt *stmt, int col, char *dst, size_t size, const char *fallback) {
  const char *val = (const char *)sqlite3_column_text(stmt, col);
  snprintf(dst, size, "%s", (val && val[0]) ? val : (fallback ? fallback : ""));
}

static void row_to_location(sqlite3_stmt *stmt, int start_col, SgSavedLocation *out) {
  memset(out, 0, sizeof(*out));
  col_str(stmt, start_col + 0, out->provider, sizeof(out->provider), "");
  col_str(stmt, start_col + 1, out->poi_id, sizeof(out->poi_id), "");
  col_str(stmt, start_col + 2, out->display_name, sizeof(out->display_name), "");
  col_str(stmt, start_col + 3, out->address, sizeof(out->address), "");
  col_str(stmt, start_col + 4, out->district, sizeof(out->district), "");
  col_str(stmt, start_col + 5, out->adcode, sizeof(out->adcode), "");
  out->longitude = sqlite3_column_double(stmt, start_col + 6);
  out->latitude = sqlite3_column_double(stmt, start_col + 7);
  col_str(stmt, start_col + 8, out->coordinate_system, sizeof(out->coordinate_system), "gcj02");
  col_str(stmt, start_col + 9, out->source_label, sizeof(out->source_label), out->display_name);
  const char *sk = (const char *)sqlite3_column_text(stmt, start_col + 10);
  if (sk && sk[0]) {
    snprintf(out->source_key, sizeof(out->source_key), "%s", sk);
  } else {
    char *k = sg_normalize_location_key(out->source_label);
    snprintf(out->source_key, sizeof(out->source_key), "%s", k);
    free(k);
  }
  col_str(stmt, start_col + 11, out->binding_mode, sizeof(out->binding_mode), "frontmatter");
  col_str(stmt, start_col + 12, out->resolution_method, sizeof(out->resolution_method), "editor");
  col_str(stmt, start_col + 13, out->migration_run_id, sizeof(out->migration_run_id), "");
  col_str(stmt, start_col + 14, out->selected_at, sizeof(out->selected_at), "");
}

bool sg_location_store_get(SgLocationStore *store, const char *date,
                           bool *out_found, SgSavedLocation *out, SgError *err) {
  *out_found = false;
  if (out) memset(out, 0, sizeof(*out));
  if (!sg_is_valid_diary_date(date)) {
    sg_error_set(err, EINVAL, "日期无效");
    return false;
  }
  char *sql = sg_sprintf("SELECT %s FROM entry_locations WHERE entry_date = ?;", LOCATION_COLUMNS);
  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(store->db, sql, -1, &stmt, NULL) != SQLITE_OK) {
    free(sql);
    set_sqlite_err(err, store->db, "查询地点失败");
    return false;
  }
  free(sql);
  sqlite3_bind_text(stmt, 1, date, -1, SQLITE_TRANSIENT);
  int rc = sqlite3_step(stmt);
  if (rc == SQLITE_ROW) {
    *out_found = true;
    if (out) row_to_location(stmt, 0, out);
  } else if (rc != SQLITE_DONE) {
    sqlite3_finalize(stmt);
    set_sqlite_err(err, store->db, "查询地点失败");
    return false;
  }
  sqlite3_finalize(stmt);
  return true;
}

bool sg_location_store_list(SgLocationStore *store, SgDatedLocation **out_items,
                            size_t *out_count, SgError *err) {
  *out_items = NULL;
  *out_count = 0;
  char *sql = sg_sprintf("SELECT entry_date, %s FROM entry_locations ORDER BY entry_date;",
                         LOCATION_COLUMNS);
  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(store->db, sql, -1, &stmt, NULL) != SQLITE_OK) {
    free(sql);
    set_sqlite_err(err, store->db, "读取地点列表失败");
    return false;
  }
  free(sql);

  size_t count = 0, cap = 0;
  SgDatedLocation *items = NULL;
  int rc;
  while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    if (count == cap) {
      cap = cap ? cap * 2 : 16;
      items = sg_realloc_array(items, cap, sizeof(SgDatedLocation));
    }
    const char *d = (const char *)sqlite3_column_text(stmt, 0);
    snprintf(items[count].date, sizeof(items[count].date), "%s", d ? d : "");
    row_to_location(stmt, 1, &items[count].location);
    count++;
  }
  sqlite3_finalize(stmt);
  if (rc != SQLITE_DONE) {
    free(items);
    set_sqlite_err(err, store->db, "读取地点列表失败");
    return false;
  }
  *out_items = items;
  *out_count = count;
  return true;
}

bool sg_location_store_latest(SgLocationStore *store, bool *out_found,
                              SgSavedLocation *out, SgError *err) {
  *out_found = false;
  if (out) memset(out, 0, sizeof(*out));
  char *sql = sg_sprintf("SELECT %s FROM entry_locations ORDER BY selected_at DESC LIMIT 1;",
                         LOCATION_COLUMNS);
  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(store->db, sql, -1, &stmt, NULL) != SQLITE_OK) {
    free(sql);
    set_sqlite_err(err, store->db, "查询最近地点失败");
    return false;
  }
  free(sql);
  int rc = sqlite3_step(stmt);
  if (rc == SQLITE_ROW) {
    *out_found = true;
    if (out) row_to_location(stmt, 0, out);
  } else if (rc != SQLITE_DONE) {
    sqlite3_finalize(stmt);
    set_sqlite_err(err, store->db, "查询最近地点失败");
    return false;
  }
  sqlite3_finalize(stmt);
  return true;
}

static bool bind_and_run_upsert(sqlite3 *db, const char *date, const SgSavedLocation *loc, SgError *err) {
  char *sql = sg_sprintf(
    "INSERT INTO entry_locations(entry_date, %s) "
    "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) "
    "ON CONFLICT(entry_date) DO UPDATE SET "
    "  provider = excluded.provider, poi_id = excluded.poi_id, display_name = excluded.display_name, "
    "  address = excluded.address, district = excluded.district, adcode = excluded.adcode, "
    "  longitude = excluded.longitude, latitude = excluded.latitude, coordinate_system = excluded.coordinate_system, "
    "  source_label = excluded.source_label, source_key = excluded.source_key, "
    "  binding_mode = excluded.binding_mode, resolution_method = excluded.resolution_method, "
    "  migration_run_id = excluded.migration_run_id, selected_at = excluded.selected_at;",
    LOCATION_COLUMNS);
  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
    free(sql);
    set_sqlite_err(err, db, "准备保存地点失败");
    return false;
  }
  free(sql);

  sqlite3_bind_text(stmt, 1, date, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 2, loc->provider, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 3, loc->poi_id, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 4, loc->display_name, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 5, loc->address, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 6, loc->district, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 7, loc->adcode, -1, SQLITE_TRANSIENT);
  sqlite3_bind_double(stmt, 8, loc->longitude);
  sqlite3_bind_double(stmt, 9, loc->latitude);
  sqlite3_bind_text(stmt, 10, loc->coordinate_system, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 11, loc->source_label, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 12, loc->source_key, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 13, loc->binding_mode, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 14, loc->resolution_method, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 15, loc->migration_run_id, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(stmt, 16, loc->selected_at, -1, SQLITE_TRANSIENT);

  int rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  if (rc != SQLITE_DONE) {
    set_sqlite_err(err, db, "保存地点失败");
    return false;
  }
  return true;
}

bool sg_location_store_save(SgLocationStore *store, const char *date,
                            const SgSavedLocation *value, const SgLocationSaveOptions *opts,
                            SgSavedLocation *out_saved, SgError *err) {
  if (!sg_is_valid_diary_date(date)) {
    sg_error_set(err, EINVAL, "日期无效");
    return false;
  }
  SgSavedLocation norm;
  if (!sg_normalize_saved_location(value, &norm, err)) return false;
  if (!normalize_binding(&norm, opts, &norm, err)) return false;
  sg_now_iso8601_utc(norm.selected_at);

  if (!bind_and_run_upsert(store->db, date, &norm, err)) return false;

  sqlite3_stmt *del = NULL;
  if (sqlite3_prepare_v2(store->db, "DELETE FROM migration_exclusions WHERE entry_date = ?;", -1, &del, NULL) == SQLITE_OK) {
    sqlite3_bind_text(del, 1, date, -1, SQLITE_TRANSIENT);
    sqlite3_step(del);
    sqlite3_finalize(del);
  }
  if (out_saved) *out_saved = norm;
  return true;
}

bool sg_location_store_remove(SgLocationStore *store, const char *date,
                              bool *out_removed, SgError *err) {
  if (out_removed) *out_removed = false;
  if (!sg_is_valid_diary_date(date)) {
    sg_error_set(err, EINVAL, "日期无效");
    return false;
  }
  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(store->db, "DELETE FROM entry_locations WHERE entry_date = ?;", -1, &stmt, NULL) != SQLITE_OK) {
    set_sqlite_err(err, store->db, "删除地点失败");
    return false;
  }
  sqlite3_bind_text(stmt, 1, date, -1, SQLITE_TRANSIENT);
  int rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  if (rc != SQLITE_DONE) {
    set_sqlite_err(err, store->db, "删除地点失败");
    return false;
  }
  if (out_removed) *out_removed = sqlite3_changes(store->db) > 0;
  return true;
}

bool sg_location_store_move_to_trash(SgLocationStore *store, const char *date,
                                     const char *trash_id, bool *out_removed, SgError *err) {
  if (out_removed) *out_removed = false;
  if (!sg_is_valid_diary_date(date) || !trash_id || !trash_id[0]) {
    sg_error_set(err, EINVAL, "回收地点信息无效");
    return false;
  }
  if (!exec_sql(store->db, "BEGIN IMMEDIATE;", err)) return false;

  char *ins_sql = sg_sprintf(
    "INSERT OR REPLACE INTO trashed_entry_locations(trash_id, original_date, %s) "
    "SELECT ?, entry_date, %s FROM entry_locations WHERE entry_date = ?;",
    LOCATION_COLUMNS, LOCATION_COLUMNS);
  sqlite3_stmt *ins = NULL;
  if (sqlite3_prepare_v2(store->db, ins_sql, -1, &ins, NULL) != SQLITE_OK) {
    free(ins_sql);
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    set_sqlite_err(err, store->db, "回收地点失败");
    return false;
  }
  free(ins_sql);
  sqlite3_bind_text(ins, 1, trash_id, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(ins, 2, date, -1, SQLITE_TRANSIENT);
  int rc = sqlite3_step(ins);
  sqlite3_finalize(ins);
  if (rc != SQLITE_DONE) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    set_sqlite_err(err, store->db, "回收地点失败");
    return false;
  }

  bool removed = false;
  if (!sg_location_store_remove(store, date, &removed, err)) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    return false;
  }
  if (!exec_sql(store->db, "COMMIT;", err)) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    return false;
  }
  if (out_removed) *out_removed = removed;
  return true;
}

bool sg_location_store_restore_from_trash(SgLocationStore *store, const char *trash_id,
                                          const char *date, bool *out_restored, SgError *err) {
  if (out_restored) *out_restored = false;
  if (!sg_is_valid_diary_date(date) || !trash_id || !trash_id[0]) {
    sg_error_set(err, EINVAL, "恢复地点信息无效");
    return false;
  }
  char *sel_sql = sg_sprintf("SELECT %s FROM trashed_entry_locations WHERE trash_id = ?;",
                             LOCATION_COLUMNS);
  sqlite3_stmt *sel = NULL;
  if (sqlite3_prepare_v2(store->db, sel_sql, -1, &sel, NULL) != SQLITE_OK) {
    free(sel_sql);
    set_sqlite_err(err, store->db, "读取回收地点失败");
    return false;
  }
  free(sel_sql);
  sqlite3_bind_text(sel, 1, trash_id, -1, SQLITE_TRANSIENT);
  int rc = sqlite3_step(sel);
  if (rc == SQLITE_DONE) {
    sqlite3_finalize(sel);
    return true;
  }
  if (rc != SQLITE_ROW) {
    sqlite3_finalize(sel);
    set_sqlite_err(err, store->db, "读取回收地点失败");
    return false;
  }
  SgSavedLocation loc;
  row_to_location(sel, 0, &loc);
  sqlite3_finalize(sel);

  if (!exec_sql(store->db, "BEGIN IMMEDIATE;", err)) return false;
  if (!bind_and_run_upsert(store->db, date, &loc, err)) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    return false;
  }
  sqlite3_stmt *del = NULL;
  if (sqlite3_prepare_v2(store->db, "DELETE FROM trashed_entry_locations WHERE trash_id = ?;", -1, &del, NULL) != SQLITE_OK) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    set_sqlite_err(err, store->db, "清理回收地点失败");
    return false;
  }
  sqlite3_bind_text(del, 1, trash_id, -1, SQLITE_TRANSIENT);
  rc = sqlite3_step(del);
  sqlite3_finalize(del);
  if (rc != SQLITE_DONE || !exec_sql(store->db, "COMMIT;", err)) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    return false;
  }
  if (out_restored) *out_restored = true;
  return true;
}

bool sg_location_store_remove_trash_entries(SgLocationStore *store, const SgStringList *ids,
                                            size_t *out_removed, SgError *err) {
  if (out_removed) *out_removed = 0;
  if (!ids || ids->count == 0) return true;

  SgStringList uniq;
  sg_string_list_init(&uniq);
  for (size_t i = 0; i < ids->count; i++) {
    if (ids->items[i] && ids->items[i][0] && !sg_string_list_contains(&uniq, ids->items[i])) {
      sg_string_list_push(&uniq, ids->items[i]);
    }
  }
  if (uniq.count == 0) {
    sg_string_list_free(&uniq);
    return true;
  }
  if (!exec_sql(store->db, "BEGIN IMMEDIATE;", err)) {
    sg_string_list_free(&uniq);
    return false;
  }
  sqlite3_stmt *del = NULL;
  if (sqlite3_prepare_v2(store->db, "DELETE FROM trashed_entry_locations WHERE trash_id = ?;", -1, &del, NULL) != SQLITE_OK) {
    sg_string_list_free(&uniq);
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    set_sqlite_err(err, store->db, "准备删除回收地点失败");
    return false;
  }
  size_t total = 0;
  for (size_t i = 0; i < uniq.count; i++) {
    sqlite3_reset(del);
    sqlite3_bind_text(del, 1, uniq.items[i], -1, SQLITE_TRANSIENT);
    if (sqlite3_step(del) != SQLITE_DONE) {
      sqlite3_finalize(del);
      sg_string_list_free(&uniq);
      sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
      set_sqlite_err(err, store->db, "删除回收地点失败");
      return false;
    }
    total += (size_t)sqlite3_changes(store->db);
  }
  sqlite3_finalize(del);
  sg_string_list_free(&uniq);
  if (!exec_sql(store->db, "COMMIT;", err)) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    return false;
  }
  if (out_removed) *out_removed = total;
  return true;
}

bool sg_location_store_get_exclusions(SgLocationStore *store,
                                      SgMigrationExclusion **out_items, size_t *out_count,
                                      SgError *err) {
  *out_items = NULL;
  *out_count = 0;
  sqlite3_stmt *stmt = NULL;
  const char *sql = "SELECT entry_date, source_label, source_key, skipped_at "
                    "FROM migration_exclusions ORDER BY entry_date;";
  if (sqlite3_prepare_v2(store->db, sql, -1, &stmt, NULL) != SQLITE_OK) {
    set_sqlite_err(err, store->db, "读取跳过地点失败");
    return false;
  }
  size_t count = 0, cap = 0;
  SgMigrationExclusion *items = NULL;
  int rc;
  while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    if (count == cap) {
      cap = cap ? cap * 2 : 16;
      items = sg_realloc_array(items, cap, sizeof(SgMigrationExclusion));
    }
    const char *d = (const char *)sqlite3_column_text(stmt, 0);
    const char *sl = (const char *)sqlite3_column_text(stmt, 1);
    const char *sk = (const char *)sqlite3_column_text(stmt, 2);
    const char *sa = (const char *)sqlite3_column_text(stmt, 3);
    snprintf(items[count].date, sizeof(items[count].date), "%s", d ? d : "");
    items[count].source_label = sg_strdup(sl ? sl : "");
    items[count].source_key = sg_strdup(sk ? sk : "");
    items[count].skipped_at = sg_strdup(sa ? sa : "");
    count++;
  }
  sqlite3_finalize(stmt);
  if (rc != SQLITE_DONE) {
    sg_migration_exclusions_free(items, count);
    set_sqlite_err(err, store->db, "读取跳过地点失败");
    return false;
  }
  *out_items = items;
  *out_count = count;
  return true;
}

bool sg_location_store_skip_migration(SgLocationStore *store,
                                      const SgMigrationEntryRef *entries, size_t count,
                                      SgError *err) {
  if (!entries || count == 0) {
    sg_error_set(err, EINVAL, "没有可跳过的地点记录");
    return false;
  }
  char skipped_at[32];
  sg_now_iso8601_utc(skipped_at);
  if (!exec_sql(store->db, "BEGIN IMMEDIATE;", err)) return false;

  const char *sql =
    "INSERT INTO migration_exclusions(entry_date, source_label, source_key, skipped_at) "
    "VALUES (?, ?, ?, ?) "
    "ON CONFLICT(entry_date) DO UPDATE SET "
    "  source_label = excluded.source_label, source_key = excluded.source_key, skipped_at = excluded.skipped_at;";
  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(store->db, sql, -1, &stmt, NULL) != SQLITE_OK) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    set_sqlite_err(err, store->db, "准备跳过地点失败");
    return false;
  }
  for (size_t i = 0; i < count; i++) {
    char *key = sg_normalize_location_key(entries[i].source_key);
    if (!sg_is_valid_diary_date(entries[i].date) || !key[0]) {
      free(key);
      sqlite3_finalize(stmt);
      sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
      sg_error_set(err, EINVAL, "待跳过地点记录无效");
      return false;
    }
    char *label = sg_clean_singleline_string(entries[i].source_label, 160, true);
    sqlite3_reset(stmt);
    sqlite3_bind_text(stmt, 1, entries[i].date, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, label, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, key, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, skipped_at, -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(stmt);
    free(label);
    free(key);
    if (rc != SQLITE_DONE) {
      sqlite3_finalize(stmt);
      sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
      set_sqlite_err(err, store->db, "写入跳过地点失败");
      return false;
    }
  }
  sqlite3_finalize(stmt);
  if (!exec_sql(store->db, "COMMIT;", err)) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    return false;
  }
  return true;
}

bool sg_location_store_reset_skips(SgLocationStore *store, size_t *out_changes, SgError *err) {
  if (out_changes) *out_changes = 0;
  if (!exec_sql(store->db, "DELETE FROM migration_exclusions;", err)) return false;
  if (out_changes) *out_changes = (size_t)sqlite3_changes(store->db);
  return true;
}

bool sg_location_store_backup_to(SgLocationStore *store, const char *target_path, SgError *err) {
  if (!target_path || !target_path[0]) {
    sg_error_set(err, EINVAL, "地点数据库备份路径无效");
    return false;
  }
  if (sg_file_exists(target_path)) {
    sg_error_set(err, EEXIST, "地点数据库备份已存在");
    return false;
  }
  char *dir = sg_path_dirname(target_path);
  bool mk = sg_mkdir_p(dir, err);
  free(dir);
  if (!mk) return false;

  char uuid[37];
  sg_uuid_v4(uuid);
  char *tmp = sg_sprintf("%s.%ld.%.8s.tmp", target_path, (long)getpid(), uuid);
  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(store->db, "VACUUM INTO ?;", -1, &stmt, NULL) != SQLITE_OK) {
    free(tmp);
    set_sqlite_err(err, store->db, "准备备份地点数据库失败");
    return false;
  }
  sqlite3_bind_text(stmt, 1, tmp, -1, SQLITE_TRANSIENT);
  int rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  if (rc != SQLITE_DONE) {
    unlink(tmp);
    free(tmp);
    set_sqlite_err(err, store->db, "备份地点数据库失败");
    return false;
  }
  if (rename(tmp, target_path) != 0) {
    int e = errno;
    unlink(tmp);
    free(tmp);
    sg_error_set_errno(err, e, "完成地点数据库备份失败");
    return false;
  }
  free(tmp);
  return true;
}

bool sg_location_store_apply_migration(SgLocationStore *store,
                                       const SgMigrationEntryRef *entries, size_t entry_count,
                                       const SgSavedLocation *candidate,
                                       const SgMigrationScope *scope,
                                       const char *backup_path,
                                       SgMigrationRun *out_run, SgError *err) {
  if (out_run) memset(out_run, 0, sizeof(*out_run));
  if (!entries || entry_count == 0) {
    sg_error_set(err, EINVAL, "没有可迁移的地点记录");
    return false;
  }
  SgSavedLocation loc;
  if (!sg_normalize_saved_location(candidate, &loc, err)) return false;

  char run_id[37];
  sg_uuid_v4(run_id);
  char started_at[32];
  sg_now_iso8601_utc(started_at);

  const char *res_method = (scope && scope->type == SG_MIG_SCOPE_SINGLE)
    ? "migration_single"
    : (scope && scope->type == SG_MIG_SCOPE_RANGE)
      ? "migration_range"
      : "migration_group";

  if (!exec_sql(store->db, "BEGIN IMMEDIATE;", err)) return false;

  char *clean_backup = sg_clean_singleline_string(backup_path ? backup_path : "", 1000, false);
  sqlite3_stmt *run_ins = NULL;
  if (sqlite3_prepare_v2(store->db,
      "INSERT INTO migration_runs(run_id, started_at, status, backup_path) VALUES (?, ?, 'running', ?);",
      -1, &run_ins, NULL) != SQLITE_OK) {
    free(clean_backup);
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    set_sqlite_err(err, store->db, "创建迁移批次失败");
    return false;
  }
  sqlite3_bind_text(run_ins, 1, run_id, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(run_ins, 2, started_at, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(run_ins, 3, clean_backup, -1, SQLITE_TRANSIENT);
  int rc = sqlite3_step(run_ins);
  sqlite3_finalize(run_ins);
  free(clean_backup);
  if (rc != SQLITE_DONE) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    set_sqlite_err(err, store->db, "创建迁移批次失败");
    return false;
  }

  char *ins_sql = sg_sprintf("INSERT INTO entry_locations(entry_date, %s) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);",
                             LOCATION_COLUMNS);
  sqlite3_stmt *ins = NULL;
  sqlite3_stmt *del_excl = NULL;
  if (sqlite3_prepare_v2(store->db, ins_sql, -1, &ins, NULL) != SQLITE_OK
      || sqlite3_prepare_v2(store->db, "DELETE FROM migration_exclusions WHERE entry_date = ?;", -1, &del_excl, NULL) != SQLITE_OK) {
    free(ins_sql);
    if (ins) sqlite3_finalize(ins);
    if (del_excl) sqlite3_finalize(del_excl);
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    set_sqlite_err(err, store->db, "准备插入迁移坐标失败");
    return false;
  }
  free(ins_sql);

  for (size_t i = 0; i < entry_count; i++) {
    if (!sg_is_valid_diary_date(entries[i].date)) {
      sqlite3_finalize(ins);
      sqlite3_finalize(del_excl);
      sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
      sg_error_set(err, EINVAL, "待迁移日期无效");
      return false;
    }
    SgLocationSaveOptions opts = {
      .source_label = entries[i].source_label,
      .source_key = entries[i].source_key,
      .binding_mode = "frontmatter",
      .resolution_method = res_method,
      .migration_run_id = run_id,
    };
    SgSavedLocation bound = loc;
    if (!normalize_binding(&loc, &opts, &bound, err)) {
      sqlite3_finalize(ins);
      sqlite3_finalize(del_excl);
      sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
      return false;
    }
    sqlite3_reset(ins);
    sqlite3_bind_text(ins, 1, entries[i].date, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(ins, 2, bound.provider, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(ins, 3, bound.poi_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(ins, 4, bound.display_name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(ins, 5, bound.address, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(ins, 6, bound.district, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(ins, 7, bound.adcode, -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(ins, 8, bound.longitude);
    sqlite3_bind_double(ins, 9, bound.latitude);
    sqlite3_bind_text(ins, 10, bound.coordinate_system, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(ins, 11, bound.source_label, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(ins, 12, bound.source_key, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(ins, 13, bound.binding_mode, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(ins, 14, bound.resolution_method, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(ins, 15, bound.migration_run_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(ins, 16, started_at, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(ins) != SQLITE_DONE) {
      sqlite3_finalize(ins);
      sqlite3_finalize(del_excl);
      sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
      set_sqlite_err(err, store->db, "写入迁移坐标失败");
      return false;
    }
    sqlite3_reset(del_excl);
    sqlite3_bind_text(del_excl, 1, entries[i].date, -1, SQLITE_TRANSIENT);
    sqlite3_step(del_excl);
  }
  sqlite3_finalize(ins);
  sqlite3_finalize(del_excl);

  size_t alias_count = 0;
  if (!scope || scope->type != SG_MIG_SCOPE_SINGLE) {
    sqlite3_stmt *al = NULL;
    const char *al_sql =
      "INSERT INTO location_aliases("
      "  source_label, source_key, valid_from, valid_to, provider, poi_id, display_name, "
      "  address, district, adcode, longitude, latitude, coordinate_system, migration_run_id, confirmed_at"
      ") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";
    if (sqlite3_prepare_v2(store->db, al_sql, -1, &al, NULL) != SQLITE_OK) {
      sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
      set_sqlite_err(err, store->db, "写入地点别名失败");
      return false;
    }
    char *flabel = sg_clean_singleline_string(entries[0].source_label, 160, true);
    char *fkey = sg_normalize_location_key(entries[0].source_key);
    sqlite3_bind_text(al, 1, flabel, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(al, 2, fkey, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(al, 3, (scope && scope->type == SG_MIG_SCOPE_RANGE) ? scope->start_date : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(al, 4, (scope && scope->type == SG_MIG_SCOPE_RANGE) ? scope->end_date : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(al, 5, loc.provider, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(al, 6, loc.poi_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(al, 7, loc.display_name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(al, 8, loc.address, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(al, 9, loc.district, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(al, 10, loc.adcode, -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(al, 11, loc.longitude);
    sqlite3_bind_double(al, 12, loc.latitude);
    sqlite3_bind_text(al, 13, loc.coordinate_system, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(al, 14, run_id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(al, 15, started_at, -1, SQLITE_TRANSIENT);
    rc = sqlite3_step(al);
    free(flabel);
    free(fkey);
    sqlite3_finalize(al);
    if (rc != SQLITE_DONE) {
      sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
      set_sqlite_err(err, store->db, "写入地点别名失败");
      return false;
    }
    alias_count = 1;
  }

  sqlite3_stmt *upd = NULL;
  if (sqlite3_prepare_v2(store->db,
      "UPDATE migration_runs SET completed_at = ?, status = 'completed', created_count = ?, alias_count = ? WHERE run_id = ?;",
      -1, &upd, NULL) != SQLITE_OK) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    set_sqlite_err(err, store->db, "更新迁移状态失败");
    return false;
  }
  sqlite3_bind_text(upd, 1, started_at, -1, SQLITE_TRANSIENT);
  sqlite3_bind_int64(upd, 2, (sqlite3_int64)entry_count);
  sqlite3_bind_int64(upd, 3, (sqlite3_int64)alias_count);
  sqlite3_bind_text(upd, 4, run_id, -1, SQLITE_TRANSIENT);
  rc = sqlite3_step(upd);
  sqlite3_finalize(upd);
  if (rc != SQLITE_DONE || !exec_sql(store->db, "COMMIT;", err)) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    return false;
  }

  if (out_run) {
    snprintf(out_run->run_id, sizeof(out_run->run_id), "%s", run_id);
    snprintf(out_run->started_at, sizeof(out_run->started_at), "%s", started_at);
    snprintf(out_run->completed_at, sizeof(out_run->completed_at), "%s", started_at);
    snprintf(out_run->status, sizeof(out_run->status), "%s", "completed");
    out_run->backup_path = sg_strdup(backup_path ? backup_path : "");
    out_run->created_count = entry_count;
    out_run->alias_count = alias_count;
  }
  return true;
}

bool sg_location_store_latest_completed_migration(SgLocationStore *store, bool *out_found,
                                                  SgMigrationRun *out_run, SgError *err) {
  *out_found = false;
  if (out_run) memset(out_run, 0, sizeof(*out_run));
  sqlite3_stmt *stmt = NULL;
  const char *sql =
    "SELECT run_id, started_at, completed_at, undone_at, status, backup_path, created_count, alias_count "
    "FROM migration_runs WHERE status = 'completed' "
    "ORDER BY completed_at DESC, started_at DESC, rowid DESC LIMIT 1;";
  if (sqlite3_prepare_v2(store->db, sql, -1, &stmt, NULL) != SQLITE_OK) {
    set_sqlite_err(err, store->db, "查询迁移历史失败");
    return false;
  }
  int rc = sqlite3_step(stmt);
  if (rc == SQLITE_ROW) {
    *out_found = true;
    if (out_run) {
      col_str(stmt, 0, out_run->run_id, sizeof(out_run->run_id), "");
      col_str(stmt, 1, out_run->started_at, sizeof(out_run->started_at), "");
      col_str(stmt, 2, out_run->completed_at, sizeof(out_run->completed_at), "");
      col_str(stmt, 3, out_run->undone_at, sizeof(out_run->undone_at), "");
      col_str(stmt, 4, out_run->status, sizeof(out_run->status), "");
      const char *bp = (const char *)sqlite3_column_text(stmt, 5);
      out_run->backup_path = sg_strdup(bp ? bp : "");
      out_run->created_count = (size_t)sqlite3_column_int64(stmt, 6);
      out_run->alias_count = (size_t)sqlite3_column_int64(stmt, 7);
    }
  } else if (rc != SQLITE_DONE) {
    sqlite3_finalize(stmt);
    set_sqlite_err(err, store->db, "查询迁移历史失败");
    return false;
  }
  sqlite3_finalize(stmt);
  return true;
}

static size_t delete_by_run(sqlite3 *db, const char *sql, const char *run_id, SgError *err) {
  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
    set_sqlite_err(err, db, "撤销迁移失败");
    return SIZE_MAX;
  }
  sqlite3_bind_text(stmt, 1, run_id, -1, SQLITE_TRANSIENT);
  int rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  if (rc != SQLITE_DONE) {
    set_sqlite_err(err, db, "撤销迁移失败");
    return SIZE_MAX;
  }
  return (size_t)sqlite3_changes(db);
}

bool sg_location_store_undo_latest_migration(SgLocationStore *store,
                                             SgMigrationRun *out_undone, SgError *err) {
  if (out_undone) memset(out_undone, 0, sizeof(*out_undone));
  bool found = false;
  SgMigrationRun run = {0};
  if (!sg_location_store_latest_completed_migration(store, &found, &run, err)) return false;
  if (!found) {
    sg_error_set(err, ENOENT, "没有可撤销的地点迁移");
    return false;
  }
  char undone_at[32];
  sg_now_iso8601_utc(undone_at);
  if (!exec_sql(store->db, "BEGIN IMMEDIATE;", err)) {
    sg_migration_run_free(&run);
    return false;
  }

  size_t active = delete_by_run(store->db, "DELETE FROM entry_locations WHERE migration_run_id = ?;", run.run_id, err);
  size_t trashed = active != SIZE_MAX
    ? delete_by_run(store->db, "DELETE FROM trashed_entry_locations WHERE migration_run_id = ?;", run.run_id, err)
    : SIZE_MAX;
  size_t aliases = trashed != SIZE_MAX
    ? delete_by_run(store->db, "DELETE FROM location_aliases WHERE migration_run_id = ?;", run.run_id, err)
    : SIZE_MAX;

  if (aliases == SIZE_MAX) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    sg_migration_run_free(&run);
    return false;
  }

  sqlite3_stmt *upd = NULL;
  if (sqlite3_prepare_v2(store->db, "UPDATE migration_runs SET status = 'undone', undone_at = ? WHERE run_id = ?;", -1, &upd, NULL) != SQLITE_OK) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    sg_migration_run_free(&run);
    set_sqlite_err(err, store->db, "更新撤销状态失败");
    return false;
  }
  sqlite3_bind_text(upd, 1, undone_at, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(upd, 2, run.run_id, -1, SQLITE_TRANSIENT);
  int rc = sqlite3_step(upd);
  sqlite3_finalize(upd);
  if (rc != SQLITE_DONE || !exec_sql(store->db, "COMMIT;", err)) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    sg_migration_run_free(&run);
    return false;
  }

  snprintf(run.status, sizeof(run.status), "%s", "undone");
  snprintf(run.undone_at, sizeof(run.undone_at), "%s", undone_at);
  run.removed_count = active + trashed;
  run.removed_alias_count = aliases;
  if (out_undone) *out_undone = run;
  else sg_migration_run_free(&run);
  return true;
}

void sg_migration_run_free(SgMigrationRun *run) {
  if (!run) return;
  free(run->backup_path);
  memset(run, 0, sizeof(*run));
}

void sg_migration_exclusions_free(SgMigrationExclusion *items, size_t count) {
  if (!items) return;
  for (size_t i = 0; i < count; i++) {
    free(items[i].source_label);
    free(items[i].source_key);
    free(items[i].skipped_at);
  }
  free(items);
}
