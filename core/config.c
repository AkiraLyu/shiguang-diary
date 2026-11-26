#include "shiguang/core/config.h"
#include "shiguang/core/diary_files.h"
#include "shiguang/core/location_service.h"
#include "shiguang/core/util.h"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <yyjson.h>

SgWindowState sg_default_window_state(void) {
  return (SgWindowState){
    .width = SG_DEFAULT_WINDOW_WIDTH,
    .height = SG_DEFAULT_WINDOW_HEIGHT,
    .maximized = false
  };
}

static int normalize_dimension(double value, int fallback, int minimum, bool valid) {
  if (!valid || !isfinite(value)) return fallback;
  int rounded = (int)llround(value);
  if (rounded < minimum) return minimum;
  if (rounded > SG_MAX_WINDOW_DIMENSION) return SG_MAX_WINDOW_DIMENSION;
  return rounded;
}

SgWindowState sg_normalize_window_state(double width, double height, bool maximized,
                                        bool width_valid, bool height_valid) {
  SgWindowState def = sg_default_window_state();
  return (SgWindowState){
    .width = normalize_dimension(width, def.width, SG_MIN_WINDOW_WIDTH, width_valid),
    .height = normalize_dimension(height, def.height, SG_MIN_WINDOW_HEIGHT, height_valid),
    .maximized = maximized
  };
}

bool sg_same_window_state(const SgWindowState *left, const SgWindowState *right) {
  if (!left || !right) return false;
  return left->width == right->width
    && left->height == right->height
    && left->maximized == right->maximized;
}

bool sg_is_valid_password_store(const char *value) {
  if (!value) return false;
  return strcmp(value, "auto") == 0
    || strcmp(value, "kwallet") == 0
    || strcmp(value, "kwallet5") == 0
    || strcmp(value, "kwallet6") == 0
    || strcmp(value, "gnome-libsecret") == 0;
}

int sg_normalize_zoom(int zoom) {
  int rounded = (int)llround((double)zoom / 5.0) * 5;
  if (rounded < 80) return 80;
  if (rounded > 150) return 150;
  return rounded;
}

int sg_normalize_background_transparency(int transparency) {
  int rounded = (int)llround((double)transparency / (double)SG_BACKGROUND_TRANSPARENCY_STEP)
    * SG_BACKGROUND_TRANSPARENCY_STEP;
  if (rounded < 0) return 0;
  if (rounded > SG_BACKGROUND_TRANSPARENCY_MAX) return SG_BACKGROUND_TRANSPARENCY_MAX;
  return rounded;
}

void sg_app_config_init_defaults(SgAppConfig *cfg) {
  memset(cfg, 0, sizeof(*cfg));
  cfg->zoom = 110;
  cfg->background_transparency = 0;
  cfg->show_navigator = false;
  cfg->dark_mode = false;
  snprintf(cfg->password_store, sizeof(cfg->password_store), "%s", "auto");
  cfg->window_state = sg_default_window_state();
}

void sg_app_config_free(SgAppConfig *cfg) {
  if (!cfg) return;
  free(cfg->diary_root);
  free(cfg->amap_key_encrypted);
  free(cfg->amap_key_legacy);
  memset(cfg, 0, sizeof(*cfg));
}

void sg_public_config_free(SgPublicConfig *cfg) {
  if (!cfg) return;
  free(cfg->directory_path);
  memset(cfg, 0, sizeof(*cfg));
}

static bool is_valid_b64url_blob(const char *s) {
  if (!s) return false;
  size_t len = strlen(s);
  if (len > 16384) return false;
  for (size_t i = 0; i < len; i++) {
    unsigned char c = (unsigned char)s[i];
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
          || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
      return false;
    }
  }
  return true;
}

