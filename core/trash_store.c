#include "shiguang/core/trash_store.h"
#include "shiguang/core/diary_files.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

bool sg_parse_trash_id(const char *id, SgTrashId *out) {
  if (out) memset(out, 0, sizeof(*out));
  if (!id) return false;
  size_t len = strlen(id);
  if (len < 13 || len >= 64) return false;
  if (strchr(id, '/') || strchr(id, '\\')) return false;
  if (strcmp(id + len - 3, ".md") != 0) return false;

  char date[11];
  memcpy(date, id, 10);
  date[10] = '\0';
  if (!sg_is_valid_diary_date(date)) return false;

  int seq = 0;
  if (len > 13) {
    if (id[10] != '.') return false;
    const char *p = id + 11;
    const char *end = id + len - 3;
    if (p == end) return false;
    for (const char *c = p; c < end; c++) {
      if (!isdigit((unsigned char)*c)) return false;
    }
    seq = atoi(p);
  }

  if (out) {
    out->valid = true;
    snprintf(out->id, sizeof(out->id), "%s", id);
    snprintf(out->date, sizeof(out->date), "%s", date);
    out->sequence = seq;
  }
  return true;
}

static bool require_regular_file(const char *target, const char *message, SgError *err) {
  struct stat st;
  if (lstat(target, &st) != 0) {
    sg_error_set_errno(err, errno, message);
    return false;
  }
  if (!S_ISREG(st.st_mode)) {
    sg_error_set(err, EINVAL, message);
    return false;
  }
  return true;
}

static bool move_file_without_overwrite(const char *source, const char *target, SgError *err) {
  int src_fd = open(source, O_RDONLY);
  if (src_fd < 0) {
    sg_error_set_errno(err, errno, "无法打开源文件");
    return false;
  }
  int dst_fd = open(target, O_WRONLY | O_CREAT | O_EXCL, 0644);
  if (dst_fd < 0) {
    int e = errno;
    close(src_fd);
    sg_error_set_errno(err, e, "无法写入目标文件");
    return false;
  }

  uint8_t buf[16384];
  bool ok = true;
  for (;;) {
    ssize_t n = read(src_fd, buf, sizeof(buf));
    if (n < 0) {
      if (errno == EINTR) continue;
      sg_error_set_errno(err, errno, "读取源文件失败");
      ok = false;
      break;
    }
    if (n == 0) break;
    ssize_t off = 0;
    while (off < n) {
      ssize_t w = write(dst_fd, buf + off, (size_t)(n - off));
      if (w < 0) {
        if (errno == EINTR) continue;
        sg_error_set_errno(err, errno, "写入目标文件失败");
        ok = false;
        break;
      }
      off += w;
    }
    if (!ok) break;
  }
  close(src_fd);
  if (ok && close(dst_fd) != 0) {
    sg_error_set_errno(err, errno, "关闭目标文件失败");
    ok = false;
  } else if (!ok) {
    close(dst_fd);
  }
  if (!ok) {
    unlink(target);
    return false;
  }
  if (unlink(source) != 0) {
    int e = errno;
    unlink(target);
    sg_error_set_errno(err, e, "移除源文件失败");
    return false;
  }
  return true;
}

bool sg_move_entry_to_trash(const char *diary_root, const char *date,
                            SgTrashMoveResult *out, SgError *err) {
  memset(out, 0, sizeof(*out));
  char *source = sg_diary_entry_path(diary_root, date, err);
  if (!source) return false;

  if (!require_regular_file(source, "日记文件无效", err)) {
    free(source);
    return false;
  }

  char *trash_dir = sg_path_join(diary_root, SG_TRASH_DIRECTORY_NAME);
  if (!sg_mkdir_p(trash_dir, err)) {
    free(trash_dir);
    free(source);
    return false;
  }

  for (int seq = 0;; seq++) {
    char *id = seq ? sg_sprintf("%s.%d.md", date, seq) : sg_sprintf("%s.md", date);
    char *target = sg_path_join(trash_dir, id);
    SgError mv_err;
    sg_error_clear(&mv_err);
    if (move_file_without_overwrite(source, target, &mv_err)) {
      free(target);
      free(trash_dir);
      free(source);
      out->id = id;
      snprintf(out->date, sizeof(out->date), "%s", date);
      out->deleted = true;
      out->recoverable = true;
      return true;
    }
    free(target);
    free(id);
    if (mv_err.code == EEXIST) continue;
    if (err) *err = mv_err;
    free(trash_dir);
    free(source);
    return false;
  }
}

