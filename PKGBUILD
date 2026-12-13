# Maintainer: unixlover4000
pkgname=task-heatmap
pkgver=2.0
pkgrel=1
pkgdesc="A simple task tracker with a GTK-based heatmap visualization"
arch=('x86_64')
url="https://github.com/unixlover4000/task-heatmap"
license=('MIT')
depends=('gtk3')
optdepends=('hyprland: automatic time logging')
source=("task_heatmap.c" "store.c" "store.h" "tracker.c" "tracker.h"
        "Makefile" "task-heatmap.desktop")
md5sums=('SKIP' 'SKIP' 'SKIP' 'SKIP' 'SKIP' 'SKIP' 'SKIP')

build() {
  cd "$srcdir"
  make
}

package() {
  cd "$srcdir"
  make DESTDIR="$pkgdir" PREFIX=/usr install
}