bool sg_config_load(const char *config_path, SgAppConfig *out_cfg, SgError *err) {
  sg_app_config_init_defaults(out_cfg);
  if (!config_path || !config_path[0]) return true;

  SgBuffer raw;
  SgError rerr;
  sg_error_clear(&rerr);
  if (!sg_read_entire_file(config_path, 1024 * 1024, &raw, &rerr)) {
    if (rerr.is_enoent) return true;
    if (err) *err = rerr;
    return false;
  }

  yyjson_doc *doc = yyjson_read((const char *)raw.data, raw.len, 0);
  sg_buffer_free(&raw);
  if (!doc) return true;

  yyjson_val *root = yyjson_doc_get_root(doc);
  if (!yyjson_is_obj(root)) {
    yyjson_doc_free(doc);
    return true;
  }

  yyjson_val *v = yyjson_obj_get(root, "diaryRoot");
  if (yyjson_is_str(v) && yyjson_get_str(v)[0]) {
    out_cfg->diary_root = sg_strdup(yyjson_get_str(v));
  }
  v = yyjson_obj_get(root, "zoom");
  if (yyjson_is_num(v)) {
    double z = yyjson_get_num(v);
    if (isfinite(z)) out_cfg->zoom = sg_normalize_zoom((int)llround(z));
  }
  v = yyjson_obj_get(root, "backgroundTransparency");
  if (yyjson_is_num(v)) {
    double t = yyjson_get_num(v);
    if (isfinite(t)) out_cfg->background_transparency = sg_normalize_background_transparency((int)llround(t));
  }
  v = yyjson_obj_get(root, "showNavigator");
  if (yyjson_is_bool(v)) out_cfg->show_navigator = yyjson_get_bool(v);
  v = yyjson_obj_get(root, "darkMode");
  if (yyjson_is_bool(v)) out_cfg->dark_mode = yyjson_get_bool(v);
  v = yyjson_obj_get(root, "passwordStore");
  if (yyjson_is_str(v) && sg_is_valid_password_store(yyjson_get_str(v))) {
    snprintf(out_cfg->password_store, sizeof(out_cfg->password_store), "%s", yyjson_get_str(v));
  }
  v = yyjson_obj_get(root, "amapKeyEncrypted");
  if (yyjson_is_str(v) && is_valid_b64url_blob(yyjson_get_str(v))) {
    out_cfg->amap_key_encrypted = sg_strdup(yyjson_get_str(v));
  }
  if (!out_cfg->amap_key_encrypted || !out_cfg->amap_key_encrypted[0]) {
    v = yyjson_obj_get(root, "amapKey");
    if (yyjson_is_str(v)) {
      char norm[132];
      SgError kerr;
      sg_error_clear(&kerr);
      if (sg_normalize_amap_api_key(yyjson_get_str(v), norm, sizeof(norm), &kerr)) {
        out_cfg->amap_key_legacy = sg_strdup(norm);
      }
    }
  }
  yyjson_val *ws = yyjson_obj_get(root, "windowState");
  if (yyjson_is_obj(ws)) {
    yyjson_val *wv = yyjson_obj_get(ws, "width");
    yyjson_val *hv = yyjson_obj_get(ws, "height");
    yyjson_val *mv = yyjson_obj_get(ws, "maximized");
    out_cfg->window_state = sg_normalize_window_state(
      yyjson_is_num(wv) ? yyjson_get_num(wv) : 0.0,
      yyjson_is_num(hv) ? yyjson_get_num(hv) : 0.0,
      yyjson_is_bool(mv) && yyjson_get_bool(mv),
      yyjson_is_num(wv),
      yyjson_is_num(hv)
    );
  }

  yyjson_doc_free(doc);
  return true;
}

