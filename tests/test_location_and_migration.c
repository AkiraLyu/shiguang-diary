#include "tests/test_common.h"
#include "shiguang/core/config.h"
#include "shiguang/core/diary_files.h"
#include "shiguang/core/location_migration.h"
#include "shiguang/core/location_service.h"
#include "shiguang/core/location_store.h"

typedef struct MockHttpState {
  char last_url[2048];
  const char *body;
  const char *content_type;
  int status_code;
} MockHttpState;

static bool mock_http_get(void *user_data, const char *url, const char *accept_header,
                          int timeout_ms, size_t max_bytes, SgCancelToken *cancel_token,
                          SgHttpResponse *out_response, SgError *err) {
  (void)accept_header;
  (void)timeout_ms;
  (void)max_bytes;
  (void)cancel_token;
  (void)err;
  MockHttpState *st = user_data;
  snprintf(st->last_url, sizeof(st->last_url), "%s", url ? url : "");
  memset(out_response, 0, sizeof(*out_response));
  out_response->status_code = st->status_code;
  out_response->content_type = sg_strdup(st->content_type ? st->content_type : "application/json");
  sg_buffer_init(&out_response->body);
  if (st->body) sg_buffer_append_str(&out_response->body, st->body);
  out_response->declared_length = (int64_t)out_response->body.len;
  return true;
}

static const uint8_t MOCK_WRAP_KEY[32] = {
  0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
  0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff, 0x01,
  0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09,
  0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x20
};

static SgKeyringStatus mock_kr_status(void *ud, const char *store) {
  (void)ud;
  (void)store;
  SgKeyringStatus st = {.backend = "mock-keyring", .available = true, .supported = true};
  return st;
}

static bool mock_kr_wrap(void *ud, const char *store, bool create_if_missing,
                         uint8_t out_key[32], SgError *err) {
  (void)ud;
  (void)store;
  (void)create_if_missing;
  (void)err;
  memcpy(out_key, MOCK_WRAP_KEY, 32);
  return true;
}

static void write_md(const char *root, const char *date, const char *location) {
  SgError err = {0};
  char *path = sg_diary_entry_path(root, date, &err);
  char *dir = sg_path_dirname(path);
  assert(sg_mkdir_p(dir, &err));
  char *txt = sg_sprintf("---\n时间: %s 12:00\n地点: %s\n---\n\n测试日记\n", date, location);
  assert(sg_write_file_atomically(path, txt, strlen(txt), &err));
  free(txt);
  free(dir);
  free(path);
}

static void test_config_and_keyring_encryption(void) {
  char *dir = test_make_workdir("cfg");
  char *cfg_path = sg_path_join(dir, "config.json");
  SgKeyring kr = {.get_status = mock_kr_status, .get_wrapping_key = mock_kr_wrap};

  SgAppConfig cfg;
  sg_app_config_init_defaults(&cfg);
  SgError err = {0};

  SgConfigPatch p1 = {
    .has_diary_root = true, .diary_root = "/tmp/diary-demo",
    .has_dark_mode = true, .dark_mode = true,
    .has_zoom = true, .zoom = 125,
    .has_background_transparency = true, .background_transparency = 23, /* rounds to step 5 -> 25 */
    .has_show_navigator = true, .show_navigator = false,
    .has_amap_key = true, .amap_key = "test_amap_secret_key_123456"
  };
  assert(sg_config_apply_patch(&cfg, &kr, "auto", &p1, &err));
  assert(cfg.dark_mode == true);
  assert(cfg.zoom == 125);
  assert(cfg.background_transparency == 25);
  assert(cfg.show_navigator == false);
  assert(cfg.amap_key_encrypted != NULL);
  assert(sg_config_save(cfg_path, &cfg, &err));

  SgAppConfig loaded;
  assert(sg_config_load(cfg_path, &loaded, &err));
  assert(loaded.dark_mode == true);
  assert(loaded.zoom == 125);
  assert(loaded.background_transparency == 25);
  char *decrypted = NULL;
  assert(sg_config_current_amap_key(&loaded, &kr, &decrypted, &err));
  assert(decrypted != NULL && strcmp(decrypted, "test_amap_secret_key_123456") == 0);
  free(decrypted);

  sg_app_config_free(&cfg);
  sg_app_config_free(&loaded);
  free(cfg_path);
  test_rm_rf(dir);
  free(dir);
}

