# Builds both games of Descent Warpdrive and zips them up for players: build\Descent-Warpdrive-Windows.zip, to go on the Releases page.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
& "$PSScriptRoot\build.ps1"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
& "$PSScriptRoot\build.ps1" -D2
if ($LASTEXITCODE) { exit $LASTEXITCODE }
$dir = "$root\build\Descent Warpdrive"
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
# Descent 2 keeps its pilots and settings in its own folder when Descent 1's program has this name (d2/misc/physfsx.c)
New-Item -ItemType Directory "$dir\licenses", "$dir\missions", "$dir\Descent 2\missions" | Out-Null
Copy-Item "$root\build\main\d1x-redux.exe" "$dir\Descent 1 Warpdrive.exe"
Copy-Item "$root\build\d2\main\d2x-redux.exe" "$dir\Descent 2 Warpdrive.exe"
Copy-Item "$root\build\main\*.dll" $dir
# Microsoft's runtime, so nobody has to install it
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
Copy-Item (Get-ChildItem "$vs\VC\Redist\MSVC\*\x86\*.CRT\vcruntime140.dll" | Select-Object -Last 1) $dir
Copy-Item "$root\COPYING.txt" "$dir\licenses\Descent Warpdrive and DXX-Redux.txt"
foreach ($lib in 'sdl1', 'sdl1-mixer', 'physfs', 'libpng', 'glew', 'zlib') {
    Copy-Item "$root\build\vcpkg_installed\x86-windows\share\$lib\copyright" "$dir\licenses\$lib.txt"
}
Copy-Item "$PSScriptRoot\readme.txt" "$dir\README.txt"
$zip = "$root\build\Descent-Warpdrive-Windows.zip"
if (Test-Path $zip) { Remove-Item $zip }
Compress-Archive $dir $zip
Get-Item $zip