bool sg_config_save(const char *config_path, const SgAppConfig *cfg, SgError *err) {
  if (!config_path || !config_path[0]) {
    sg_error_set(err, EINVAL, "配置路径无效");
    return false;
  }
  yyjson_mut_doc *doc = yyjson_mut_doc_new(NULL);
  yyjson_mut_val *root = yyjson_mut_obj(doc);
  yyjson_mut_doc_set_root(doc, root);

  if (cfg->diary_root && cfg->diary_root[0]) {
    yyjson_mut_obj_add_str(doc, root, "diaryRoot", cfg->diary_root);
  } else {
    yyjson_mut_obj_add_null(doc, root, "diaryRoot");
  }
  yyjson_mut_obj_add_int(doc, root, "zoom", cfg->zoom);
  yyjson_mut_obj_add_int(doc, root, "backgroundTransparency", cfg->background_transparency);
  yyjson_mut_obj_add_bool(doc, root, "showNavigator", cfg->show_navigator);
  yyjson_mut_obj_add_bool(doc, root, "darkMode", cfg->dark_mode);
  yyjson_mut_obj_add_str(doc, root, "passwordStore", cfg->password_store);
  yyjson_mut_obj_add_str(doc, root, "amapKeyEncrypted",
                         cfg->amap_key_encrypted ? cfg->amap_key_encrypted : "");
  yyjson_mut_obj_add_str(doc, root, "amapKey",
                         cfg->amap_key_legacy ? cfg->amap_key_legacy : "");

  yyjson_mut_val *ws = yyjson_mut_obj(doc);
  yyjson_mut_obj_add_int(doc, ws, "width", cfg->window_state.width);
  yyjson_mut_obj_add_int(doc, ws, "height", cfg->window_state.height);
  yyjson_mut_obj_add_bool(doc, ws, "maximized", cfg->window_state.maximized);
  yyjson_mut_obj_add_val(doc, root, "windowState", ws);

  size_t json_len = 0;
  char *json = yyjson_mut_write(doc, YYJSON_WRITE_PRETTY_TWO_SPACES, &json_len);
  yyjson_mut_doc_free(doc);
  if (!json) {
    sg_error_set(err, ENOMEM, "序列化配置失败");
    return false;
  }
  char *with_nl = sg_sprintf("%s\n", json);
  free(json);
  bool ok = sg_write_file_atomically(config_path, with_nl, strlen(with_nl), err);
  free(with_nl);
  return ok;
}

static const char *environment_amap_key(char *out_buf, size_t out_size) {
  const char *env = getenv("SHIGUANG_AMAP_KEY");
  if (!env) {
    out_buf[0] = '\0';
    return "";
  }
  snprintf(out_buf, out_size, "%s", env);
  sg_trim_inplace(out_buf);
  return out_buf;
}

static SgKeyringStatus query_keyring_status(const SgKeyring *keyring, const char *store) {
  SgKeyringStatus st = {0};
  snprintf(st.backend, sizeof(st.backend), "%s", "unknown");
  if (!keyring || !keyring->get_status) return st;
  st = keyring->get_status(keyring->user_data, store);
  if (!st.available || strcmp(st.backend, "basic_text") == 0 || strcmp(st.backend, "unknown") == 0) {
    st.available = false;
  }
  return st;
}

static bool require_keyring(const SgKeyring *keyring, const char *store, SgError *err) {
  SgKeyringStatus st = query_keyring_status(keyring, store);
  if (!st.available) {
    if (st.supported) {
      sg_error_setf(err, EACCES, "系统密钥服务不可用（当前后端：%s），请检查密钥环设置并重启应用",
                    st.backend);
    } else {
      sg_error_set(err, EACCES, "系统密钥服务不可用，请检查密钥环设置并重启应用");
    }
    return false;
  }
  return true;
}

