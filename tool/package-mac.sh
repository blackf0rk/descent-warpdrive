#!/bin/bash
# Builds Descent Warpdrive as a Mac app and packs it for players: build-mac/Descent-Warpdrive-Mac.zip. It runs on Apple
# silicon and Intel, macOS 11 and later. Needs Xcode's command line tools and brew's cmake, pkgconf and dylibbundler.
set -e
root=$(cd "$(dirname "$0")/.." && pwd)
out=$root/build-mac
app="$out/Descent Warpdrive.app"
mkdir -p "$out"

bash "$root/tool/mac-libs.sh"
libs=$out/libs
export PKG_CONFIG_LIBDIR=$libs/lib/pkgconfig
cmake -S "$root/d1" -B "$out/d1" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 \
    "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64" "-DCMAKE_PREFIX_PATH=$libs" "-DCMAKE_IGNORE_PREFIX_PATH=/opt/homebrew;/usr/local"
cmake --build "$out/d1" -j"$(sysctl -n hw.ncpu)"
version=$(sed -n 's/.*WARPDRIVE_VERSION "\(.*\)".*/\1/p' "$root/d1/main/vers_id.h" | tr -d '\r')
exe=$out/d1/main/d1x-redux
rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources/licenses" "$app/Contents/libs"
cp "$exe" "$app/Contents/MacOS/"
cp "$root/branding/D1/icon/mac/D1-icon-color.icns" "$app/Contents/Resources/d1x-redux.icns"
cp "$root/d1/arch/cocoa/Info.plist" "$app/Contents/Info.plist"
plist() { /usr/libexec/PlistBuddy -c "$1" "$app/Contents/Info.plist"; }
plist "Set :CFBundleIdentifier io.github.blackf0rk.descent-warpdrive"
plist "Set :CFBundleVersion $version"
plist "Add :CFBundleShortVersionString string $version"
plist "Add :CFBundleName string Descent Warpdrive"
plist "Add :NSHighResolutionCapable bool true"
printf 'APPLDCNT' > "$app/Contents/PkgInfo"

dylibbundler -ns -od -b -x "$app/Contents/MacOS/d1x-redux" -d "$app/Contents/libs" -s "$out/d1/_deps/sdl_mixer-1.2-cmake-build" -s "$libs/lib" </dev/null
# sdl12-compat opens SDL 2 by itself, so nothing above says it's needed
sdl=$app/Contents/libs/libSDL2-2.0.0.dylib
cp -L "$libs/lib/libSDL2-2.0.0.dylib" "$sdl"
install_name_tool -id "@executable_path/../libs/libSDL2-2.0.0.dylib" "$sdl"
cp "$libs"/licenses/* "$app/Contents/Resources/licenses/"
find "$app/Contents/libs" -name '*.dylib' -exec codesign -f -s - '{}' \;
codesign -f -s - "$app/Contents/MacOS/d1x-redux"
codesign -f -s - "$app"
codesign --verify --deep --strict "$app"
# Nothing in it may need this Mac's own libraries, or a newer macOS
for f in "$app/Contents/MacOS/d1x-redux" "$app"/Contents/libs/*; do
    echo "$(basename "$f"): $(lipo -archs "$f"), macOS $(otool -l "$f" | awk '/minos/ {print $2}' | sort -u | tr '\n' ' ')"
    if otool -L "$f" | grep -E "^[[:space:]]+(/opt/|/usr/local|/Users|@rpath)"; then echo "needs those"; exit 1; fi
    [ "$(lipo -archs "$f" | wc -w | tr -d ' ')" = 2 ] || { echo "only for one kind of Mac"; exit 1; }
done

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
