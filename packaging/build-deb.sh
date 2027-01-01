#!/bin/sh
# Builds the Cardputer Zero package: packaging/build-deb.sh <version> [binary] [out-dir]
set -eu

version=${1:?usage: build-deb.sh <version> [binary] [out-dir]}
binary=${2:-build/cp0-libretro-fb0}
out_dir=${3:-dist}
here=$(cd "$(dirname "$0")" && pwd)

root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
chmod 755 "$root"

app=$root/usr/share/APPLaunch
doc=$root/usr/share/doc/retro-zero
install -Dm755 "$binary" "$root/usr/bin/retro-zero"
install -Dm755 "$here/retro-zero-launch" "$app/retro-zero/retro-zero-launch"
install -Dm644 "$here/retro-zero.desktop" "$app/applications/retro-zero.desktop"
install -Dm644 "$here/retro-zero.png" "$app/share/images/retro-zero.png"
install -Dm644 "$here/copyright" "$doc/copyright"
install -d "$doc/licenses"
install -m644 "$here"/licenses/* "$doc/licenses/"

size=$(du -sk "$root/usr" | cut -f1)
mkdir -p "$root/DEBIAN" "$out_dir"
(cd "$root" && find usr -type f -print0 | sort -z | xargs -0 md5sum > DEBIAN/md5sums)
cat > "$root/DEBIAN/control" <<EOF
Package: retro-zero
Version: $version
Architecture: arm64
Maintainer: geo-tp
Section: otherosfs
Priority: optional
Homepage: https://github.com/geo-tp/Retro-Zero
Installed-Size: $size
Depends: libc6 (>= 2.38), libstdc++6 (>= 13.1), libgcc-s1, libasound2t64 (>= 1.0.16) | libasound2 (>= 1.0.16), libpulse0, libegl1, libgles2, libwayland-client0, wget, unzip, ca-certificates
Description: Libretro emulator frontend for Cardputer Zero
 Retro-Zero provides a framebuffer-based console and ROM browser with shared
 audio and EGL/GLES2 rendering. Emulator cores are downloaded on demand.
 Game ROMs and emulator cores are not included.
EOF
chmod 644 "$root/DEBIAN/control" "$root/DEBIAN/md5sums"

dpkg-deb --root-owner-group -b "$root" "$out_dir/retro-zero_${version}_cardputer-zero.deb"
