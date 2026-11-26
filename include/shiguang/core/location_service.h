#ifndef SHIGUANG_CORE_LOCATION_SERVICE_H
#define SHIGUANG_CORE_LOCATION_SERVICE_H

#include "shiguang/core/error.h"
#include "shiguang/core/location_store.h"
#include "shiguang/platform/platform.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SG_MAX_STATIC_MAP_POINTS 10
#define SG_MAX_STATIC_MAP_BYTES (8u * 1024u * 1024u)

typedef struct SgMapPoint {
  double longitude;
  double latitude;
  char coordinate_system[16];
} SgMapPoint;

typedef struct SgStaticMapResult {
  uint8_t *bytes;
  size_t len;
  char content_type[64];
  int width;
  int height;
  size_t point_count;
} SgStaticMapResult;

bool sg_normalize_amap_api_key(const char *value, char *out_key, size_t out_size, SgError *err);
char *sg_normalize_location_query(const char *value);
bool sg_parse_amap_location(const char *value, double *out_lon, double *out_lat);
char *sg_build_amap_marker_url(const SgSavedLocation *location, SgError *err);
char *sg_build_amap_static_map_url(const SgMapPoint *points, size_t count, const char *api_key,
                                   int width, int height, int scale, SgError *err);

bool sg_amap_search(const SgHttpTransport *http, const char *api_key, const char *query,
                    const char *city, bool city_limit, SgCancelToken *cancel_token,
                    SgSavedLocation **out_candidates, size_t *out_count, SgError *err);
bool sg_amap_static_map(const SgHttpTransport *http, const char *api_key,
                        const SgMapPoint *points, size_t count,
                        int width, int height, int scale, SgCancelToken *cancel_token,
                        SgStaticMapResult *out_result, SgError *err);
void sg_static_map_result_free(SgStaticMapResult *res);

#ifdef __cplusplus
}
#endif

#endif
