#!/bin/bash
# Builds Descent Warpdrive as a Mac app, for the kind of Mac it's run on: build-mac/Descent Warpdrive.app
#   tool/package-mac.sh
# or makes one for both kinds out of two of those, and packs it for players: build-mac/Descent-Warpdrive-Mac.zip
#   tool/package-mac.sh <Intel's .app> <Apple silicon's .app>
# .github/workflows/package.yml does all three. Needs brew's dylibbundler sdl2 sdl12-compat physfs glew libogg mpg123 flac
# fluid-synth readline.
set -e
root=$(cd "$(dirname "$0")/.." && pwd)
out=$root/build-mac
app="$out/Descent Warpdrive.app"
mkdir -p "$out"

sign() {
    find "$app/Contents/libs" -name '*.dylib' -exec codesign -f -s - '{}' \;
    codesign -f -s - "$app/Contents/MacOS/d1x-redux"
    codesign -f -s - "$app"
    codesign --verify --deep --strict "$app"
}

if [ $# = 2 ]; then
    rm -rf "$app"
    cp -R "$2" "$app"
    (cd "$1" && find Contents/MacOS Contents/libs -type f) | while read -r f; do
        if [ ! -f "$2/$f" ]; then cp "$1/$f" "$app/$f"; else lipo -create "$1/$f" "$2/$f" -output "$app/$f"; fi
    done
    chmod +x "$app/Contents/MacOS/d1x-redux"
    sign
    rm -rf "$out/zip" "$out/Descent-Warpdrive-Mac.zip"
    mkdir -p "$out/zip/Descent Warpdrive/missions" "$out/zip/Descent Warpdrive/licenses"
    cp -R "$app" "$out/zip/Descent Warpdrive/"
    cp "$root/COPYING.txt" "$out/zip/Descent Warpdrive/licenses/Descent Warpdrive and DXX-Redux.txt"
    cp -R "$app/Contents/Resources/licenses/." "$out/zip/Descent Warpdrive/licenses/"
    tr -d '\r' < "$root/tool/readme.txt" > "$out/zip/Descent Warpdrive/README.txt"
    cat >> "$out/zip/Descent Warpdrive/README.txt" <<'END'

THE FIRST TIME, ON A MAC
Move this folder into Applications before you start. If the Mac won't open the game, go to System Settings >
Privacy & Security, scroll down and click Open Anyway.
END
    ditto -c -k --keepParent "$out/zip/Descent Warpdrive" "$out/Descent-Warpdrive-Mac.zip"
    ls -la "$out/Descent-Warpdrive-Mac.zip"
    exit
fi

export PKG_CONFIG_PATH=$(brew --prefix)/opt/readline/lib/pkgconfig # fluid-synth asks for it, and brew keeps it apart
export CPATH=$(brew --prefix)/include LIBRARY_PATH=$(brew --prefix)/lib # SDL_mixer doesn't look there by itself
cmake -S "$root/d1" -B "$out/d1" -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build "$out/d1" -j"$(sysctl -n hw.ncpu)"
version=$(sed -n 's/.*WARPDRIVE_VERSION "\(.*\)".*/\1/p' "$root/d1/main/vers_id.h" | tr -d '\r')
exe=$out/d1/main/d1x-redux
rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources/licenses" "$app/Contents/libs"
cp "$exe" "$app/Contents/MacOS/"
cp "$root/d1/arch/cocoa/d1x-redux.icns" "$app/Contents/Resources/"
cp "$root/d1/arch/cocoa/Info.plist" "$app/Contents/Info.plist"
plist() { /usr/libexec/PlistBuddy -c "$1" "$app/Contents/Info.plist"; }
plist "Set :CFBundleIdentifier io.github.blackf0rk.descent-warpdrive"
plist "Set :CFBundleVersion $version"
plist "Add :CFBundleShortVersionString string $version"
plist "Add :CFBundleName string Descent Warpdrive"
plist "Add :NSHighResolutionCapable bool true"
printf 'APPLDCNT' > "$app/Contents/PkgInfo"

dylibbundler -ns -od -b -x "$app/Contents/MacOS/d1x-redux" -d "$app/Contents/libs" -s "$out/d1/_deps/sdl_mixer-1.2-cmake-build"
# sdl12-compat opens SDL 2 by itself, so nothing above says it's needed (and SDL 2 may do the same with SDL 3)
for sdl in sdl2/lib/libSDL2-2.0.0.dylib sdl3/lib/libSDL3.0.dylib; do
    from=$(brew --prefix)/opt/$sdl
    [ -f "$from" ] || continue
    cp -L "$from" "$app/Contents/libs/"
    chmod u+w "$app/Contents/libs/$(basename "$sdl")"
    install_name_tool -id "@executable_path/../libs/$(basename "$sdl")" "$app/Contents/libs/$(basename "$sdl")"
    dylibbundler -ns -of -b -x "$app/Contents/libs/$(basename "$sdl")" -d "$app/Contents/libs"
done
for lib in "$(brew --prefix)"/opt/{sdl2,sdl2-compat,sdl3,sdl12-compat,physfs,glew,libogg,mpg123,flac,fluid-synth,glib,libsndfile,libvorbis,opus,lame,portaudio,readline,gettext,pcre2,libpng}; do
    for f in "$lib"/LICENSE* "$lib"/COPYING*; do [ -f "$f" ] && cp -L "$f" "$app/Contents/Resources/licenses/$(basename "$lib")-$(basename "$f" .txt).txt"; done
done
sign
# Nothing in it may come from this Mac's own brew
if find "$app/Contents/MacOS" "$app/Contents/libs" -type f -exec otool -L '{}' \; | grep -E '^\s+(/opt/homebrew|/usr/local)'; then echo "still needs those"; exit 1; fi
ls "$app/Contents/libs"
