#!/bin/bash
# Makes the Windows installer, build/Descent-Warpdrive-Setup.exe, from the zip that tool/package.ps1 made. Runs on
# Linux (it needs nsis and unzip); .gitlab-ci.yml runs it.
set -e
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root/build"
version=$(sed -n 's/.*WARPDRIVE_VERSION "\(.*\)".*/\1/p' "$root/d1/main/vers_id.h" | tr -d '\r')
rm -rf installer && mkdir installer
unzip -q Descent-Warpdrive-Windows.zip -d installer || [ $? = 1 ] # 1: the zip has \ in its names, and it copes
makensis -V2 -DVERSION="$version" -DFILES="$root/build/installer/Descent Warpdrive" -DBRANDING="$root/branding" \
    -DART="$root/tool/installer.bmp" -DOUT="$root/build/Descent-Warpdrive-Setup.exe" "$root/tool/installer.nsi"
rm -rf installer
ls -la Descent-Warpdrive-Setup.exe
