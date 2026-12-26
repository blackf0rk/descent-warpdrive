#!/bin/bash
# Makes the Windows installer, build/Descent-Warpdrive-Setup.exe, from the zip that tool/package.ps1 made, and signs
# the programs in both when there's a key to do it with (sign-windows.sh). Runs on Linux; needs nsis, unzip and zip, and
# to sign, curl and Java. .gitlab-ci.yml runs it.
set -e
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root/build"
version=$(sed -n 's/.*WARPDRIVE_VERSION "\(.*\)".*/\1/p' "$root/warpdrive/version.h" | tr -d '\r')
rm -rf installer && mkdir installer
unzip -q Descent-Warpdrive-Windows.zip -d installer || [ $? = 1 ] # 1: the zip has \ in its names, and it copes
files="$root/build/installer/Descent Warpdrive"
sign=()
if [ -n "$AZURE_CLIENT_SECRET" ]; then
    for f in "$files"/*.exe "$files"/*.dll; do
        case "$f" in */vcruntime*) ;; *) bash "$root/tool/sign-windows.sh" "$f";; esac # that one is signed by Microsoft
    done
    rm Descent-Warpdrive-Windows.zip
    (cd installer && zip -qr ../Descent-Warpdrive-Windows.zip "Descent Warpdrive")
    sign=(-DSIGN="$root/tool/sign-windows.sh") # for the uninstaller, as it's made
elif [ "$CI_COMMIT_BRANCH" = warpdrive ]; then # a release may be made from it
    echo "A release has to be signed, and there's no AZURE_CLIENT_SECRET"; exit 1
else
    echo "No AZURE_CLIENT_SECRET: not signed"
fi
makensis -V2 -DVERSION="$version" -DFILES="$files" -DBRANDING="$root/branding" -DART="$root/tool/installer.bmp" \
    -DOUT="$root/build/Descent-Warpdrive-Setup.exe" "${sign[@]}" "$root/tool/installer.nsi"
[ -z "$AZURE_CLIENT_SECRET" ] || bash "$root/tool/sign-windows.sh" Descent-Warpdrive-Setup.exe
rm -rf installer
ls -la Descent-Warpdrive-Setup.exe Descent-Warpdrive-Windows.zip
