#include "shiguang/core/media_import.h"
#include "shiguang/core/diary_files.h"
#include "shiguang/core/util.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <unicode/utf8.h>

bool sg_is_supported_image_extension(const char *ext) {
  if (!ext) return false;
  if (ext[0] == '.') ext++;
  return strcasecmp(ext, "png") == 0
    || strcasecmp(ext, "jpg") == 0
    || strcasecmp(ext, "jpeg") == 0
    || strcasecmp(ext, "gif") == 0
    || strcasecmp(ext, "webp") == 0
    || strcasecmp(ext, "avif") == 0;
}

static bool is_windows_reserved_filename(const char *stem) {
  if (!stem) return false;
  if (strcasecmp(stem, "con") == 0
      || strcasecmp(stem, "prn") == 0
      || strcasecmp(stem, "aux") == 0
      || strcasecmp(stem, "nul") == 0) return true;
  if (strlen(stem) == 4 && stem[3] >= '1' && stem[3] <= '9') {
    if (strncasecmp(stem, "com", 3) == 0 || strncasecmp(stem, "lpt", 3) == 0) return true;
  }
  return false;
}

static bool is_forbidden_media_char(unsigned char c) {
  if (c < 0x20) return true;
  return strchr("<>:\"/\\|?*#%", (char)c) != NULL;
}

char *sg_safe_media_filename(const char *file_path) {
  const char *original = sg_path_basename(file_path ? file_path : "");
  const char *raw_ext = sg_path_extname(original);
  size_t raw_stem_len = raw_ext[0] ? (size_t)(raw_ext - original) : strlen(original);

  char *lower_ext = sg_strdup(raw_ext);
  for (size_t i = 0; lower_ext[i]; i++) {
    lower_ext[i] = (char)tolower((unsigned char)lower_ext[i]);
  }

  char *raw_stem = sg_strndup(original, raw_stem_len);
  char *nfc = sg_utf8_normalize_nfc(raw_stem);
  free(raw_stem);

  SgBuffer buf;
  sg_buffer_init(&buf);
  bool in_ws = false;
  for (size_t i = 0; nfc[i]; i++) {
    unsigned char c = (unsigned char)nfc[i];
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f') {
      if (!in_ws) {
        sg_buffer_append_char(&buf, ' ');
        in_ws = true;
      }
    } else if (is_forbidden_media_char(c)) {
      sg_buffer_append_char(&buf, '-');
      in_ws = false;
    } else {
      sg_buffer_append_char(&buf, (char)c);
      in_ws = false;
    }
  }
  free(nfc);
  if (!buf.data) sg_buffer_append(&buf, "", 0);

  char *cleaned = (char *)buf.data;
  size_t start = 0;
  size_t end = strlen(cleaned);
  while (start < end && (cleaned[start] == '.' || cleaned[start] == ' ')) start++;
  while (end > start && (cleaned[end - 1] == '.' || cleaned[end - 1] == ' ')) end--;
  char *trimmed = sg_strndup(cleaned + start, end - start);
  sg_buffer_free(&buf);

  char *trunc = sg_utf8_truncate_codepoints(trimmed, 100);
  free(trimmed);

  /* Strip trailing dots/spaces again in case truncation ended on one */
  size_t tlen = strlen(trunc);
  while (tlen > 0 && (trunc[tlen - 1] == '.' || trunc[tlen - 1] == ' ')) trunc[--tlen] = '\0';

  const char *stem_base = trunc[0] ? trunc : "image";
  char *final_stem = is_windows_reserved_filename(stem_base)
    ? sg_sprintf("_%s", stem_base)
    : sg_strdup(stem_base);
  free(trunc);

  char *result = sg_sprintf("%s%s", final_stem, lower_ext);
  free(final_stem);
  free(lower_ext);
  return result;
}

