pkgname=mac-overview-git
pkgver=0.1.0.r1.g0000000
pkgrel=1
pkgdesc='Mission Control-inspired workspace overview for i3'
arch=('x86_64' 'aarch64')
url='https://github.com/ablakely/mac-overview'
license=('MIT')
depends=('gtk4' 'json-glib')
makedepends=('git' 'meson' 'ninja' 'gcc' 'pkgconf')
optdepends=('i3-wm: workspace navigation and window actions')
provides=('mac-overview')
conflicts=('mac-overview')
_gitname='mac-overview'
source=("git+https://github.com/ablakely/mac-overview.git")
sha256sums=('SKIP')

pkgver() {
  cd "$_gitname"
  printf '0.1.0.r%s.g%s\n' \
    "$(git rev-list --count HEAD)" \
    "$(git rev-parse --short=7 HEAD)"
}

build() {
  cd "$_gitname"
  meson setup build --prefix=/usr --buildtype=release --wrap-mode=nodownload
  meson compile -C build
}

check() {
  cd "$_gitname"
  meson test -C build --print-errorlogs
}

package() {
  cd "$_gitname"
  DESTDIR="$pkgdir" meson install -C build
  install -Dm644 LICENSE \
    "$pkgdir/usr/share/licenses/$pkgname/LICENSE"
}
