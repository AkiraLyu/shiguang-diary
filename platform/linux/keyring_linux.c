#include "shiguang/platform/platform.h"
#include "shiguang/core/util.h"
#include <errno.h>
#include <gio/gio.h>
#include <libsecret/secret.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const SecretSchema k_shiguang_secret_schema = {
  "dev.local.shiguang.diary",
  SECRET_SCHEMA_NONE,
  {
    {"purpose", SECRET_SCHEMA_ATTRIBUTE_STRING},
    {NULL, 0}
  },
  0, 0, 0, 0, 0, 0, 0, 0
};

static bool dbus_service_available(GDBusConnection *bus, const char *bus_name) {
  if (!bus || !bus_name) return false;
  GError *gerr = NULL;
  GVariant *res = g_dbus_connection_call_sync(
    bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
    "NameHasOwner", g_variant_new("(s)", bus_name), G_VARIANT_TYPE("(b)"),
    G_DBUS_CALL_FLAGS_NONE, 800, NULL, &gerr);
  if (res) {
    gboolean has = FALSE;
    g_variant_get(res, "(b)", &has);
    g_variant_unref(res);
    if (has) return true;
  }
  g_clear_error(&gerr);

  res = g_dbus_connection_call_sync(
    bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
    "ListActivatableNames", NULL, G_VARIANT_TYPE("(as)"),
    G_DBUS_CALL_FLAGS_NONE, 800, NULL, &gerr);
  if (res) {
    GVariantIter *iter = NULL;
    g_variant_get(res, "(as)", &iter);
    const char *name = NULL;
    bool found = false;
    while (g_variant_iter_loop(iter, "&s", &name)) {
      if (name && strcmp(name, bus_name) == 0) {
        found = true;
        break;
      }
    }
    g_variant_iter_free(iter);
    g_variant_unref(res);
    return found;
  }
  g_clear_error(&gerr);
  return false;
}

static const char *kwallet_bus_name(const char *backend) {
  if (strcmp(backend, "kwallet6") == 0) return "org.kde.kwalletd6";
  if (strcmp(backend, "kwallet5") == 0) return "org.kde.kwalletd5";
  if (strcmp(backend, "kwallet") == 0) return "org.kde.kwalletd";
  return NULL;
}

static const char *kwallet_object_path(const char *backend) {
  if (strcmp(backend, "kwallet6") == 0) return "/modules/kwalletd6";
  if (strcmp(backend, "kwallet5") == 0) return "/modules/kwalletd5";
  return "/modules/kwalletd";
}

static bool desktop_prefers_kde(void) {
  const char *desktop = getenv("XDG_CURRENT_DESKTOP");
  if (!desktop) return false;
  return strstr(desktop, "KDE") != NULL || strstr(desktop, "kde") != NULL;
}

static SgKeyringStatus linux_keyring_get_status(void *user_data, const char *configured_store) {
  (void)user_data;
  SgKeyringStatus st = {0};
  st.supported = true;
  snprintf(st.backend, sizeof(st.backend), "%s", "basic_text");
  st.available = false;

  const char *store = (configured_store && configured_store[0]) ? configured_store : "auto";
  GError *gerr = NULL;
  GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &gerr);
  if (!bus) {
    g_clear_error(&gerr);
    return st;
  }

  if (strcmp(store, "auto") == 0) {
    if (desktop_prefers_kde()) {
      const char *korder[] = {"kwallet6", "kwallet5", "kwallet"};
      for (size_t i = 0; i < 3; i++) {
        if (dbus_service_available(bus, kwallet_bus_name(korder[i]))) {
          snprintf(st.backend, sizeof(st.backend), "%s", korder[i]);
          st.available = true;
          g_object_unref(bus);
          return st;
        }
      }
    }
    if (dbus_service_available(bus, "org.freedesktop.secrets")) {
      snprintf(st.backend, sizeof(st.backend), "%s", "gnome-libsecret");
      st.available = true;
      g_object_unref(bus);
      return st;
    }
    const char *korder[] = {"kwallet6", "kwallet5", "kwallet"};
    for (size_t i = 0; i < 3; i++) {
      if (dbus_service_available(bus, kwallet_bus_name(korder[i]))) {
        snprintf(st.backend, sizeof(st.backend), "%s", korder[i]);
        st.available = true;
        g_object_unref(bus);
        return st;
      }
    }
  } else if (strcmp(store, "gnome-libsecret") == 0) {
    if (dbus_service_available(bus, "org.freedesktop.secrets")) {
      snprintf(st.backend, sizeof(st.backend), "%s", "gnome-libsecret");
      st.available = true;
    }
  } else {
    const char *bus_name = kwallet_bus_name(store);
    if (bus_name && dbus_service_available(bus, bus_name)) {
      snprintf(st.backend, sizeof(st.backend), "%s", store);
      st.available = true;
    }
  }

  g_object_unref(bus);
  return st;
}

