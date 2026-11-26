#include "shiguang/core/location_service.h"
#include "shiguang/core/util.h"
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <yyjson.h>

#define AMAP_INPUT_TIPS_URL "https://restapi.amap.com/v3/assistant/inputtips"
#define AMAP_STATIC_MAP_URL "https://restapi.amap.com/v3/staticmap"
#define AMAP_MARKER_URL "https://uri.amap.com/marker"
#define MAX_QUERY_LENGTH 80
#define MAX_RESULTS 12
#define STATIC_MAP_LABELS "ABCDEFGHIJ"

bool sg_normalize_amap_api_key(const char *value, char *out_key, size_t out_size, SgError *err) {
  char *cleaned = sg_clean_singleline_string(value ? value : "", 128, false);
  if (!cleaned[0]) {
    free(cleaned);
    sg_error_set(err, EINVAL, "请先在设置中配置高德 Web 服务 Key");
    return false;
  }
  size_t len = strlen(cleaned);
  bool valid = (len >= 8 && len <= 128);
  for (size_t i = 0; valid && i < len; i++) {
    unsigned char c = (unsigned char)cleaned[i];
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
          || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
      valid = false;
    }
  }
  if (!valid) {
    free(cleaned);
    sg_error_set(err, EINVAL, "高德 Web 服务 Key 格式无效");
    return false;
  }
  snprintf(out_key, out_size, "%s", cleaned);
  free(cleaned);
  return true;
}

char *sg_normalize_location_query(const char *value) {
  return sg_clean_singleline_string(value ? value : "", MAX_QUERY_LENGTH, true);
}

bool sg_parse_amap_location(const char *value, double *out_lon, double *out_lat) {
  if (!value || !value[0]) return false;
  const char *comma = strchr(value, ',');
  if (!comma || strchr(comma + 1, ',') != NULL) return false;
  char *left = sg_strndup(value, (size_t)(comma - value));
  char *right = sg_strdup(comma + 1);
  sg_trim_inplace(left);
  sg_trim_inplace(right);
  if (!left[0] || !right[0]) {
    free(left);
    free(right);
    return false;
  }
  char *end1 = NULL, *end2 = NULL;
  double lon = strtod(left, &end1);
  double lat = strtod(right, &end2);
  bool ok = (*end1 == '\0' && *end2 == '\0'
             && isfinite(lon) && isfinite(lat)
             && lon >= -180.0 && lon <= 180.0
             && lat >= -90.0 && lat <= 90.0);
  free(left);
  free(right);
  if (ok) {
    *out_lon = lon;
    *out_lat = lat;
  }
  return ok;
}

static bool is_six_digits(const char *s) {
  if (!s || strlen(s) != 6) return false;
  for (int i = 0; i < 6; i++) {
    if (!isdigit((unsigned char)s[i])) return false;
  }
  return true;
}

static void format_coord(double v, char *buf, size_t size) {
  snprintf(buf, size, "%.6f", v);
  char *dot = strchr(buf, '.');
  if (dot) {
    size_t len = strlen(buf);
    while (len > 0 && buf[len - 1] == '0') buf[--len] = '\0';
    if (len > 0 && buf[len - 1] == '.') buf[--len] = '\0';
  }
}

char *sg_build_amap_marker_url(const SgSavedLocation *location, SgError *err) {
  if (!location || !isfinite(location->longitude)
      || location->longitude < -180.0 || location->longitude > 180.0) {
    sg_error_set(err, EINVAL, "地点经度无效");
    return NULL;
  }
  if (!isfinite(location->latitude) || location->latitude < -90.0 || location->latitude > 90.0) {
    sg_error_set(err, EINVAL, "地点纬度无效");
    return NULL;
  }
  const char *coord_sys = strcmp(location->coordinate_system, "wgs84") == 0 ? "wgs84" : "gaode";
  char *name_clean = sg_clean_singleline_string(location->display_name, 160, false);
  const char *name = name_clean[0] ? name_clean : "日记地点";
  char *enc_name = sg_url_encode_component(name);
  free(name_clean);

  char lon_s[32], lat_s[32];
  format_coord(location->longitude, lon_s, sizeof(lon_s));
  format_coord(location->latitude, lat_s, sizeof(lat_s));
  char *pos_raw = sg_sprintf("%s,%s", lon_s, lat_s);
  char *enc_pos = sg_url_encode_component(pos_raw);
  free(pos_raw);

  char *url = sg_sprintf("%s?position=%s&name=%s&coordinate=%s&src=shiguang-diary",
                         AMAP_MARKER_URL, enc_pos, enc_name, coord_sys);
  free(enc_pos);
  free(enc_name);
  return url;
}