static int cmp_trash_entries(const void *a, const void *b) {
  const SgTrashEntry *l = (const SgTrashEntry *)a;
  const SgTrashEntry *r = (const SgTrashEntry *)b;
  int d = strcmp(r->deleted_at, l->deleted_at);
  if (d != 0) return d;
  if (r->sequence != l->sequence) return r->sequence > l->sequence ? 1 : -1;
  return strcmp(r->date, l->date);
}

bool sg_list_trash_entries(const char *diary_root, SgTrashEntry **out_entries,
                           size_t *out_count, SgError *err) {
  *out_entries = NULL;
  *out_count = 0;
  if (!diary_root || !diary_root[0]) {
    sg_error_set(err, EINVAL, "日记目录无效");
    return false;
  }

  char *trash_dir = sg_path_join(diary_root, SG_TRASH_DIRECTORY_NAME);
  DIR *dir = opendir(trash_dir);
  if (!dir) {
    int e = errno;
    free(trash_dir);
    if (e == ENOENT) return true;
    sg_error_set_errno(err, e, "无法读取回收站");
    return false;
  }

  size_t count = 0, cap = 0;
  SgTrashEntry *list = NULL;
  struct dirent *ent;
  while ((ent = readdir(dir)) != NULL) {
    SgTrashId parsed;
    if (!sg_parse_trash_id(ent->d_name, &parsed)) continue;
    char *full = sg_path_join(trash_dir, parsed.id);
    struct stat st;
    if (lstat(full, &st) == 0 && S_ISREG(st.st_mode)) {
      if (count == cap) {
        cap = cap ? cap * 2 : 16;
        list = sg_realloc_array(list, cap, sizeof(SgTrashEntry));
      }
      int64_t ctime_ms = (int64_t)st.st_ctim.tv_sec * 1000LL + (int64_t)(st.st_ctim.tv_nsec / 1000000L);
      char iso[32];
      sg_format_ms_iso8601_utc(ctime_ms, iso);
      list[count].id = sg_strdup(parsed.id);
      snprintf(list[count].date, sizeof(list[count].date), "%s", parsed.date);
      list[count].sequence = parsed.sequence;
      list[count].deleted_at = sg_strdup(iso);
      count++;
    }
    free(full);
  }
  closedir(dir);
  free(trash_dir);

  if (count > 1) qsort(list, count, sizeof(SgTrashEntry), cmp_trash_entries);
  *out_entries = list;
  *out_count = count;
  return true;
}

bool sg_delete_trash_entry(const char *diary_root, const char *id,
                           SgTrashDeleteResult *out, SgError *err) {
  memset(out, 0, sizeof(*out));
  SgTrashId parsed;
  if (!sg_parse_trash_id(id, &parsed)) {
    sg_error_set(err, EINVAL, "回收文件无效");
    return false;
  }
  char *target = sg_path_join3(diary_root, SG_TRASH_DIRECTORY_NAME, parsed.id);
  struct stat st;
  if (lstat(target, &st) != 0) {
    int e = errno;
    free(target);
    if (e == ENOENT) {
      sg_error_set(err, ENOENT, "回收文件不存在");
      if (err) err->http_status = 404;
    } else {
      sg_error_set_errno(err, e, "读取回收文件失败");
    }
    return false;
  }
  if (!S_ISREG(st.st_mode)) {
    free(target);
    sg_error_set(err, EINVAL, "回收文件无效");
    return false;
  }
  if (unlink(target) != 0) {
    int e = errno;
    free(target);
    if (e == ENOENT) {
      sg_error_set(err, ENOENT, "回收文件不存在");
      if (err) err->http_status = 404;
    } else {
      sg_error_set_errno(err, e, "删除回收文件失败");
    }
    return false;
  }
  free(target);
  out->id = sg_strdup(parsed.id);
  snprintf(out->date, sizeof(out->date), "%s", parsed.date);
  out->deleted = true;
  return true;
}

