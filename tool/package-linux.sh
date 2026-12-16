#!/bin/bash
# Builds Descent Warpdrive and packs it for players on Linux: build-linux/Descent-Warpdrive-Linux.tar.gz, with an AppImage of each game in it.
# .gitlab-ci.yml runs this; on a PC, it needs the packages that installs. Anything given goes to cmake.
set -e
root=$(cd "$(dirname "$0")/.." && pwd)
out=${OUT:-$root/build-linux}
export APPIMAGE_EXTRACT_AND_RUN=1 ARCH=x86_64
for n in 1 2; do
    cmake -S "$root/d$n" -B "$out/d$n" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DOpenGL_GL_PREFERENCE=LEGACY "$@"
    cmake --build "$out/d$n" -j"${JOBS:-$(nproc)}"
done

cd "$out"
get() { [ -f "$1" ] || curl -sSfL -o "$1" "$2"; chmod a+x "$1"; }
get linuxdeploy https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage
get appimagetool https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-x86_64.AppImage
get TimGM6mb.sf2 https://github.com/arbruijn/TimGM6mb/releases/download/v20100822/TimGM6mb.sf2

rm -rf appdir* "Descent Warpdrive"
mkdir -p "Descent Warpdrive/missions" "Descent Warpdrive/licenses"
# The music's library needs JACK's, which not every desktop has and linuxdeploy leaves out
jack=$(ldconfig -p | sed -n 's/.*libjack\.so\.0 (.*x86-64.*) => //p' | head -1)
pack() { # 1 or 2, icon
    exe=d$1x-redux name="Descent $1 Warpdrive" app=appdir$1
    mkdir -p $app/usr/share/sounds/sf3
    cp TimGM6mb.sf2 $app/usr/share/sounds/sf3/default-GM.sf3 # for the game's music
    sed "s/^Name=.*/Name=$name/; s/^Comment=.*/Comment=Descent $1 with portals/" "$root/d$1/$exe.desktop" > $exe.desktop
    cp "$root/branding/D$1/icon/png/$2/D$1-icon-$2-256.png" $exe.png
    ./linuxdeploy ${jack:+--library "$jack"} --appdir $app -e d$1/main/$exe -d $exe.desktop -i $exe.png
    ./appimagetool --no-appstream $app "Descent Warpdrive/$name.AppImage"
    for lib in $app/usr/share/doc/*/copyright; do # linuxdeploy puts those of what it took along there
        [ -f "$lib" ] && cp "$lib" "Descent Warpdrive/licenses/$(basename "$(dirname "$lib")").txt"
    done
}
pack 1 orange
pack 2 blue
cp "$root/COPYING.txt" "Descent Warpdrive/licenses/Descent Warpdrive and DXX-Redux.txt"
tr -d '\r' < "$root/tool/readme.txt" > "Descent Warpdrive/README.txt"
tar czf Descent-Warpdrive-Linux.tar.gz "Descent Warpdrive"
ls -la "$out/Descent-Warpdrive-Linux.tar.gz"