static int bounded_int(int value, int min_v, int max_v) {
  if (value < min_v) return min_v;
  if (value > max_v) return max_v;
  return value;
}

char *sg_build_amap_static_map_url(const SgMapPoint *points, size_t count, const char *api_key,
                                   int width, int height, int scale, SgError *err) {
  if (!points || count == 0) {
    sg_error_set(err, EINVAL, "没有可显示的地图坐标");
    return NULL;
  }
  if (count > SG_MAX_STATIC_MAP_POINTS) {
    sg_error_setf(err, EINVAL, "每张地图最多显示 %d 个地点", SG_MAX_STATIC_MAP_POINTS);
    return NULL;
  }
  char key_buf[132];
  if (!sg_normalize_amap_api_key(api_key, key_buf, sizeof(key_buf), err)) return NULL;

  SgBuffer markers;
  sg_buffer_init(&markers);
  char first_loc[64] = {0};

  for (size_t i = 0; i < count; i++) {
    const SgMapPoint *pt = &points[i];
    if (!isfinite(pt->longitude) || pt->longitude < -180.0 || pt->longitude > 180.0) {
      sg_buffer_free(&markers);
      sg_error_set(err, EINVAL, "地图点经度无效");
      return NULL;
    }
    if (!isfinite(pt->latitude) || pt->latitude < -90.0 || pt->latitude > 90.0) {
      sg_buffer_free(&markers);
      sg_error_set(err, EINVAL, "地图点纬度无效");
      return NULL;
    }
    if (pt->coordinate_system[0] && strcmp(pt->coordinate_system, "gcj02") != 0) {
      sg_buffer_free(&markers);
      sg_error_set(err, EINVAL, "静态地图仅支持 GCJ-02 坐标");
      return NULL;
    }
    char lon_s[32], lat_s[32];
    format_coord(pt->longitude, lon_s, sizeof(lon_s));
    format_coord(pt->latitude, lat_s, sizeof(lat_s));
    if (i == 0) snprintf(first_loc, sizeof(first_loc), "%s,%s", lon_s, lat_s);
    if (i > 0) sg_buffer_append_char(&markers, '|');
    char *seg = sg_sprintf("mid,0x6750A4,%c:%s,%s", STATIC_MAP_LABELS[i], lon_s, lat_s);
    sg_buffer_append_str(&markers, seg);
    free(seg);
  }

  int w = bounded_int(width > 0 ? width : 1024, 320, 1024);
  int h = bounded_int(height > 0 ? height : 680, 240, 1024);
  int sc = bounded_int(scale > 0 ? scale : 1, 1, 2);

  char *enc_markers = sg_url_encode_component((const char *)markers.data);
  sg_buffer_free(&markers);
  char *enc_key = sg_url_encode_component(key_buf);
  char *enc_first = count == 1 ? sg_url_encode_component(first_loc) : NULL;

  char *url = count == 1
    ? sg_sprintf("%s?size=%d*%d&scale=%d&traffic=0&markers=%s&location=%s&zoom=14&key=%s",
                 AMAP_STATIC_MAP_URL, w, h, sc, enc_markers, enc_first, enc_key)
    : sg_sprintf("%s?size=%d*%d&scale=%d&traffic=0&markers=%s&key=%s",
                 AMAP_STATIC_MAP_URL, w, h, sc, enc_markers, enc_key);

  free(enc_first);
  free(enc_key);
  free(enc_markers);
  return url;
}

static bool json_str_clean(yyjson_val *obj, const char *key, char *dst, size_t dst_size, size_t max_cp) {
  yyjson_val *v = yyjson_obj_get(obj, key);
  if (!yyjson_is_str(v)) {
    dst[0] = '\0';
    return false;
  }
  char *clean = sg_clean_singleline_string(yyjson_get_str(v), max_cp, false);
  snprintf(dst, dst_size, "%s", clean);
  free(clean);
  return dst[0] != '\0';
}

