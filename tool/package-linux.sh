#!/bin/bash
# Builds Descent Warpdrive and packs it for players on Linux: build-linux/Descent-Warpdrive-Linux.tar.gz, with an AppImage in it.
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

rm -rf appdir "Descent Warpdrive"
mkdir -p appdir/usr/share/sounds/sf3
cp TimGM6mb.sf2 appdir/usr/share/sounds/sf3/default-GM.sf3 # for the game's music
sed 's/^Name=.*/Name=Descent Warpdrive/; s/^Comment=.*/Comment=Descent 1 with portals/' "$root/d1/d1x-redux.desktop" > d1x-redux.desktop
cp "$root/branding/D1/icon/png/color/D1-icon-color-256.png" d1x-redux.png
# The music's library needs JACK's, which not every desktop has and linuxdeploy leaves out
jack=$(ldconfig -p | sed -n 's/.*libjack\.so\.0 (.*x86-64.*) => //p' | head -1)
./linuxdeploy ${jack:+--library "$jack"} --appdir appdir -e d1/main/d1x-redux -d d1x-redux.desktop -i d1x-redux.png

mkdir -p "Descent Warpdrive/missions" "Descent Warpdrive/licenses"
./appimagetool --no-appstream appdir "Descent Warpdrive/Descent Warpdrive.AppImage"
cp "$root/COPYING.txt" "Descent Warpdrive/licenses/Descent Warpdrive and DXX-Redux.txt"
for lib in appdir/usr/share/doc/*/copyright; do # linuxdeploy puts those of what it took along there
    [ -f "$lib" ] && cp "$lib" "Descent Warpdrive/licenses/$(basename "$(dirname "$lib")").txt"
done
tr -d '\r' < "$root/tool/readme.txt" > "Descent Warpdrive/README.txt"
tar czf Descent-Warpdrive-Linux.tar.gz "Descent Warpdrive"
ls -la "$out/Descent-Warpdrive-Linux.tar.gz"