static bool decode_key_32(const char *encoded, uint8_t out_key[32]) {
  if (!encoded || !encoded[0]) return false;
  uint8_t *raw = NULL;
  size_t raw_len = 0;
  if (!sg_base64url_decode(encoded, &raw, &raw_len)) return false;
  bool ok = (raw_len == 32);
  if (ok) memcpy(out_key, raw, 32);
  if (raw) memset(raw, 0, raw_len);
  free(raw);
  return ok;
}

static bool libsecret_get_key(bool create_if_missing, uint8_t out_key[32], SgError *err) {
  GError *gerr = NULL;
  gchar *stored = secret_password_lookup_sync(
    &k_shiguang_secret_schema, NULL, &gerr, "purpose", "amap-master-key", NULL);
  if (gerr) {
    sg_error_setf(err, EACCES, "访问 Libsecret 密钥环失败：%s", gerr->message);
    g_error_free(gerr);
    return false;
  }
  if (stored) {
    bool ok = decode_key_32(stored, out_key);
    secret_password_free(stored);
    if (ok) return true;
  }
  if (!create_if_missing) {
    sg_error_set(err, ENOENT, "密钥环中未找到加密密钥");
    return false;
  }

  uint8_t key_bytes[32];
  if (RAND_bytes(key_bytes, sizeof(key_bytes)) != 1) {
    sg_error_set(err, EIO, "生成随机密钥失败");
    return false;
  }
  char *encoded = sg_base64url_encode(key_bytes, sizeof(key_bytes));
  gboolean saved = secret_password_store_sync(
    &k_shiguang_secret_schema, SECRET_COLLECTION_DEFAULT,
    "拾光日记高德密钥加密主密钥", encoded, NULL, &gerr,
    "purpose", "amap-master-key", NULL);
  memset(encoded, 0, strlen(encoded));
  free(encoded);
  if (!saved || gerr) {
    memset(key_bytes, 0, sizeof(key_bytes));
    sg_error_setf(err, EACCES, "保存密钥到 Libsecret 失败：%s",
                  gerr ? gerr->message : "未知错误");
    if (gerr) g_error_free(gerr);
    return false;
  }
  memcpy(out_key, key_bytes, 32);
  memset(key_bytes, 0, sizeof(key_bytes));
  return true;
}