bool sg_empty_trash_entries(const char *diary_root, SgTrashEmptyResult *out, SgError *err) {
  memset(out, 0, sizeof(*out));
  sg_string_list_init(&out->ids);

  char *trash_dir = sg_path_join(diary_root, SG_TRASH_DIRECTORY_NAME);
  DIR *dir = opendir(trash_dir);
  if (!dir) {
    int e = errno;
    free(trash_dir);
    if (e == ENOENT) return true;
    sg_error_set_errno(err, e, "无法读取回收站");
    return false;
  }

  SgStringList candidates;
  sg_string_list_init(&candidates);
  struct dirent *ent;
  while ((ent = readdir(dir)) != NULL) {
    SgTrashId parsed;
    if (!sg_parse_trash_id(ent->d_name, &parsed)) continue;
    char *full = sg_path_join(trash_dir, parsed.id);
    if (sg_is_regular_file(full)) sg_string_list_push(&candidates, parsed.id);
    free(full);
  }
  closedir(dir);
  free(trash_dir);

  for (size_t i = 0; i < candidates.count; i++) {
    SgTrashDeleteResult dres;
    SgError derr;
    sg_error_clear(&derr);
    if (sg_delete_trash_entry(diary_root, candidates.items[i], &dres, &derr)) {
      sg_string_list_push(&out->ids, candidates.items[i]);
      out->deleted_count++;
      sg_trash_delete_result_free(&dres);
    } else if (!derr.is_enoent) {
      if (err) *err = derr;
      sg_string_list_free(&candidates);
      sg_trash_empty_result_free(out);
      return false;
    }
  }
  sg_string_list_free(&candidates);
  return true;
}

bool sg_restore_trash_entry(const char *diary_root, const char *id,
                            SgTrashRestoreResult *out, SgError *err) {
  memset(out, 0, sizeof(*out));
  SgTrashId parsed;
  if (!sg_parse_trash_id(id, &parsed)) {
    sg_error_set(err, EINVAL, "回收文件无效");
    return false;
  }
  char *source = sg_path_join3(diary_root, SG_TRASH_DIRECTORY_NAME, parsed.id);
  char *target = sg_diary_entry_path(diary_root, parsed.date, err);
  if (!target) {
    free(source);
    return false;
  }
  if (!require_regular_file(source, "回收文件无效", err)) {
    free(source);
    free(target);
    return false;
  }
  char *year_dir = sg_path_dirname(target);
  bool mk_ok = sg_mkdir_p(year_dir, err);
  free(year_dir);
  if (!mk_ok) {
    free(source);
    free(target);
    return false;
  }

  SgError mv_err;
  sg_error_clear(&mv_err);
  if (!move_file_without_overwrite(source, target, &mv_err)) {
    free(source);
    free(target);
    if (mv_err.code == EEXIST || mv_err.code == EISDIR || mv_err.code == ENOTEMPTY) {
      sg_error_set(err, EEXIST, "该日期已有日记，无法恢复");
      if (err) {
        err->http_status = 409;
        err->is_conflict = true;
      }
    } else if (err) {
      *err = mv_err;
    }
    return false;
  }

  free(source);
  free(target);
  out->id = sg_strdup(parsed.id);
  snprintf(out->date, sizeof(out->date), "%s", parsed.date);
  out->restored = true;
  return true;
}

void sg_trash_entries_free(SgTrashEntry *entries, size_t count) {
  if (!entries) return;
  for (size_t i = 0; i < count; i++) {
    free(entries[i].id);
    free(entries[i].deleted_at);
  }
  free(entries);
}

void sg_trash_move_result_free(SgTrashMoveResult *res) {
  if (!res) return;
  free(res->id);
  res->id = NULL;
}

void sg_trash_restore_result_free(SgTrashRestoreResult *res) {
  if (!res) return;
  free(res->id);
  res->id = NULL;
}

void sg_trash_delete_result_free(SgTrashDeleteResult *res) {
  if (!res) return;
  free(res->id);
  res->id = NULL;
}

void sg_trash_empty_result_free(SgTrashEmptyResult *res) {
  if (!res) return;
  sg_string_list_free(&res->ids);
  res->deleted_count = 0;
}