bool sg_amap_search(const SgHttpTransport *http, const char *api_key, const char *query,
                    const char *city, bool city_limit, SgCancelToken *cancel_token,
                    SgSavedLocation **out_candidates, size_t *out_count, SgError *err) {
  *out_candidates = NULL;
  *out_count = 0;
  char *norm_query = sg_normalize_location_query(query);
  if (sg_utf8_codepoint_count(norm_query) < 2) {
    free(norm_query);
    return true;
  }
  char key_buf[132];
  if (!sg_normalize_amap_api_key(api_key, key_buf, sizeof(key_buf), err)) {
    free(norm_query);
    return false;
  }
  if (!http || !http->get) {
    free(norm_query);
    sg_error_set(err, ENOSYS, "网络服务不可用");
    return false;
  }

  char *enc_key = sg_url_encode_component(key_buf);
  char *enc_kw = sg_url_encode_component(norm_query);
  free(norm_query);

  char *url = NULL;
  if (is_six_digits(city)) {
    url = sg_sprintf("%s?key=%s&keywords=%s&datatype=poi&output=json&city=%s&citylimit=%s",
                     AMAP_INPUT_TIPS_URL, enc_key, enc_kw, city, city_limit ? "true" : "false");
  } else {
    url = sg_sprintf("%s?key=%s&keywords=%s&datatype=poi&output=json",
                     AMAP_INPUT_TIPS_URL, enc_key, enc_kw);
  }
  free(enc_key);
  free(enc_kw);

  SgHttpResponse resp = {0};
  SgError herr;
  sg_error_clear(&herr);
  if (!http->get(http->user_data, url, "application/json", 8000, 2 * 1024 * 1024,
                 cancel_token, &resp, &herr)) {
    free(url);
    if (herr.is_cancelled) {
      sg_error_set(err, ECANCELED, "地点搜索已取消或超时");
      if (err) err->is_cancelled = true;
    } else {
      sg_error_setf(err, EIO, "无法连接高德地点服务：%s", herr.message);
    }
    return false;
  }
  free(url);

  if (resp.status_code < 200 || resp.status_code >= 300) {
    int st = resp.status_code;
    sg_http_response_free(&resp);
    sg_error_setf(err, EIO, "高德地点服务请求失败 (%d)", st);
    return false;
  }

  yyjson_doc *doc = yyjson_read((const char *)resp.body.data, resp.body.len, 0);
  sg_http_response_free(&resp);
  if (!doc) {
    sg_error_set(err, EINVAL, "高德地点服务返回了无效数据");
    return false;
  }

  yyjson_val *root = yyjson_doc_get_root(doc);
  yyjson_val *status_val = yyjson_obj_get(root, "status");
  const char *status_str = yyjson_is_str(status_val) ? yyjson_get_str(status_val) : "";
  if (strcmp(status_str, "1") != 0) {
    char detail[256] = {0};
    json_str_clean(root, "info", detail, sizeof(detail), 120);
    yyjson_doc_free(doc);
    if (detail[0] && strcmp(detail, "OK") != 0) {
      sg_error_setf(err, EIO, "高德地点搜索失败：%s", detail);
    } else {
      sg_error_set(err, EIO, "高德地点搜索失败");
    }
    return false;
  }

  yyjson_val *tips = yyjson_obj_get(root, "tips");
  SgSavedLocation *list = sg_calloc(MAX_RESULTS, sizeof(SgSavedLocation));
  SgStringList seen;
  sg_string_list_init(&seen);
  size_t count = 0;

  if (yyjson_is_arr(tips)) {
    size_t idx, max;
    yyjson_val *tip;
    yyjson_arr_foreach(tips, idx, max, tip) {
      if (count >= MAX_RESULTS) break;
      if (!yyjson_is_obj(tip)) continue;
      SgSavedLocation cand = {0};
      if (!json_str_clean(tip, "name", cand.display_name, sizeof(cand.display_name), 160)) continue;
      yyjson_val *loc_val = yyjson_obj_get(tip, "location");
      if (!yyjson_is_str(loc_val)) continue;
      if (!sg_parse_amap_location(yyjson_get_str(loc_val), &cand.longitude, &cand.latitude)) continue;

      snprintf(cand.provider, sizeof(cand.provider), "%s", "amap");
      snprintf(cand.coordinate_system, sizeof(cand.coordinate_system), "%s", "gcj02");
      json_str_clean(tip, "id", cand.poi_id, sizeof(cand.poi_id), 128);
      json_str_clean(tip, "address", cand.address, sizeof(cand.address), 400);
      json_str_clean(tip, "district", cand.district, sizeof(cand.district), 200);
      char adcode[32];
      json_str_clean(tip, "adcode", adcode, sizeof(adcode), 12);
      if (is_six_digits(adcode)) snprintf(cand.adcode, sizeof(cand.adcode), "%.15s", adcode);

      char *identity = cand.poi_id[0]
        ? sg_sprintf("id:%s", cand.poi_id)
        : sg_sprintf("pos:%s|%.6f|%.6f", cand.display_name, cand.longitude, cand.latitude);
      if (sg_string_list_contains(&seen, identity)) {
        free(identity);
        continue;
      }
      sg_string_list_push_take(&seen, identity);
      list[count++] = cand;
    }
  }
  sg_string_list_free(&seen);
  yyjson_doc_free(doc);

  if (count == 0) {
    free(list);
    list = NULL;
  }
  *out_candidates = list;
  *out_count = count;
  return true;
}

