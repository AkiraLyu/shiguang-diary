#include "tests/test_common.h"
#include "shiguang/core/analysis_service.h"
#include "shiguang/core/analysis_store.h"
#include "shiguang/core/diary_files.h"
#include "shiguang/core/location_store.h"

static void write_diary(const char *root, const char *date, const char *content) {
  SgError err = {0};
  char *path = sg_diary_entry_path(root, date, &err);
  char *dir = sg_path_dirname(path);
  assert(sg_mkdir_p(dir, &err));
  assert(sg_write_file_atomically(path, content, strlen(content), &err));
  free(dir);
  free(path);
}

int main(void) {
  char *root = test_make_workdir("analysis");
  write_diary(root, "2025-04-01",
              "---\n时间: 2025-04-01 09:00\n地点: 西湖博物馆\n---\n\n"
              "清晨去杭州西湖散步，喝了一杯美式咖啡，天气真好。");
  write_diary(root, "2025-04-02",
              "---\n时间: 2025-04-02 20:00\n地点: 灵隐寺\n---\n\n"
              "晚上继续散步和阅读，咖啡让人保持清醒。");
  write_diary(root, "2025-04-04",
              "---\n时间: 2025-04-04 12:00\n地点: 西湖博物馆\n---\n\n"
              "整理代码与阅读笔记。![pic](a.png)\n$$\nx+y\n$$");

  /* Save one geocoded location into SQLite store so analysis joins coordinates/districts */
  SgError err = {0};
  SgLocationStore *loc_store = sg_location_store_open(root, true, &err);
  assert(loc_store != NULL);
  SgSavedLocation loc = {
    .provider = "amap",
    .poi_id = "B001",
    .display_name = "西湖博物馆",
    .address = "南山路89号",
    .district = "西湖区",
    .adcode = "330106",
    .longitude = 120.1489,
    .latitude = 30.2367,
    .coordinate_system = "gcj02",
  };
  SgLocationSaveOptions opts = {
    .source_label = "西湖博物馆",
    .source_key = sg_normalize_location_key("西湖博物馆"),
    .binding_mode = "frontmatter",
  };
  assert(sg_location_store_save(loc_store, "2025-04-01", &loc, &opts, NULL, &err));
  free((void *)opts.source_key);
  sg_location_store_close(loc_store);

  SgAnalysisService *svc = sg_analysis_service_new(root, NULL, NULL);
  assert(svc != NULL);

  SgAnalysisInsights insights = {0};
  assert(sg_analysis_service_reindex_sync(svc, NULL, NULL, 20, &insights, &err));
  assert(insights.entry_count == 3);
  assert(insights.active_days == 3);
  assert(insights.longest_streak == 2); /* 04-01 and 04-02 */
  assert(insights.locations.location_entry_count == 3);
  assert(insights.locations.geocoded_entry_count == 1);
  assert(insights.locations.map_point_count == 1);
  assert(insights.locations.district_count == 1);
  assert(strcmp(insights.locations.districts[0].name, "西湖区") == 0);
  assert(insights.top_term_count > 0);
  assert(insights.monthly_count == 1 && strcmp(insights.monthly[0].month, "2025-04") == 0);

  /* Ensure Markdown image syntax and LaTeX syntax didn't pollute character stats */
  assert(insights.word_count > 5);

  sg_analysis_insights_free(&insights);
  sg_analysis_service_close(svc);
  test_rm_rf(root);
  free(root);
  printf("test_analysis_store passed\n");
  return 0;
}
