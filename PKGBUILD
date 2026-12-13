# Maintainer: unixlover4000
pkgname=task-heatmap
pkgver=3.0
pkgrel=1
pkgdesc="Screen time tracker with a GTK heatmap, for Hyprland"
arch=('x86_64')
url="https://github.com/unixlover4000/task-heatmap"
license=('MIT')
depends=('gtk3')
optdepends=('hyprland: needed for tracking')
source=("task_heatmap.c" "store.c" "store.h" "tracker.c" "tracker.h" "category.c" "category.h"
        "Makefile" "task-heatmap.desktop")
md5sums=('SKIP' 'SKIP' 'SKIP' 'SKIP' 'SKIP' 'SKIP' 'SKIP' 'SKIP' 'SKIP')

build() {
  cd "$srcdir"
  make
}

package() {
  cd "$srcdir"
  make DESTDIR="$pkgdir" PREFIX=/usr install
}