static bool kwallet_get_key(const char *backend, bool create_if_missing,
                            uint8_t out_key[32], SgError *err) {
  const char *bus_name = kwallet_bus_name(backend);
  const char *obj_path = kwallet_object_path(backend);
  if (!bus_name) {
    sg_error_set(err, EINVAL, "未知 KWallet 后端");
    return false;
  }
  GError *gerr = NULL;
  GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &gerr);
  if (!bus) {
    sg_error_setf(err, EACCES, "无法连接会话 D-Bus：%s", gerr ? gerr->message : "");
    g_clear_error(&gerr);
    return false;
  }

  GVariant *wres = g_dbus_connection_call_sync(
    bus, bus_name, obj_path, "org.kde.KWallet", "networkWallet",
    NULL, G_VARIANT_TYPE("(s)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &gerr);
  if (!wres) {
    sg_error_setf(err, EACCES, "无法获取 KWallet 默认钱包：%s", gerr ? gerr->message : "");
    g_clear_error(&gerr);
    g_object_unref(bus);
    return false;
  }
  gchar *wallet_name = NULL;
  g_variant_get(wres, "(s)", &wallet_name);
  g_variant_unref(wres);

  GVariant *ores = g_dbus_connection_call_sync(
    bus, bus_name, obj_path, "org.kde.KWallet", "open",
    g_variant_new("(sxs)", wallet_name ? wallet_name : "kdewallet", (gint64)0, "拾光日记"),
    G_VARIANT_TYPE("(i)"), G_DBUS_CALL_FLAGS_NONE, 10000, NULL, &gerr);
  g_free(wallet_name);
  if (!ores) {
    sg_error_setf(err, EACCES, "无法打开 KWallet：%s", gerr ? gerr->message : "");
    g_clear_error(&gerr);
    g_object_unref(bus);
    return false;
  }
  gint32 handle = -1;
  g_variant_get(ores, "(i)", &handle);
  g_variant_unref(ores);
  if (handle < 0) {
    sg_error_set(err, EACCES, "KWallet 打开被拒绝或失败");
    g_object_unref(bus);
    return false;
  }

  const char *folder = "shiguang-diary";
  const char *key_name = "amap-master-key";

  GVariant *hfres = g_dbus_connection_call_sync(
    bus, bus_name, obj_path, "org.kde.KWallet", "hasFolder",
    g_variant_new("(iss)", handle, folder, "拾光日记"),
    G_VARIANT_TYPE("(b)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &gerr);
  gboolean has_folder = FALSE;
  if (hfres) {
    g_variant_get(hfres, "(b)", &has_folder);
    g_variant_unref(hfres);
  }
  g_clear_error(&gerr);

  if (has_folder) {
    GVariant *rres = g_dbus_connection_call_sync(
      bus, bus_name, obj_path, "org.kde.KWallet", "readPassword",
      g_variant_new("(isss)", handle, folder, key_name, "拾光日记"),
      G_VARIANT_TYPE("(s)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &gerr);
    if (rres) {
      gchar *pw = NULL;
      g_variant_get(rres, "(s)", &pw);
      g_variant_unref(rres);
      if (pw && pw[0]) {
        bool ok = decode_key_32(pw, out_key);
        memset(pw, 0, strlen(pw));
        g_free(pw);
        if (ok) {
          g_object_unref(bus);
          return true;
        }
      } else {
        g_free(pw);
      }
    }
    g_clear_error(&gerr);
  }

  if (!create_if_missing) {
    g_object_unref(bus);
    sg_error_set(err, ENOENT, "KWallet 中未找到加密密钥");
    return false;
  }

  if (!has_folder) {
    GVariant *cf = g_dbus_connection_call_sync(
      bus, bus_name, obj_path, "org.kde.KWallet", "createFolder",
      g_variant_new("(iss)", handle, folder, "拾光日记"),
      G_VARIANT_TYPE("(b)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &gerr);
    if (cf) g_variant_unref(cf);
    g_clear_error(&gerr);
  }

  uint8_t key_bytes[32];
  if (RAND_bytes(key_bytes, sizeof(key_bytes)) != 1) {
    g_object_unref(bus);
    sg_error_set(err, EIO, "生成随机密钥失败");
    return false;
  }
  char *encoded = sg_base64url_encode(key_bytes, sizeof(key_bytes));
  GVariant *wpres = g_dbus_connection_call_sync(
    bus, bus_name, obj_path, "org.kde.KWallet", "writePassword",
    g_variant_new("(issss)", handle, folder, key_name, encoded, "拾光日记"),
    G_VARIANT_TYPE("(i)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL, &gerr);
  memset(encoded, 0, strlen(encoded));
  free(encoded);

  int wr_rc = -1;
  if (wpres) {
    g_variant_get(wpres, "(i)", &wr_rc);
    g_variant_unref(wpres);
  }
  g_object_unref(bus);

  if (gerr || wr_rc != 0) {
    memset(key_bytes, 0, sizeof(key_bytes));
    sg_error_setf(err, EACCES, "写入 KWallet 密钥失败：%s", gerr ? gerr->message : "写入失败");
    g_clear_error(&gerr);
    return false;
  }
  memcpy(out_key, key_bytes, 32);
  memset(key_bytes, 0, sizeof(key_bytes));
  return true;
}

static bool linux_keyring_get_wrapping_key(void *user_data, const char *configured_store,
                                           bool create_if_missing, uint8_t out_key[32],
                                           SgError *err) {
  SgKeyringStatus st = linux_keyring_get_status(user_data, configured_store);
  if (!st.available) {
    sg_error_setf(err, EACCES, "系统密钥服务不可用（当前后端：%s）", st.backend);
    return false;
  }
  if (strcmp(st.backend, "gnome-libsecret") == 0) {
    return libsecret_get_key(create_if_missing, out_key, err);
  }
  return kwallet_get_key(st.backend, create_if_missing, out_key, err);
}

SgKeyring sg_linux_keyring_create(void) {
  return (SgKeyring){
    .user_data = NULL,
    .get_status = linux_keyring_get_status,
    .get_wrapping_key = linux_keyring_get_wrapping_key,
  };
}

void sg_linux_keyring_destroy(SgKeyring *keyring) {
  if (keyring) memset(keyring, 0, sizeof(*keyring));
}