static void extract_amap_error_detail(const uint8_t *bytes, size_t len, char *out, size_t out_size) {
  out[0] = '\0';
  if (!bytes || len == 0) return;
  yyjson_doc *doc = yyjson_read((const char *)bytes, len, 0);
  if (!doc) return;
  yyjson_val *root = yyjson_doc_get_root(doc);
  if (yyjson_is_obj(root)) {
    if (!json_str_clean(root, "info", out, out_size, 120)) {
      json_str_clean(root, "infocode", out, out_size, 120);
    }
  }
  yyjson_doc_free(doc);
}

bool sg_amap_static_map(const SgHttpTransport *http, const char *api_key,
                        const SgMapPoint *points, size_t count,
                        int width, int height, int scale, SgCancelToken *cancel_token,
                        SgStaticMapResult *out_result, SgError *err) {
  memset(out_result, 0, sizeof(*out_result));
  char *url = sg_build_amap_static_map_url(points, count, api_key, width, height, scale, err);
  if (!url) return false;
  if (!http || !http->get) {
    free(url);
    sg_error_set(err, ENOSYS, "网络服务不可用");
    return false;
  }

  SgHttpResponse resp = {0};
  SgError herr;
  sg_error_clear(&herr);
  if (!http->get(http->user_data, url, "image/png,image/jpeg", 8000, SG_MAX_STATIC_MAP_BYTES,
                 cancel_token, &resp, &herr)) {
    free(url);
    if (herr.is_cancelled) {
      sg_error_set(err, ECANCELED, "地图生成已取消或超时");
      if (err) err->is_cancelled = true;
    } else if (herr.code == EFBIG) {
      sg_error_set(err, EFBIG, "高德静态地图响应过大");
    } else {
      sg_error_setf(err, EIO, "无法连接高德静态地图服务：%s", herr.message);
    }
    return false;
  }
  free(url);

  if (resp.declared_length > (int64_t)SG_MAX_STATIC_MAP_BYTES || resp.body.len > SG_MAX_STATIC_MAP_BYTES) {
    sg_http_response_free(&resp);
    sg_error_set(err, EFBIG, "高德静态地图响应过大");
    return false;
  }

  char ct[64] = {0};
  if (resp.content_type) {
    size_t slen = strcspn(resp.content_type, ";");
    char *tmp = sg_strndup(resp.content_type, slen);
    sg_trim_inplace(tmp);
    for (size_t i = 0; tmp[i]; i++) tmp[i] = (char)tolower((unsigned char)tmp[i]);
    snprintf(ct, sizeof(ct), "%s", tmp);
    free(tmp);
  }

  if (resp.status_code < 200 || resp.status_code >= 300 || !sg_str_starts_with(ct, "image/")) {
    char detail[256];
    extract_amap_error_detail(resp.body.data, resp.body.len, detail, sizeof(detail));
    int status = resp.status_code;
    sg_http_response_free(&resp);
    if (detail[0] && strcmp(detail, "OK") != 0) {
      sg_error_setf(err, EIO, "高德静态地图生成失败：%s", detail);
    } else {
      sg_error_setf(err, EIO, "高德静态地图请求失败 (%d)", status);
    }
    return false;
  }

  if (resp.body.len == 0) {
    sg_http_response_free(&resp);
    sg_error_set(err, EIO, "高德静态地图响应无效");
    return false;
  }

  out_result->bytes = resp.body.data;
  out_result->len = resp.body.len;
  resp.body.data = NULL;
  resp.body.len = 0;
  snprintf(out_result->content_type, sizeof(out_result->content_type), "%s", ct);
  out_result->width = bounded_int(width > 0 ? width : 1024, 320, 1024);
  out_result->height = bounded_int(height > 0 ? height : 680, 240, 1024);
  out_result->point_count = count;
  sg_http_response_free(&resp);
  return true;
}

void sg_static_map_result_free(SgStaticMapResult *res) {
  if (!res) return;
  free(res->bytes);
  memset(res, 0, sizeof(*res));
}