bool sg_config_encrypt_amap_key(const SgKeyring *keyring, const char *password_store,
                                const char *plaintext_key, char **out_encrypted, SgError *err) {
  *out_encrypted = NULL;
  if (!require_keyring(keyring, password_store, err)) return false;
  char norm[132];
  if (!sg_normalize_amap_api_key(plaintext_key, norm, sizeof(norm), err)) return false;
  uint8_t wrapping_key[32];
  if (!keyring->get_wrapping_key || !keyring->get_wrapping_key(keyring->user_data, password_store,
                                                               true, wrapping_key, err)) {
    return false;
  }
  uint8_t *blob = NULL;
  size_t blob_len = 0;
  bool enc_ok = sg_aes256_gcm_encrypt(wrapping_key, (const uint8_t *)norm, strlen(norm),
                                      &blob, &blob_len);
  memset(wrapping_key, 0, sizeof(wrapping_key));
  memset(norm, 0, sizeof(norm));
  if (!enc_ok) {
    sg_error_set(err, EIO, "加密高德 Key 失败");
    return false;
  }
  *out_encrypted = sg_base64url_encode(blob, blob_len);
  free(blob);
  return true;
}

bool sg_config_decrypt_amap_key(const SgKeyring *keyring, const char *password_store,
                                const char *encrypted_blob, char **out_plaintext, SgError *err) {
  *out_plaintext = NULL;
  if (!encrypted_blob || !encrypted_blob[0]) {
    *out_plaintext = sg_strdup("");
    return true;
  }
  if (!require_keyring(keyring, password_store, err)) return false;
  uint8_t wrapping_key[32];
  if (!keyring->get_wrapping_key || !keyring->get_wrapping_key(keyring->user_data, password_store,
                                                               false, wrapping_key, err)) {
    if (err && !err->message[0]) {
      sg_error_set(err, EACCES, "无法通过当前密钥环解密高德 Key，请清除后重新配置");
    }
    return false;
  }
  uint8_t *blob = NULL;
  size_t blob_len = 0;
  if (!sg_base64url_decode(encrypted_blob, &blob, &blob_len)) {
    memset(wrapping_key, 0, sizeof(wrapping_key));
    sg_error_set(err, EINVAL, "无法通过当前密钥环解密高德 Key，请清除后重新配置");
    return false;
  }
  uint8_t *plain = NULL;
  size_t plain_len = 0;
  bool ok = sg_aes256_gcm_decrypt(wrapping_key, blob, blob_len, &plain, &plain_len);
  memset(wrapping_key, 0, sizeof(wrapping_key));
  free(blob);
  if (!ok) {
    sg_error_set(err, EACCES, "无法通过当前密钥环解密高德 Key，请清除后重新配置");
    return false;
  }
  *out_plaintext = (char *)plain;
  return true;
}

bool sg_config_current_amap_key(const SgAppConfig *cfg, const SgKeyring *keyring,
                                char **out_key, SgError *err) {
  *out_key = NULL;
  char env_buf[256];
  environment_amap_key(env_buf, sizeof(env_buf));
  if (env_buf[0]) {
    *out_key = sg_strdup(env_buf);
    return true;
  }
  if (cfg && cfg->amap_key_encrypted && cfg->amap_key_encrypted[0]) {
    return sg_config_decrypt_amap_key(keyring, cfg->password_store,
                                      cfg->amap_key_encrypted, out_key, err);
  }
  *out_key = sg_strdup("");
  return true;
}

bool sg_config_migrate_legacy_key(SgAppConfig *cfg, const SgKeyring *keyring,
                                  const char *config_path, bool *out_migrated) {
  if (out_migrated) *out_migrated = false;
  if (!cfg || !cfg->amap_key_legacy || !cfg->amap_key_legacy[0]) return true;
  SgError err;
  sg_error_clear(&err);
  char *enc = NULL;
  if (!sg_config_encrypt_amap_key(keyring, cfg->password_store, cfg->amap_key_legacy, &enc, &err)) {
    return false;
  }
  free(cfg->amap_key_encrypted);
  cfg->amap_key_encrypted = enc;
  free(cfg->amap_key_legacy);
  cfg->amap_key_legacy = NULL;
  if (config_path && config_path[0]) {
    if (!sg_config_save(config_path, cfg, &err)) return false;
  }
  if (out_migrated) *out_migrated = true;
  return true;
}

