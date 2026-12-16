# Builds Descent Warpdrive for Windows (32-bit, as stock 1.1 is) into build\main. With -Test, into build\test\main with the
# portal test in it (tool\test.ps1 runs that). With -D2, the same for Descent 2, in build\d2.
param([switch]$Test, [switch]$D2)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$out = if ($D2) { "$root\build\d2" } else { "$root\build" }
if ($Test) { $out += '\test' }
$game = if ($D2) { 'd2' } else { 'd1' }
$opt = if ($Test) { 'ON' } else { 'OFF' }
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$bat = "$vs\VC\Auxiliary\Build\vcvarsamd64_x86.bat"
cmd /c "`"$bat`" >nul && set" | ForEach-Object { if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($matches[1])" $matches[2] } }
if (-not $env:VCPKG_ROOT) { $env:VCPKG_ROOT = "$vs\VC\vcpkg" }
if (-not (Test-Path "$out\build.ninja")) {
    cmake -S "$root\$game" -B $out -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo "-DCMAKE_C_COMPILER=cl.exe" `
        "-DCMAKE_CXX_COMPILER=cl.exe" "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT\scripts\buildsystems\vcpkg.cmake" `
        -DVCPKG_TARGET_TRIPLET=x86-windows "-DPORTAL_TEST=$opt"
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
cmake --build $out
exit $LASTEXITCODE
