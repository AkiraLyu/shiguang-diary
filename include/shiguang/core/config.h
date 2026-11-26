#ifndef SHIGUANG_CORE_CONFIG_H
#define SHIGUANG_CORE_CONFIG_H

#include "shiguang/core/error.h"
#include "shiguang/platform/platform.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SG_DEFAULT_WINDOW_WIDTH 1180
#define SG_DEFAULT_WINDOW_HEIGHT 780
#define SG_MIN_WINDOW_WIDTH 720
#define SG_MIN_WINDOW_HEIGHT 560
#define SG_MAX_WINDOW_DIMENSION 16384
#define SG_BACKGROUND_TRANSPARENCY_MAX 100
#define SG_BACKGROUND_TRANSPARENCY_STEP 5

typedef struct SgWindowState {
  int width;
  int height;
  bool maximized;
} SgWindowState;

typedef struct SgAppConfig {
  char *diary_root;
  int zoom;
  int background_transparency;
  bool show_navigator;
  bool dark_mode;
  char password_store[32];
  char *amap_key_encrypted;
  char *amap_key_legacy;
  SgWindowState window_state;
} SgAppConfig;

typedef struct SgPublicConfig {
  char *directory_path;
  int zoom;
  int background_transparency;
  bool show_navigator;
  bool dark_mode;
  char password_store[32];
  bool password_store_requires_restart;
  bool password_store_supported;
  char keyring_backend[64];
  bool keyring_available;
  bool amap_key_configured;
  char amap_key_source[16]; /* "environment" | "settings" | "legacy" | "none" */
  bool amap_key_migration_pending;
} SgPublicConfig;

typedef struct SgConfigPatch {
  bool has_diary_root;
  const char *diary_root;
  bool has_zoom;
  int zoom;
  bool has_background_transparency;
  int background_transparency;
  bool has_show_navigator;
  bool show_navigator;
  bool has_dark_mode;
  bool dark_mode;
  bool has_password_store;
  const char *password_store;
  bool has_amap_key;
  const char *amap_key;
} SgConfigPatch;

SgWindowState sg_default_window_state(void);
SgWindowState sg_normalize_window_state(double width, double height, bool maximized,
                                        bool width_valid, bool height_valid);
bool sg_same_window_state(const SgWindowState *left, const SgWindowState *right);

bool sg_is_valid_password_store(const char *value);
int sg_normalize_zoom(int zoom);
int sg_normalize_background_transparency(int transparency);

void sg_app_config_init_defaults(SgAppConfig *cfg);
void sg_app_config_free(SgAppConfig *cfg);
void sg_public_config_free(SgPublicConfig *cfg);

bool sg_config_load(const char *config_path, SgAppConfig *out_cfg, SgError *err);
bool sg_config_save(const char *config_path, const SgAppConfig *cfg, SgError *err);

bool sg_config_encrypt_amap_key(const SgKeyring *keyring, const char *password_store,
                                const char *plaintext_key, char **out_encrypted, SgError *err);
bool sg_config_decrypt_amap_key(const SgKeyring *keyring, const char *password_store,
                                const char *encrypted_blob, char **out_plaintext, SgError *err);
bool sg_config_current_amap_key(const SgAppConfig *cfg, const SgKeyring *keyring,
                                char **out_key, SgError *err);
bool sg_config_migrate_legacy_key(SgAppConfig *cfg, const SgKeyring *keyring,
                                  const char *config_path, bool *out_migrated);

SgPublicConfig sg_config_to_public(const SgAppConfig *cfg, const SgKeyring *keyring,
                                   const char *startup_password_store);
bool sg_config_apply_patch(SgAppConfig *cfg, const SgKeyring *keyring,
                           const char *startup_password_store,
                           const SgConfigPatch *patch, SgError *err);

#ifdef __cplusplus
}
#endif

#endif