static bool copy_fd_to_new_file(const char *src_path, const char *dst_path, SgError *err) {
  int src_fd = open(src_path, O_RDONLY);
  if (src_fd < 0) {
    sg_error_set_errno(err, errno, "无法读取源图片");
    return false;
  }
  int dst_fd = open(dst_path, O_WRONLY | O_CREAT | O_EXCL, 0644);
  if (dst_fd < 0) {
    int e = errno;
    close(src_fd);
    sg_error_set_errno(err, e, "无法写入目标图片");
    return false;
  }

  uint8_t buf[16384];
  bool ok = true;
  for (;;) {
    ssize_t n = read(src_fd, buf, sizeof(buf));
    if (n < 0) {
      if (errno == EINTR) continue;
      sg_error_set_errno(err, errno, "读取图片失败");
      ok = false;
      break;
    }
    if (n == 0) break;
    ssize_t off = 0;
    while (off < n) {
      ssize_t w = write(dst_fd, buf + off, (size_t)(n - off));
      if (w < 0) {
        if (errno == EINTR) continue;
        sg_error_set_errno(err, errno, "写入图片失败");
        ok = false;
        break;
      }
      off += w;
    }
    if (!ok) break;
  }

  close(src_fd);
  if (ok && close(dst_fd) != 0) {
    sg_error_set_errno(err, errno, "完成图片写入失败");
    ok = false;
  } else if (!ok) {
    close(dst_fd);
  }
  if (!ok) unlink(dst_path);
  return ok;
}

bool sg_copy_image_into_diary(const char *diary_root, const char *date, const char *source_path,
                              size_t max_size, SgImportedMedia *out_result, SgError *err) {
  memset(out_result, 0, sizeof(*out_result));
  if (!diary_root || !diary_root[0]) {
    sg_error_set(err, EINVAL, "日记目录无效");
    return false;
  }
  if (!sg_is_valid_diary_date(date)) {
    sg_error_set(err, EINVAL, "日期无效");
    return false;
  }
  if (!source_path || !source_path[0]) {
    sg_error_set(err, EINVAL, "请选择图片文件");
    return false;
  }

  struct stat st;
  if (stat(source_path, &st) != 0) {
    sg_error_set_errno(err, errno, "无法读取图片");
    return false;
  }
  if (!S_ISREG(st.st_mode)) {
    sg_error_set(err, EINVAL, "请选择图片文件");
    return false;
  }
  if ((size_t)st.st_size > max_size) {
    sg_error_set(err, EFBIG, "图片不能超过 12 MB");
    return false;
  }

  const char *src_ext = sg_path_extname(source_path);
  if (!sg_is_supported_image_extension(src_ext)) {
    sg_error_set(err, EINVAL, "不支持此图片格式");
    return false;
  }

  char *directory = sg_path_join3(diary_root, "0.media", date);
  if (!sg_mkdir_p(directory, err)) {
    free(directory);
    return false;
  }

  char *safe_name = sg_safe_media_filename(source_path);
  const char *safe_ext = sg_path_extname(safe_name);
  size_t stem_len = safe_ext[0] ? (size_t)(safe_ext - safe_name) : strlen(safe_name);
  char *stem = sg_strndup(safe_name, stem_len);

  for (int suffix = 0; suffix < 10000; suffix++) {
    char *filename = suffix ? sg_sprintf("%s-%d%s", stem, suffix + 1, safe_ext) : sg_strdup(safe_name);
    char *target = sg_path_join(directory, filename);
    SgError copy_err;
    sg_error_clear(&copy_err);
    if (copy_fd_to_new_file(source_path, target, &copy_err)) {
      free(target);
      free(safe_name);
      free(directory);
      out_result->filename = filename;
      out_result->alt = stem;
      out_result->path = sg_sprintf("../0.media/%s/%s", date, filename);
      return true;
    }
    free(target);
    free(filename);
    if (copy_err.code == EEXIST) continue;
    if (err) *err = copy_err;
    free(stem);
    free(safe_name);
    free(directory);
    return false;
  }

  free(stem);
  free(safe_name);
  free(directory);
  sg_error_set(err, EEXIST, "同名图片过多，无法导入");
  return false;
}

void sg_imported_media_free(SgImportedMedia *media) {
  if (!media) return;
  free(media->filename);
  free(media->alt);
  free(media->path);
  memset(media, 0, sizeof(*media));
}
