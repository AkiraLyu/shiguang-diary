project(
  'shiguang-diary',
  'c',
  version: '1.0.0',
  license: 'MIT',
  meson_version: '>= 1.0.0',
  default_options: [
    'c_std=c17',
    'warning_level=2',
  ],
)

cc = meson.get_compiler('c')
add_project_arguments('-D_GNU_SOURCE', '-DSHIGUANG_VERSION="' + meson.project_version() + '"', language: 'c')

# Core dependencies (platform-independent)
sqlite_dep = dependency('sqlite3')
icu_uc_dep = dependency('icu-uc')
icu_i18n_dep = dependency('icu-i18n')
crypto_dep = dependency('libcrypto')
yyjson_dep = dependency('yyjson')
threads_dep = dependency('threads')
m_dep = cc.find_library('m', required: false)

core_deps = [
  sqlite_dep,
  icu_uc_dep,
  icu_i18n_dep,
  crypto_dep,
  yyjson_dep,
  threads_dep,
  m_dep,
]

# Linux platform & GTK4 UI dependencies
glib_dep = dependency('glib-2.0', version: '>= 2.74')
gio_dep = dependency('gio-2.0', version: '>= 2.74')
gtk4_dep = dependency('gtk4', version: '>= 4.10')
gtk4_wayland_dep = dependency('gtk4-wayland', required: false)
wayland_client_dep = dependency('wayland-client', required: false)
libsecret_dep = dependency('libsecret-1')
libsoup_dep = dependency('libsoup-3.0')
gdk_pixbuf_dep = dependency('gdk-pixbuf-2.0')
cairo_dep = dependency('cairo')
pangocairo_dep = dependency('pangocairo')
libwebp_dep = dependency('libwebp')
libavif_dep = dependency('libavif')

wayland_scanner = find_program('wayland-scanner', required: false)
have_wayland_blur = gtk4_wayland_dep.found() and wayland_client_dep.found() and wayland_scanner.found()

if have_wayland_blur
  add_project_arguments('-DSHIGUANG_HAVE_WAYLAND_BLUR=1', language: 'c')
  ext_bg_xml = files('data/protocols/ext-background-effect-v1.xml')
  ext_bg_client_h = custom_target(
    'ext-background-effect-v1-client-protocol-h',
    input: ext_bg_xml,
    output: 'ext-background-effect-v1-client-protocol.h',
    command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
  )
  ext_bg_protocol_c = custom_target(
    'ext-background-effect-v1-protocol-c',
    input: ext_bg_xml,
    output: 'ext-background-effect-v1-protocol.c',
    command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
  )
else
  add_project_arguments('-DSHIGUANG_HAVE_WAYLAND_BLUR=0', language: 'c')
endif

gnome = import('gnome')
gresources = gnome.compile_resources(
  'shiguang-resources',
  'data/resources/shiguang.gresource.xml',
  source_dir: 'data',
)

inc_dir = include_directories('include')

core_sources = files(
  'core/error.c',
  'core/util.c',
  'core/diary_files.c',
  'core/frontmatter.c',
  'core/markdown.c',
  'core/latex_math.c',
  'core/media_import.c',
  'core/trash_store.c',
  'core/location_store.c',
  'core/location_service.c',
  'core/location_migration.c',
  'core/analysis_store.c',
  'core/analysis_service.c',
  'core/config.c',
  'core/models.c',
  'core/app_backend.c',
)

shiguang_core_lib = static_library(
  'shiguang_core',
  core_sources,
  include_directories: inc_dir,
  dependencies: core_deps,
)

shiguang_core_dep = declare_dependency(
  link_with: shiguang_core_lib,
  include_directories: inc_dir,
  dependencies: core_deps,
)

platform_sources = files(
  'platform/linux/platform_linux.c',
  'platform/linux/keyring_linux.c',
  'platform/linux/http_soup.c',
  'platform/linux/desktop_gtk.c',
  'platform/linux/wayland_blur.c',
)

platform_deps = [
  glib_dep,
  gio_dep,
  gtk4_dep,
  libsecret_dep,
  libsoup_dep,
  shiguang_core_dep,
]

if have_wayland_blur
  platform_sources += [ext_bg_client_h, ext_bg_protocol_c]
  platform_deps += [gtk4_wayland_dep, wayland_client_dep]
endif

shiguang_platform_lib = static_library(
  'shiguang_platform_linux',
  platform_sources,
  include_directories: inc_dir,
  dependencies: platform_deps,
)

shiguang_platform_dep = declare_dependency(
  link_with: shiguang_platform_lib,
  include_directories: inc_dir,
  dependencies: platform_deps,
)

ui_sources = files(
  'ui/gtk4/main.c',
  'ui/gtk4/theme_md3.c',
  'ui/gtk4/icons.c',
  'ui/gtk4/image_loader.c',
  'ui/gtk4/math_paintable.c',
  'ui/gtk4/markdown_view.c',
  'ui/gtk4/timeline_view.c',
  'ui/gtk4/calendar_view.c',
  'ui/gtk4/wander_view.c',
  'ui/gtk4/analysis_view.c',
  'ui/gtk4/trash_view.c',
  'ui/gtk4/dialogs.c',
  'ui/gtk4/app_window.c',
) + gresources

ui_deps = [
  shiguang_platform_dep,
  shiguang_core_dep,
  gtk4_dep,
  gio_dep,
  glib_dep,
  gdk_pixbuf_dep,
  cairo_dep,
  pangocairo_dep,
  libwebp_dep,
  libavif_dep,
]

shiguang_exe = executable(
  'shiguang-diary',
  ui_sources,
  include_directories: inc_dir,
  dependencies: ui_deps,
  install: true,
)

generate_icon_exe = executable(
  'generate_icon',
  'tools/generate_icon.c',
  dependencies: [cairo_dep, m_dep],
  native: true,
)

app_icon_png = custom_target(
  'app-icon-png',
  output: 'dev.local.shiguang.diary.png',
  command: [generate_icon_exe, '@OUTPUT@'],
  install: true,
  install_dir: get_option('datadir') / 'icons/hicolor/512x512/apps',
)

install_data(
  'data/icons/dev.local.shiguang.diary.svg',
  install_dir: get_option('datadir') / 'icons/hicolor/scalable/apps',
)

install_data(
  'data/dev.local.shiguang.diary.desktop',
  install_dir: get_option('datadir') / 'applications',
)

# Unit and integration tests
test_diary_files = executable(
  'test_diary_files',
  'tests/test_diary_files.c',
  include_directories: inc_dir,
  dependencies: [shiguang_core_dep],
)
test('diary_files_media_trash', test_diary_files)

test_markdown_models = executable(
  'test_markdown_and_models',
  'tests/test_markdown_and_models.c',
  include_directories: inc_dir,
  dependencies: [shiguang_core_dep],
)
test('markdown_latex_models', test_markdown_models)

test_analysis_store = executable(
  'test_analysis_store',
  'tests/test_analysis_store.c',
  include_directories: inc_dir,
  dependencies: [shiguang_core_dep],
)
test('analysis_store_service', test_analysis_store)

test_location_migration = executable(
  'test_location_and_migration',
  'tests/test_location_and_migration.c',
  include_directories: inc_dir,
  dependencies: [shiguang_core_dep],
)
test('location_store_service_migration_config', test_location_migration)
