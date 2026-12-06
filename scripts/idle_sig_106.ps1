# 1.06 variant of idle_sig.ps1: the SAME STILL view in every run (the bike left on the starting grid, no throttle, until the pack is
# gone) of a circuit of the 1.06 build, with what the title draws there (DRAW_SIG, toolkit patch #47) and a screenshot, to compare two
# settings object by object: an object one setting draws and the other does not is a visibility / LOD / occlusion difference, with no
# camera or traffic noise. This is what found the Quai popping on the disc build (patch #48, docs/debugging.md "DRAW_SIG").
#   scripts\idle_sig_106.ps1 -Label base [-Track therapie|pont|c<N>] [-Env @{PORT_JOBMODS_EXCLUDE='221'}] [-Frames 800]
# Menu walk and circuit check = race_perf_106.ps1 (Downs presses under the first entry of the 1.06 list). Results: E:\ms_perf\idlesig\<label>.bin
# / .png / .tick / .log. Compare: python scripts\drawsig_static.py a.bin --from-tick (cat a.tick) --cmp b.bin --cmp-tick (cat b.tick)
# A setting that needs another exe: -Env @{PORT_EXE='E:\...\MotorStormApocalypse.exe'}.
param(
    [string]$Label = 'base',
    [string]$Track = 'therapie',
    [hashtable]$Env = @{},
    [int]$Frames = 800
)
$ErrorActionPreference = 'Stop'
$Presets = @{
    pont     = @{ Downs = 13; Dir = 'track_yerbabuena_v1' }
    therapie = @{ Downs = 11; Dir = 'track_union_v3' }
}
if ($Presets.ContainsKey($Track)) { $Downs = $Presets[$Track].Downs; $TrackDir = $Presets[$Track].Dir }
elseif ($Track -match '^c([0-9]+)$') { $Downs = [int]$Matches[1]; $TrackDir = '' }
else { throw "unknown -Track '$Track'" }
$port = Join-Path $PSScriptRoot '..\port'
$log = Join-Path $port 'run106.log'
$pad = Join-Path $env:TEMP 'motorstorm_pad.txt'
$dir = 'E:\ms_perf\idlesig'
New-Item -ItemType Directory -Force $dir | Out-Null
$bin = Join-Path $dir "$Label.bin"
function Write-Pad([string]$v) {
    for ($try = 0; ; $try++) {
        try { Set-Content -Path $pad -Value $v -NoNewline -ErrorAction Stop; break }
        catch { if ($try -ge 50) { throw }; Start-Sleep -Milliseconds 20 }
    }
}
function Get-Title {
    $p = Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
    if ($p) { $p.Refresh(); return $p.MainWindowTitle }
    return ''
}
function Send-Steps([string[]]$list) {
    foreach ($st in $list) {
        $pp = $st -split ' '
        Write-Pad ($pp[0] + ' ' + $pp[1]); Start-Sleep -Milliseconds 400; Write-Pad ''
        Start-Sleep -Seconds ([double]$pp[2])
    }
}
Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue | Stop-Process -Confirm:$false
Start-Sleep 3
Write-Pad ''
$e = @{} + $Env
$e['DRAW_SIG'] = $bin
$e['DRAW_SIG_FRAMES'] = '6000'
$env:PORT_V106 = '1'; $env:PAD_FILE = $pad; $env:PORT_GAME_LOG = 'LogicFullyActive'
foreach ($k in $e.Keys) { Set-Item -Path "env:$k" -Value $e[$k] }
Start-Process -FilePath cmd.exe -ArgumentList '/c', (Join-Path $port 'run.bat') -WindowStyle Minimized
foreach ($k in $e.Keys) { Remove-Item -Path "env:$k" -ErrorAction SilentlyContinue }
Remove-Item Env:PORT_V106, Env:PAD_FILE, Env:PORT_GAME_LOG -ErrorAction SilentlyContinue
$tl = Get-Date; $nStart = 0
while (((Get-Date) - $tl).TotalSeconds -lt 240) {
    Start-Sleep -Seconds 2
    if ((Test-Path $log) -and (Select-String -Path $log -Pattern 'LogicFullyActive \[AnnouncementDisplayLogic\]' -Quiet -ErrorAction SilentlyContinue)) { break }
    if ($nStart -ge 60) { continue }
    $nStart++
    Write-Pad '0x0008 4'; Start-Sleep -Milliseconds 300; Write-Pad ''
}
Start-Sleep 6
$null = & (Join-Path $PSScriptRoot 'v106_to_main_menu.ps1') -Pad $pad   # X on the After Party page only if it came
Start-Sleep 2
Send-Steps (@('0x0040 4 2','0x4000 8 6','0x4000 8 8','0x0040 4 2','0x0040 4 2','0x4000 8 4') + (@('0x0040 4 2') * $Downs))
Send-Steps @('0x4000 8 4','0x0010 4 2','0x0010 4 3','0x4000 8 1')
$t0 = Get-Date; $hits = 0
while ($hits -lt 3) {      # race presentation: many draws a few seconds in a row
    if (-not (Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue)) { throw 'game exited during loading' }
    if (((Get-Date) - $t0).TotalSeconds -gt 600) { throw 'race presentation not reached' }
    Start-Sleep 2
    if ((Get-Title) -match 'draws: ([0-9]+)' -and [int]$Matches[1] -gt 500) { $hits++ } else { $hits = 0 }
}
$m = Select-String -Path $log -Pattern 'data/(track_[a-z0-9_]+)/' -ErrorAction SilentlyContinue | Select-Object -Last 1
$loadedDir = if ($m) { $m.Matches[0].Groups[1].Value } else { '' }
if ($TrackDir -and $loadedDir -ne $TrackDir) { Write-Warning "wrong race: the log names '$loadedDir', expected '$TrackDir'. Discard this run." }
Start-Sleep 3
Write-Pad '0x4000 10'       # X: start, then nothing: the bike stays on the grid
# Wait in GAME frames (title "| f N"), not seconds: a slow setting runs the race in slow motion.
function Get-Frame { if ((Get-Title) -match '\| f ([0-9]+)') { return [long]$Matches[1] } return -1 }
$f0 = Get-Frame; $last = ''; $same = 0; $fps = @(); $w0 = Get-Date
while ($true) {
    Start-Sleep 1
    $t = Get-Title
    if ($t -eq $last) { $same++ } else { $same = 0; $last = $t }
    if ($same -ge 10) { throw "FROZEN (title unchanged for 10 s): $t ; game left running" }
    $f = Get-Frame
    if ($f0 -lt 0) { $f0 = $f }
    if ($f -ge 0 -and ($f - $f0) -ge $Frames) { break }
    if (((Get-Date) - $w0).TotalSeconds -gt 900) { throw 'still window not reached in 900 s' }
}
$tick = [Environment]::TickCount64
Set-Content (Join-Path $dir "$Label.tick") $tick
Start-Sleep 2
& (Join-Path $PSScriptRoot 'screenshot.ps1') -Out (Join-Path $dir "$Label.png") | Out-Null
for ($s = 0; $s -lt 4; $s++) { Start-Sleep 1; if ((Get-Title) -match 'FPS: ([0-9.]+)') { $fps += [double]$Matches[1] } }
Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue | Stop-Process -Confirm:$false
Start-Sleep 3
Copy-Item $log (Join-Path $dir "$Label.log") -Force
Write-Host ("[idle_sig_106] {0} ({1}, circuit '{2}') FPS {3}" -f $Label, $Track, $loadedDir, ($fps -join ' '))
python (Join-Path $PSScriptRoot 'drawsig_static.py') $bin --from-tick $tick 2>&1 | Write-Host
