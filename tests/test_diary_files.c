#include "tests/test_common.h"
#include "shiguang/core/diary_files.h"
#include "shiguang/core/frontmatter.h"
#include "shiguang/core/media_import.h"
#include "shiguang/core/trash_store.h"

static void test_diary_listing_and_images(void) {
  char *root = test_make_workdir("diary");
  SgError err = {0};

  SgStringList dates;
  sg_string_list_init(&dates);
  assert(sg_list_diary_dates(root, true, true, &dates, &err));
  assert(dates.count == 0);
  sg_string_list_free(&dates);

  char *d24 = sg_path_join(root, "2024");
  assert(sg_mkdir_p(d24, &err));
  char *d24_media = sg_path_join(d24, "media");
  assert(sg_mkdir_p(d24_media, &err));
  char *lake_png = sg_path_join(d24_media, "lake.png");
  const uint8_t png_hdr[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0, 0};
  assert(sg_write_file_atomically(lake_png, png_hdr, sizeof(png_hdr), &err));

  char *p1 = sg_diary_entry_path(root, "2024-03-01", &err);
  char *p2 = sg_diary_entry_path(root, "2024-03-15", &err);
  const char *c1 = "---\n时间: 2024-03-01 09:00\n天气: 晴\n地点: 西湖\n---\n\n晨光微熹。\n";
  const char *c2 = "---\n时间: 2024-03-15 21:00\n---\n\n![lake](media/lake.png)\n";
  assert(sg_write_file_atomically(p1, c1, strlen(c1), &err));
  assert(sg_write_file_atomically(p2, c2, strlen(c2), &err));

  sg_string_list_init(&dates);
  assert(sg_list_diary_dates(root, false, true, &dates, &err));
  assert(dates.count == 2);
  assert(strcmp(dates.items[0], "2024-03-15") == 0);
  assert(strcmp(dates.items[1], "2024-03-01") == 0);

  /* Resolve safe local image vs traversal attempt */
  char *resolved = NULL;
  const char *mime = NULL;
  assert(sg_resolve_diary_image_path(root, "2024-03-15", "media/lake.png", &resolved, &mime));
  assert(resolved != NULL && strstr(resolved, "lake.png") != NULL);
  assert(strcmp(mime, "image/png") == 0);
  free(resolved);

  resolved = NULL;
  assert(!sg_resolve_diary_image_path(root, "2024-03-15", "../../etc/passwd", &resolved, &mime));
  assert(!sg_resolve_diary_image_path(root, "2024-03-15", "https://example.com/a.png", &resolved, &mime));

  /* Media import copies safely with sanitized name and produces ../0.media/<date>/... */
  char *src_img = sg_path_join(root, "sample photo!.png");
  assert(sg_write_file_atomically(src_img, png_hdr, sizeof(png_hdr), &err));

  SgImportedMedia media = {0};
  assert(sg_copy_image_into_diary(root, "2024-03-15", src_img, 1024 * 1024, &media, &err));
  assert(media.filename != NULL && strncmp(media.path, "../0.media/2024-03-15/", 22) == 0);
  assert(sg_resolve_diary_image_path(root, "2024-03-15", media.path, &resolved, &mime));
  assert(resolved != NULL && sg_file_exists(resolved));
  free(resolved);
  sg_imported_media_free(&media);
  free(lake_png);
  free(d24_media);

  /* Image entry listing */
  SgDiaryImageEntry *img_entries = NULL;
  size_t img_count = 0;
  assert(sg_list_diary_image_entries(root, &dates, &img_entries, &img_count, &err));
  assert(img_count == 1);
  assert(strcmp(img_entries[0].date, "2024-03-15") == 0);
  assert(img_entries[0].image_count == 1);
  sg_diary_image_entries_free(img_entries, img_count);

  /* Trash move -> list -> restore conflict & clean restore -> empty */
  SgTrashMoveResult moved = {0};
  assert(sg_move_entry_to_trash(root, "2024-03-01", &moved, &err));
  assert(moved.deleted && moved.recoverable);
  assert(!sg_file_exists(p1));

  SgTrashEntry *tlist = NULL;
  size_t tcount = 0;
  assert(sg_list_trash_entries(root, &tlist, &tcount, &err));
  assert(tcount == 1);
  assert(strcmp(tlist[0].id, moved.id) == 0);

  /* Write a conflicting entry at 2024-03-01 and confirm conflict error */
  assert(sg_write_file_atomically(p1, "conflict", 8, &err));
  SgTrashRestoreResult rres = {0};
  assert(!sg_restore_trash_entry(root, moved.id, &rres, &err));
  assert(err.is_conflict);
  sg_trash_restore_result_free(&rres);

  /* Remove conflict, restore succeeds */
  unlink(p1);
  sg_error_clear(&err);
  assert(sg_restore_trash_entry(root, moved.id, &rres, &err));
  assert(rres.restored);
  assert(sg_file_exists(p1));
  sg_trash_restore_result_free(&rres);

  /* Move again and test permanent empty */
  sg_trash_move_result_free(&moved);
  sg_trash_entries_free(tlist, tcount);
  assert(sg_move_entry_to_trash(root, "2024-03-01", &moved, &err));
  SgTrashEmptyResult eres = {0};
  assert(sg_empty_trash_entries(root, &eres, &err));
  assert(eres.deleted_count == 1);
  sg_trash_empty_result_free(&eres);
  sg_trash_move_result_free(&moved);

  sg_string_list_free(&dates);
  free(src_img);
  free(p1);
  free(p2);
  free(d24);
  test_rm_rf(root);
  free(root);
}

static void test_frontmatter_roundtrip(void) {
  const char *raw =
    "---\n"
    "时间: 2025-05-01 18:30\n"
    "天气: 多云\n"
    "地点: 杭州西湖风景区\n"
    "mood: 平静\n"
    "---\n\n"
    "今天去散步了！\n";

  SgDiaryEntryData parsed = sg_parse_diary_entry("2025-05-01", raw);
  assert(strcmp(parsed.fields.time, "2025-05-01 18:30") == 0);
  assert(strcmp(parsed.fields.weather, "多云") == 0);
  assert(strcmp(parsed.fields.location, "杭州西湖风景区") == 0);
  assert(parsed.fields.extra_count == 1);
  assert(strstr(parsed.fields.extras[0].raw_line, "mood:") != NULL);
  assert(strstr(parsed.body, "今天去散步了") != NULL);

  char *ser = sg_serialize_diary_draft(&parsed.fields, parsed.body);
  assert(strstr(ser, "mood: 平静") != NULL);
  assert(strstr(ser, "地点: 杭州西湖风景区") != NULL);
  free(ser);
  sg_diary_entry_data_free(&parsed);
}

int main(void) {
  test_diary_listing_and_images();
  test_frontmatter_roundtrip();
  printf("test_diary_files passed\n");
  return 0;
}