static void test_amap_search_and_marker_url(void) {
  MockHttpState st = {
    .status_code = 200,
    .content_type = "application/json",
    .body = "{\"status\":\"1\",\"tips\":[{\"id\":\"B123\",\"name\":\"西湖断桥\",\"address\":\"北山街\","
            "\"district\":\"西湖区\",\"adcode\":\"330106\",\"location\":\"120.1512,30.2594\"}]}"
  };
  SgHttpTransport http = {.user_data = &st, .get = mock_http_get};
  SgError err = {0};

  SgSavedLocation *cands = NULL;
  size_t count = 0;
  assert(sg_amap_search(&http, "k_valid_123456", "断桥", "330100", true, NULL,
                        &cands, &count, &err));
  assert(count == 1);
  assert(strcmp(cands[0].display_name, "西湖断桥") == 0);
  assert(strcmp(cands[0].district, "西湖区") == 0);
  assert(cands[0].longitude > 120.0 && cands[0].latitude > 30.0);

  char *url = sg_build_amap_marker_url(&cands[0], &err);
  assert(url != NULL && strstr(url, "uri.amap.com/marker") != NULL);
  free(url);
  free(cands);
}

static void test_migration_apply_skip_undo(void) {
  char *root = test_make_workdir("mig");
  write_md(root, "2024-01-01", "西湖风景区");
  write_md(root, "2024-01-02", "西湖风景区");
  write_md(root, "2024-01-03", "未知茶馆");

  SgError err = {0};
  SgLocationStore *store = sg_location_store_open(root, true, &err);
  assert(store != NULL);

  SgLocationMigrationStatus st = {0};
  assert(sg_scan_location_migration(root, store, NULL, &st, &err));
  assert(st.summary.location_entry_count == 3);
  assert(st.summary.pending_group_count == 2);
  assert(st.summary.pending_entry_count == 3);

  const char *xihu_key = NULL;
  const char *tea_key = NULL;
  for (size_t i = 0; i < st.group_count; i++) {
    if (strcmp(st.groups[i].source_label, "西湖风景区") == 0) xihu_key = st.groups[i].source_key;
    if (strcmp(st.groups[i].source_label, "未知茶馆") == 0) tea_key = st.groups[i].source_key;
  }
  assert(xihu_key != NULL && tea_key != NULL);
  char *xk_copy = sg_strdup(xihu_key);
  char *tk_copy = sg_strdup(tea_key);
  sg_location_migration_status_free(&st);

  /* Apply migration for 西湖风景区 */
  SgSavedLocation cand = {
    .provider = "amap",
    .poi_id = "B_XIHU",
    .display_name = "杭州西湖风景名胜区",
    .district = "西湖区",
    .adcode = "330106",
    .longitude = 120.1489,
    .latitude = 30.2367,
    .coordinate_system = "gcj02",
  };
  SgMigrationScope scope = {.type = SG_MIG_SCOPE_ALL};
  SgMigrationApplyResult ares = {0};
  assert(sg_apply_location_migration(root, store, xk_copy, &cand, &scope, &ares, &err));
  assert(ares.status.summary.confirmed_entry_count == 2);
  assert(ares.status.summary.pending_group_count == 1);
  assert(ares.status.has_latest_migration);
  sg_migration_apply_result_free(&ares);

  /* Skip 未知茶馆 -> reset skips */
  assert(sg_skip_location_migration(root, store, tk_copy, &scope, &st, &err));
  assert(st.summary.skipped_entry_count == 1);
  assert(st.summary.pending_group_count == 0);
  sg_location_migration_status_free(&st);

  assert(sg_reset_location_migration_skips(root, store, &st, &err));
  assert(st.summary.skipped_entry_count == 0);
  assert(st.summary.pending_group_count == 1);
  sg_location_migration_status_free(&st);

  /* Undo latest migration restores 2 pending entries */
  SgMigrationUndoResult ures = {0};
  assert(sg_undo_latest_location_migration(root, store, &ures, &err));
  assert(ures.status.summary.confirmed_entry_count == 0);
  assert(ures.status.summary.pending_entry_count == 3);
  sg_migration_undo_result_free(&ures);

  free(xk_copy);
  free(tk_copy);
  sg_location_store_close(store);
  test_rm_rf(root);
  free(root);
}

int main(void) {
  test_config_and_keyring_encryption();
  test_amap_search_and_marker_url();
  test_migration_apply_skip_undo();
  printf("test_location_and_migration passed\n");
  return 0;
}
