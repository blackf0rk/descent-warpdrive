#!/bin/bash
# Builds Descent Warpdrive as a Mac app and packs it for players: build-mac/Descent-Warpdrive-Mac.dmg. It runs on Apple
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
version=$(sed -n 's/.*WARPDRIVE_VERSION "\(.*\)".*/\1/p' "$root/warpdrive/version.h" | tr -d '\r')
exe=$out/d1/main/d1x-redux
rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources/licenses" "$app/Contents/libs"
cp "$exe" "$app/Contents/MacOS/"
cp "$root/branding/D1/icon/mac/D1-icon-orange.icns" "$app/Contents/Resources/d1x-redux.icns"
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
cp "$root/COPYING.txt" "$app/Contents/Resources/licenses/Descent Warpdrive and DXX-Redux.txt"
# With Apple's key here (APPLE_API_KEY a file, APPLE_API_KEY_ID, APPLE_API_ISSUER), it's signed with the Developer ID in
# this Mac's keychain and Apple checks it, so it opens anywhere. Without, it's only signed for trying here
if [ -f "$APPLE_API_KEY" ]; then
    id=$(security find-identity -v -p codesigning | sed -n 's/.*) \([0-9A-F]*\) "Developer ID Application.*/\1/p' | head -1)
    [ -n "$id" ] || { echo "no Developer ID in the keychain"; exit 1; }
    sign=(codesign -f --timestamp --options runtime -s "$id")
elif [ -n "$CI_COMMIT_TAG" ]; then
    echo "A release has to be signed, and there's no APPLE_API_KEY"; exit 1
else
    echo "No APPLE_API_KEY: not signed for anyone else"
    id=; sign=(codesign -f -s -)
fi
# Has Apple check the first, and puts their answer in the second
notarise() {
    key=(--key "$APPLE_API_KEY" --key-id "$APPLE_API_KEY_ID" --issuer "$APPLE_API_ISSUER")
    xcrun notarytool submit "$1" "${key[@]}" --wait --timeout 30m | tee "$out/notary.txt"
    grep -q "status: Accepted" "$out/notary.txt" && xcrun stapler staple "$2" && return
    xcrun notarytool log "$(sed -n 's/^ *id: //p' "$out/notary.txt" | head -1)" "${key[@]}"
    exit 1
}
find "$app/Contents/libs" -name '*.dylib' -print0 | while IFS= read -r -d '' f; do "${sign[@]}" "$f"; done
"${sign[@]}" "$app/Contents/MacOS/d1x-redux"
"${sign[@]}" "$app"
codesign --verify --deep --strict "$app"
# Nothing in it may need this Mac's own libraries, or a newer macOS
for f in "$app/Contents/MacOS/d1x-redux" "$app"/Contents/libs/*; do
    echo "$(basename "$f"): $(lipo -archs "$f"), macOS $(otool -l "$f" | awk '/minos/ {print $2}' | sort -u | tr '\n' ' ')"
    if otool -L "$f" | grep -E "^[[:space:]]+(/opt/|/usr/local|/Users|@rpath)"; then echo "needs those"; exit 1; fi
    [ "$(lipo -archs "$f" | wc -w | tr -d ' ')" = 2 ] || { echo "only for one kind of Mac"; exit 1; }
done

if [ -n "$id" ]; then
    ditto -c -k --keepParent "$app" "$out/notary.zip"
    notarise "$out/notary.zip" "$app"
    rm "$out/notary.zip"
fi

# Open it, drag the game onto Applications
rm -rf "$out/dmg" "$out/Descent-Warpdrive-Mac.dmg"
mkdir -p "$out/dmg"
cp -R "$app" "$out/dmg/"
ln -s /Applications "$out/dmg/Applications"
hdiutil create -quiet -volname "Descent Warpdrive" -srcfolder "$out/dmg" -fs HFS+ -format UDZO -ov "$out/Descent-Warpdrive-Mac.dmg"
rm -rf "$out/dmg"
if [ -n "$id" ]; then
    codesign -f --timestamp -s "$id" "$out/Descent-Warpdrive-Mac.dmg"
    notarise "$out/Descent-Warpdrive-Mac.dmg" "$out/Descent-Warpdrive-Mac.dmg"
    spctl -a -vv -t exec "$app"
    spctl -a -vv -t open --context context:primary-signature "$out/Descent-Warpdrive-Mac.dmg"
fi
ls -la "$out/Descent-Warpdrive-Mac.dmg"
