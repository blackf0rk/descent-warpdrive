#!/bin/bash
# Builds the libraries the Mac app takes along, into build-mac/libs, for macOS 11 and later on both kinds of Mac. Brew's
# only run on the macOS they were installed on and later ones. Does nothing when they're there already.
set -e
root=$(cd "$(dirname "$0")/.." && pwd)
work=$root/build-mac/libs-src
pre=$root/build-mac/libs
stamp=$(shasum "$0" | cut -d' ' -f1)
[ "$(cat "$pre/stamp" 2>/dev/null)" = "$stamp" ] && exit
rm -rf "$pre" "$work"
mkdir -p "$pre" "$work"
cd "$work"
export PKG_CONFIG_LIBDIR=$pre/lib/pkgconfig

clone() { git -c advice.detachedHead=false clone -q --depth 1 -b "$3" "https://github.com/$2" "$1"; } # clone <folder> <repo> <tag>
fetch() { # fetch <address> <sha256>
    curl -sSfL -o file "$1"
    echo "$2  file" | shasum -a 256 -c - >/dev/null
    tar xf file
}
build() { # build <source> <where to> <kinds of Mac> <cmake options>
    local src=$1 to=$2 kinds=$3; shift 3
    echo "== $src ($kinds)"
    rm -rf build
    cmake -S "$src" -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 \
        "-DCMAKE_OSX_ARCHITECTURES=$kinds" "-DCMAKE_INSTALL_PREFIX=$to" -DCMAKE_INSTALL_LIBDIR=lib "-DCMAKE_INSTALL_NAME_DIR=$pre/lib" \
        "-DCMAKE_PREFIX_PATH=$pre" "-DCMAKE_IGNORE_PREFIX_PATH=/opt/homebrew;/usr/local" -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
        "$@" > log 2>&1 || { tail -40 log; exit 1; }
    cmake --build build -j"$(sysctl -n hw.ncpu)" > log 2>&1 || { tail -60 log; exit 1; }
    cmake --install build > log 2>&1 || { tail -20 log; exit 1; }
}
both() { build "$1" "$pre" "arm64;x86_64" "${@:2}"; }
apart() { # for those whose code differs by kind: built one by one, then joined
    build "$1" "$work/intel" x86_64 "${@:2}"
    build "$1" "$pre" arm64 "${@:2}"
    for lib in "$work"/intel/lib/*.dylib; do
        [ -L "$lib" ] || lipo -create "$lib" "$pre/lib/$(basename "$lib")" -output "$pre/lib/$(basename "$lib")"
    done
    rm -rf "$work/intel"
}
license() { mkdir -p "$pre/licenses"; cp "$1" "$pre/licenses/$2.txt"; }

clone sdl2 libsdl-org/SDL release-2.32.10
both sdl2 -DSDL_STATIC=OFF -DSDL_TEST=OFF
license sdl2/LICENSE.txt SDL2
clone sdl12 libsdl-org/sdl12-compat release-1.2.78
both sdl12 -DSDL12TESTS=OFF
license sdl12/LICENSE.txt sdl12-compat
clone physfs icculus/physfs release-3.2.0
both physfs -DPHYSFS_BUILD_STATIC=OFF -DPHYSFS_BUILD_TEST=OFF -DPHYSFS_BUILD_DOCS=OFF
install_name_tool -id "$pre/lib/libphysfs.1.dylib" "$pre/lib/libphysfs.1.dylib" # it leaves the folder out
license physfs/LICENSE.txt physfs
clone png pnggroup/libpng v1.6.58
both png -DPNG_STATIC=OFF -DPNG_FRAMEWORK=OFF -DPNG_TESTS=OFF -DPNG_TOOLS=OFF -DPNG_HARDWARE_OPTIMIZATIONS=OFF
license png/LICENSE libpng
fetch https://github.com/nigels-com/glew/releases/download/glew-2.3.1/glew-2.3.1.tgz b64790f94b926acd7e8f84c5d6000a86cb43967bd1e688b03089079799c9e889
both glew-2.3.1/build/cmake -DBUILD_UTILS=OFF
license glew-2.3.1/LICENSE.txt glew
clone ogg xiph/ogg v1.3.6
both ogg -DBUILD_TESTING=OFF -DINSTALL_DOCS=OFF
license ogg/COPYING ogg
clone vorbis xiph/vorbis v1.3.7
both vorbis
license vorbis/COPYING vorbis
clone flac xiph/flac 1.5.0
apart flac -DBUILD_CXXLIBS=OFF -DBUILD_PROGRAMS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_TESTING=OFF -DBUILD_DOCS=OFF -DINSTALL_MANPAGES=OFF
license flac/COPYING.Xiph flac
fetch https://www.mpg123.de/download/mpg123-1.33.7.tar.bz2 31d0e35a4ca567ec9b5ebda6c3062bb4435d6d3eacd6ef0d95cadd7854dc03ee
apart mpg123-1.33.7/ports/cmake -DBUILD_PROGRAMS=OFF -DBUILD_LIBOUT123=OFF
license mpg123-1.33.7/COPYING mpg123
clone fluidsynth FluidSynth/fluidsynth v2.6.4
git -C fluidsynth submodule --quiet update --init --depth 1 gcem
off=(); for o in aufile dbus jack ladspa libsndfile midishare network openmp portaudio readline sdl3 native-dls signalsmith coreaudio coremidi; do off+=("-Denable-$o=OFF"); done
both fluidsynth "${off[@]}" -Denable-framework=OFF
license fluidsynth/LICENSE fluidsynth

for lib in "$pre"/lib/*.dylib; do
    [ -L "$lib" ] || echo "$(basename "$lib"): $(lipo -archs "$lib"), macOS $(otool -l "$lib" | awk '/minos|LC_VERSION_MIN/ {print $2}' | sort -u | tr '\n' ' ')"
done
rm -rf "$work"
echo "$stamp" > "$pre/stamp"
