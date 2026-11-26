# Maintainer: Akira <akira@local.invalid>

pkgname=shiguang-diary
pkgver=1.0.0
pkgrel=1
pkgdesc='基于 C17 核心库与原生 GTK4 前端的本地 Markdown 日记桌面应用'
arch=('x86_64' 'aarch64')
url='https://local.invalid/shiguang-diary'
license=('MIT')
depends=(
  'cairo'
  'gdk-pixbuf2'
  'glib2'
  'gtk4'
  'hicolor-icon-theme'
  'icu'
  'libavif'
  'libsecret'
  'libsoup3'
  'libwebp'
  'openssl'
  'pango'
  'sqlite'
  'wayland'
  'yyjson'
)
makedepends=(
  'meson'
  'ninja'
  'pkgconf'
  'wayland-protocols'
)
source=()
sha256sums=()

build() {
  meson setup "$srcdir/build" "$startdir" \
    --prefix=/usr \
    --buildtype=release \
    -Dwerror=false
  meson compile -C "$srcdir/build"
}

check() {
  mkdir -p "$srcdir/test-config" "$srcdir/test-xdg"
  SHIGUANG_CONFIG_DIR="$srcdir/test-config" \
  XDG_CONFIG_HOME="$srcdir/test-xdg" \
  meson test -C "$srcdir/build" --print-errorlogs
  SHIGUANG_CONFIG_DIR="$srcdir/test-config" \
  XDG_CONFIG_HOME="$srcdir/test-xdg" \
  "$srcdir/build/shiguang-diary" --version
}

package() {
  DESTDIR="$pkgdir" meson install -C "$srcdir/build"
  install -Dm644 "$startdir/data/protocols/LICENSE.ext-background-effect-v1" \
    "$pkgdir/usr/share/licenses/$pkgname/LICENSE.ext-background-effect-v1"
}
