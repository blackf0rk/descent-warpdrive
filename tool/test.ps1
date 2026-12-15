# Two games on this PC that fly through portals by themselves (d1/main/portaltest.c). Build first: tool\build.ps1 -Test
# -Mission: the .msn file to fly in (its .hog beside it), Chaos if none is given.
# Prints what they found; any line with FAIL in it is one. Their windows stay on the taskbar.
param([string]$Hog = 'C:\Program Files\GOG Galaxy\Games\Descent', [string]$Mission, [switch]$Solo, [int]$Seconds = 240)
$root = Split-Path $PSScriptRoot
if (-not $Mission) { $Mission = "$Hog\CHAOS.MSN" }
$name = [IO.Path]::GetFileNameWithoutExtension($Mission)
$games = @()
$roles = if ($Solo) { , 'solo' } else { 'host', 'join' }
foreach ($role in $roles) {
    $dir = "$root\build\test\$role"
    if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
    New-Item -ItemType Directory "$dir\missions" | Out-Null
    Copy-Item $Mission, ([IO.Path]::ChangeExtension($Mission, 'hog')) "$dir\missions"
    Copy-Item "$root\build\test\main\*.exe", "$root\build\test\main\*.dll" $dir
    $a = "-hogdir `"$Hog`" -window -nosound -nomusic -notitles -nojoystick -tracker_hostaddr 127.0.0.1 -portal_test $role -portal_mission `"$name`""
    if ($role -eq 'join') { $a += ' -udp_hostaddr 127.0.0.1 -udp_myport 42431'; Start-Sleep 4 }
    $games += Start-Process "$dir\d1x-redux.exe" -ArgumentList $a -WorkingDirectory $dir -WindowStyle Minimized -PassThru
}
$until = (Get-Date).AddSeconds($Seconds)
$last = if ($Solo) { 'solo done' } else { 'saw the other ship' }
while ((Get-Date) -lt $until -and -not ($games | Where-Object HasExited)) {
    Start-Sleep 2
    $log = "$root\build\test\$($roles[0])\ptest.txt"
    if ((Test-Path $log) -and (Select-String -Quiet $last $log)) { Start-Sleep 6; break }
}
foreach ($g in $games) { if ($g.HasExited) { "a game closed early, exit code $($g.ExitCode)" } else { Stop-Process $g } }
foreach ($role in $roles) { Select-String PTEST "$root\build\test\$role\ptest.txt" | ForEach-Object { $_.Line } }
