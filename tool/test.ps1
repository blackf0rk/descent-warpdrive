# Two games on this PC that fly through portals by themselves (warpdrive/portaltest.c). Build first: tool\build.ps1 -Test
# -Mission: the .msn file to fly in (its .hog beside it), Chaos if none is given.
# -D2: Descent 2 (build that first too: tool\build.ps1 -Test -D2). Its folders are in build\d2\test.
# -Show: one game that takes pictures of portals instead, into build\test\show\screenshots.
# -Shots: one game that fires every weapon at portals.
# -Keys: one game that binds portal keys on the controls screens and presses them; pictures in build\test\keys\screenshots.
# -Fire: one game that fires five portals, one at a time, to listen to with -Sound.
# -Quick: two games, but straight to one shooting the other through a portal.
# -Rules: two games for each of these, all at once, that check what a host's portal options do: 16 is as they are for a new
#  player, and see PORTALS_ in warpdrive\portal.h for the rest. Pictures in build\test\join-<number>\screenshots.
# -Pics: one game that takes pictures for the readme, into build\test\pics\screenshots. -Film: runs of them, for the moving one.
# -Hum: one game that sits by an open portal, then further off, to listen to with -Sound.
# -Sound: what each game would have played goes to sound.raw beside it (44100 Hz, 16 bit, stereo).
# Prints what they found; any line with FAIL in it is one. They run on a desktop that's never
# shown (hidden.ps1), so they leave the mouse, keyboard and focus alone.
param([switch]$D2, [string]$Hog, [string]$Mission, [switch]$Solo, [switch]$Show, [switch]$Shots, [switch]$Fire, [switch]$Keys, [switch]$Hum, [switch]$Pics, [switch]$Film, [switch]$Sound, [switch]$Quick, [int[]]$Rules, [int]$Seconds = 240)
$root = Split-Path $PSScriptRoot
$test = if ($D2) { "$root\build\d2\test" } else { "$root\build\test" }
$exe = if ($D2) { 'd2x-redux.exe' } else { 'd1x-redux.exe' }
if (-not $Hog) { $Hog = 'C:\Program Files\GOG Galaxy\Games\Descent' + $(if ($D2) { ' 2' }) }
. "$PSScriptRoot\hidden.ps1"
if (-not $Mission) { $Mission = if ($D2) { "$Hog\MISSIONS\D2CHAOS.MN2" } else { "$Hog\CHAOS.MSN" } }
$name = [IO.Path]::GetFileNameWithoutExtension($Mission)
$games = @()
if ($Rules) {
    $env:PORTAL_TEST_RULES = '1'
    $port = if ($D2) { 42600 } else { 42500 }
    foreach ($role in 'host', 'join') {
        foreach ($r in $Rules) {
            $dir = "$test\$role-$r"
            if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
            New-Item -ItemType Directory "$dir\missions" | Out-Null
            Copy-Item $Mission, ([IO.Path]::ChangeExtension($Mission, 'hog')) "$dir\missions"
            Copy-Item "$test\main\*.exe", "$test\main\*.dll" $dir
            $a = "-hogdir `"$Hog`" -window -nosound -nomusic -notitles -nojoystick -nomouse -tracker_hostaddr 127.0.0.1 -portal_test $role -portal_mission `"$name`""
            if ($Sound) { $a = $a -replace ' -nosound', ''; $env:SDL_AUDIODRIVER = 'disk'; $env:SDL_DISKAUDIODELAY = '46'; $env:SDL_DISKAUDIOFILE = "$dir\sound.raw" }
            if ($role -eq 'host') { $a += " -udp_myport $($port + $r * 2)"; Set-Content "$dir\pthost.ngp" "PortalRules=$r" }
            else { $a += " -udp_hostaddr 127.0.0.1 -udp_hostport $($port + $r * 2) -udp_myport $($port + $r * 2 + 1)" }
            $games += Start-Hidden "$dir\$exe" $a $dir
        }
        Start-Sleep 4
    }
    $env:PORTAL_TEST_RULES = $null
    $logs = $Rules | ForEach-Object { "$test\host-$_\ptest.txt", "$test\join-$_\ptest.txt" }
    $until = (Get-Date).AddSeconds([Math]::Min($Seconds, 170))
    while ((Get-Date) -lt $until -and @($logs | Where-Object { (Test-Path $_) -and (Select-String -Quiet 'rules done' $_) }).Count -lt $logs.Count) { Start-Sleep 1 }
    foreach ($g in $games) { if ($g.HasExited) { "FAIL a game closed early, exit code $($g.ExitCode)" } else { Stop-Process $g } }
    foreach ($l in $logs) {
        if (-not (Test-Path $l) -or -not (Select-String -Quiet 'rules done' $l)) { "FAIL never finished: $l" }
        if (Test-Path $l) { Select-String 'PTEST (ok|FAIL|note a|rules)|FAIL' $l | ForEach-Object { "$(Split-Path -Leaf (Split-Path $l)): $($_.Line)" } }
    }
    exit
}
$roles = @(if ($Show) { , 'show' } elseif ($Shots) { , 'shots' } elseif ($Fire) { , 'fire' } elseif ($Keys) { , 'keys' } elseif ($Hum) { , 'hum' } elseif ($Pics) { , 'pics' } elseif ($Film) { , 'film' } elseif ($Solo) { , 'solo' } else { 'host', 'join' })
foreach ($role in $roles) {
    $dir = "$test\$role"
    if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
    New-Item -ItemType Directory "$dir\missions" | Out-Null
    Copy-Item $Mission, ([IO.Path]::ChangeExtension($Mission, 'hog')) "$dir\missions"
    Copy-Item "$test\main\*.exe", "$test\main\*.dll" $dir
    $a = "-hogdir `"$Hog`" -window -nosound -nomusic -notitles -nojoystick -nomouse -tracker_hostaddr 127.0.0.1 -portal_test $role -portal_mission `"$name`""
    if ($Sound) { $a = $a -replace ' -nosound', ''; $env:SDL_AUDIODRIVER = 'disk'; $env:SDL_DISKAUDIODELAY = '46'; $env:SDL_DISKAUDIOFILE = "$dir\sound.raw" }
    if ($Quick) { $a += ' -portal_quick' }
    if ($Pics -or $Film) { Set-Content "$dir\descent.cfg" "ResolutionX=1280`nResolutionY=800`nAspectX=5`nAspectY=8`nWindowMode=1" }
    if ($role -eq 'join') { $a += ' -udp_hostaddr 127.0.0.1 -udp_myport 42431'; Start-Sleep 4 }
    $games += Start-Hidden "$dir\$exe" $a $dir
}
$until = (Get-Date).AddSeconds($Seconds)
$last = if ($Solo -or $Show -or $Shots -or $Fire -or $Keys -or $Hum -or $Pics -or $Film) { 'solo done' } else { 'saw the other ship' }
while ((Get-Date) -lt $until -and -not ($games | Where-Object HasExited)) {
    Start-Sleep 2
    $log = "$test\$($roles[0])\ptest.txt"
    if ((Test-Path $log) -and (Select-String -Quiet $last $log)) { Start-Sleep 6; break }
}
foreach ($g in $games) { if ($g.HasExited) { "a game closed early, exit code $($g.ExitCode)" } else { Stop-Process $g } }
foreach ($role in $roles) { Select-String PTEST "$test\$role\ptest.txt" | ForEach-Object { $_.Line } }
