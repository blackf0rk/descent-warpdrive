#!/bin/bash
# Builds D1: Warpdrive and packs it for players on Linux: build-linux/D1-Warpdrive-Linux.tar.gz, with an AppImage in it.
# .github/workflows/package.yml runs this; on a PC, it needs the packages that installs. Anything given goes to cmake.
set -e
root=$(cd "$(dirname "$0")/.." && pwd)
out=${OUT:-$root/build-linux}
export APPIMAGE_EXTRACT_AND_RUN=1 ARCH=x86_64
cmake -S "$root/d1" -B "$out/d1" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DOpenGL_GL_PREFERENCE=LEGACY "$@"
cmake --build "$out/d1" -j"$(nproc)"

cd "$out"
get() { [ -f "$1" ] || curl -sSfL -o "$1" "$2"; chmod a+x "$1"; }
get linuxdeploy https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage
get appimagetool https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-x86_64.AppImage
get TimGM6mb.sf2 https://github.com/arbruijn/TimGM6mb/releases/download/v20100822/TimGM6mb.sf2

rm -rf appdir "D1 Warpdrive"
mkdir -p appdir/usr/share/sounds/sf3
cp TimGM6mb.sf2 appdir/usr/share/sounds/sf3/default-GM.sf3 # for the game's music
sed 's/^Name=.*/Name=D1 Warpdrive/; s/^Comment=.*/Comment=Descent 1 with portals/' "$root/d1/d1x-redux.desktop" > d1x-redux.desktop
cp "$root/d1/d1x-redux.png" d1x-redux.png
./linuxdeploy --appdir appdir -e d1/main/d1x-redux -d d1x-redux.desktop -i d1x-redux.png

mkdir -p "D1 Warpdrive/missions" "D1 Warpdrive/licenses"
./appimagetool --no-appstream appdir "D1 Warpdrive/D1 Warpdrive.AppImage"
cp "$root/COPYING.txt" "D1 Warpdrive/licenses/D1 Warpdrive and DXX-Redux.txt"
for lib in appdir/usr/share/doc/*/copyright; do # linuxdeploy puts those of what it took along there
    [ -f "$lib" ] && cp "$lib" "D1 Warpdrive/licenses/$(basename "$(dirname "$lib")").txt"
done
tr -d '\r' < "$root/tool/readme.txt" > "D1 Warpdrive/README.txt"
tar czf D1-Warpdrive-Linux.tar.gz "D1 Warpdrive"
ls -la "$out/D1-Warpdrive-Linux.tar.gz"