SgPublicConfig sg_config_to_public(const SgAppConfig *cfg, const SgKeyring *keyring,
                                   const char *startup_password_store) {
  SgPublicConfig pub = {0};
  char env_buf[256];
  environment_amap_key(env_buf, sizeof(env_buf));
  SgKeyringStatus st = query_keyring_status(keyring, cfg->password_store);

  pub.directory_path = cfg->diary_root ? sg_strdup(cfg->diary_root) : NULL;
  pub.zoom = cfg->zoom;
  pub.background_transparency = cfg->background_transparency;
  pub.show_navigator = cfg->show_navigator;
  pub.dark_mode = cfg->dark_mode;
  snprintf(pub.password_store, sizeof(pub.password_store), "%s", cfg->password_store);
  pub.password_store_supported = st.supported;
  pub.password_store_requires_restart = st.supported && startup_password_store
    && strcmp(cfg->password_store, startup_password_store) != 0;
  snprintf(pub.keyring_backend, sizeof(pub.keyring_backend), "%s", st.backend);
  pub.keyring_available = st.available;

  bool has_enc = cfg->amap_key_encrypted && cfg->amap_key_encrypted[0];
  bool has_leg = cfg->amap_key_legacy && cfg->amap_key_legacy[0];
  pub.amap_key_configured = (env_buf[0] != '\0') || has_enc;
  snprintf(pub.amap_key_source, sizeof(pub.amap_key_source), "%s",
           env_buf[0] ? "environment" : has_enc ? "settings" : has_leg ? "legacy" : "none");
  pub.amap_key_migration_pending = has_leg;
  return pub;
}

bool sg_config_apply_patch(SgAppConfig *cfg, const SgKeyring *keyring,
                           const char *startup_password_store,
                           const SgConfigPatch *patch, SgError *err) {
  if (!cfg || !patch) return true;
  if (patch->has_diary_root) {
    free(cfg->diary_root);
    cfg->diary_root = (patch->diary_root && patch->diary_root[0])
      ? sg_strdup(patch->diary_root) : NULL;
  }
  if (patch->has_zoom) cfg->zoom = sg_normalize_zoom(patch->zoom);
  if (patch->has_background_transparency) {
    cfg->background_transparency = sg_normalize_background_transparency(patch->background_transparency);
  }
  if (patch->has_show_navigator) cfg->show_navigator = patch->show_navigator;
  if (patch->has_dark_mode) cfg->dark_mode = patch->dark_mode;
  if (patch->has_password_store) {
    if (!sg_is_valid_password_store(patch->password_store)) {
      sg_error_set(err, EINVAL, "系统密钥环选项无效");
      return false;
    }
    if (strcmp(patch->password_store, cfg->password_store) != 0
        && cfg->amap_key_encrypted && cfg->amap_key_encrypted[0]) {
      sg_error_set(err, EEXIST, "切换系统密钥环前，请先清除已保存的高德 Key");
      return false;
    }
    snprintf(cfg->password_store, sizeof(cfg->password_store), "%s", patch->password_store);
  }
  if (patch->has_amap_key) {
    char *trimmed = sg_strdup(patch->amap_key ? patch->amap_key : "");
    sg_trim_inplace(trimmed);
    if (!trimmed[0]) {
      free(cfg->amap_key_encrypted);
      cfg->amap_key_encrypted = NULL;
      free(cfg->amap_key_legacy);
      cfg->amap_key_legacy = NULL;
      free(trimmed);
    } else {
      if (startup_password_store && strcmp(cfg->password_store, startup_password_store) != 0) {
        free(trimmed);
        sg_error_set(err, EINVAL, "系统密钥环设置需要重启应用后才能生效");
        return false;
      }
      char *enc = NULL;
      bool ok = sg_config_encrypt_amap_key(keyring, cfg->password_store, trimmed, &enc, err);
      free(trimmed);
      if (!ok) return false;
      free(cfg->amap_key_encrypted);
      cfg->amap_key_encrypted = enc;
      free(cfg->amap_key_legacy);
      cfg->amap_key_legacy = NULL;
    }
  }
  return true;
}
