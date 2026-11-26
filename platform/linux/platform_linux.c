#include "shiguang/platform/platform.h"
#include "shiguang/core/util.h"
#include <glib.h>
#include <stdlib.h>
#include <string.h>

static char *linux_get_config_dir(void *user_data) {
  (void)user_data;
  const char *override = getenv("SHIGUANG_CONFIG_DIR");
  if (override && override[0]) return sg_strdup(override);
  const char *xdg = getenv("XDG_CONFIG_HOME");
  if (xdg && xdg[0]) return sg_path_join(xdg, "shiguang-diary");
  const char *glib_cfg = g_get_user_config_dir();
  return sg_path_join(glib_cfg ? glib_cfg : ".", "shiguang-diary");
}

/* Defined in keyring_linux.c and http_soup.c */
SgKeyring sg_linux_keyring_create(void);
void sg_linux_keyring_destroy(SgKeyring *keyring);
SgHttpTransport sg_linux_http_create(void);
void sg_linux_http_destroy(SgHttpTransport *http);

SgPlatform sg_platform_linux_create(void) {
  SgPlatform p = {0};
  p.get_config_dir = linux_get_config_dir;
  p.config_dir_user_data = NULL;
  p.keyring = sg_linux_keyring_create();
  p.http = sg_linux_http_create();
  return p;
}

void sg_platform_linux_destroy(SgPlatform *platform) {
  if (!platform) return;
  sg_linux_keyring_destroy(&platform->keyring);
  sg_linux_http_destroy(&platform->http);
  memset(platform, 0, sizeof(*platform));
}
