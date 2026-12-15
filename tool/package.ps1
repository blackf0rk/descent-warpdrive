# Builds Descent Warpdrive and zips it up for players: build\Descent-Warpdrive-Windows.zip, to go on the Releases page.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
& "$PSScriptRoot\build.ps1"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
$dir = "$root\build\Descent Warpdrive"
if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
New-Item -ItemType Directory "$dir\licenses", "$dir\missions" | Out-Null
Copy-Item "$root\build\main\d1x-redux.exe" "$dir\Descent Warpdrive.exe"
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
