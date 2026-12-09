#!/usr/bin/env bash
# Package an Arch Linux / CachyOS build of the plugin.
#   package.sh <cmake-build-dir> <output-dir>
# Makes two files in <output-dir>:
#   <name>-<version>-arch-x86_64.tar.xz   per-user install (no root): run install.sh
#   <name>-<version>-1-x86_64.pkg.tar.zst  system package: sudo pacman -U <file>
set -euo pipefail

build_dir=$(realpath "$1")
mkdir -p "$2"
out_dir=$(realpath "$2")
name=${PLUGIN_NAME:-tallyfox-studio}
version=${PLUGIN_VERSION:?PLUGIN_VERSION must be set}
here=$(cd "$(dirname "$0")" && pwd)

stage=$(mktemp -d)
DESTDIR="$stage" cmake --install "$build_dir"

# Per-user tarball. tallyfox-studio/ holds the OBS 33+ layout (<name>.so and data/ side by
# side, for ~/.local/share/obs-studio/plugins) plus bin/64bit/<name>.so, the layout OBS 31 and 32
# load from ~/.config/obs-studio/plugins; install.sh puts each where it belongs.
work=$(mktemp -d)
top="$name-$version-arch-x86_64"
mkdir -p "$work/$top/$name/bin/64bit" "$work/$top/$name/data"
cp "$stage/usr/lib/obs-modules/plugins/$name.so" "$work/$top/$name/"
cp "$stage/usr/lib/obs-plugins/$name.so" "$work/$top/$name/bin/64bit/"
cp -r "$stage/usr/share/obs/obs-modules/plugins/$name/." "$work/$top/$name/data/"
install -m 755 "$here/install.sh" "$work/$top/install.sh"
tar -C "$work" -cJf "$out_dir/$top.tar.xz" "$top"
echo "Wrote $out_dir/$top.tar.xz"

# pacman package (makepkg refuses to run as root, so use a throwaway user in CI)
if command -v makepkg > /dev/null; then
  pkgwork=$(mktemp -d)
  cp "$here/PKGBUILD" "$pkgwork/"
  chmod -R a+rX "$stage"
  if [[ $(id -u) -eq 0 ]]; then
    id builder > /dev/null 2>&1 || useradd -m builder
    chown -R builder "$pkgwork"
    chmod a+rwx "$out_dir"
    runuser -u builder -- env TALLYFOX_STAGE="$stage" PLUGIN_VERSION="$version" \
      PKGDEST="$out_dir" bash -c "cd '$pkgwork' && makepkg --nodeps --noconfirm"
  else
    (cd "$pkgwork" && TALLYFOX_STAGE="$stage" PKGDEST="$out_dir" makepkg --nodeps --noconfirm)
  fi
fi
