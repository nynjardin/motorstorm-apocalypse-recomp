# FPS measurement of the 1.06 build on one race (same phases and figures as race_perf.ps1, the disc build's).
#   -Track pont       "Un pont vers nulle part" (Good Herb), the reference race (default)
#   -Track therapie   "Therapie shopping" (Downtown): ~25 FPS in play, the circuit worked on since 2026-11-28
#   -Track c<N>       any other circuit: N DOWN presses under the first entry of the 1.06 list ("Le rock du bagne");
#                     c13 = pont, c11 = therapie. The log line that names the circuit is printed and marked.
# Launches the port (run.bat, PORT_V106=1), walks the menus to the circuit list (13 or 11 DOWN: a picture of the list is kept
# in E:\ms_perf\race_perf_shots), waits for the race presentation (window title draws > 500) and checks in the log
# which circuit was loaded (a wrong one is flagged in race_perf.txt), presses X (skips it), waits for the race, then
# samples the window-title FPS:
#   -IdleSeconds  on the start line (countdown + standing; 0 = none: R2 from the start, the bike
#                 leaves with the pack = the load of a real race, heavier than the empty track),
#   -DriveSeconds with R2 held (driving). The scripted bike crashes within ~15 s: the FPS peaks and the drop at the end
#                 of the phase are the crash camera and what follows (user, 2026-11-28), so read "scene" (seconds with
#                 >= 3500 draws) or "clean" (the seconds before the first crash, crash@<second>) and not the plain
#                 median / min / max. The per-second series is kept in E:\ms_perf\race_perf_shots\<date>_<label>_series.csv.
# After X the script waits for the race scene itself (title draws > 4500 three seconds in a row,
# at most -StartWait seconds) instead of a fixed time: at 20+ FPS the old fixed 75 s + 40 s let the
# opponents finish a lap before the bike moved. Drive begin is now ~60 s earlier than before
# 2026-11-23: read it in race_perf_marks.txt before choosing a PS3_FTRACE / PS3_SAMPLE_DELAY start.
# Every phase is marked in port\run.log ("[race_perf] <phase>"), so PERF=1 / FRAME_BUDGET lines can
# be split per phase afterwards. Prints a summary (median/mean title FPS per phase) and stops the game.
#   scripts\race_perf.ps1 -Label base -Env @{PERF='1'}
param(
    [hashtable]$Env = @{},
    [string]$Label = "run",
    [int]$IdleSeconds = 20,
    [int]$DriveSeconds = 60,
    [int]$StartWait = 90,      # after X: longest wait for the race scene (PSO compilation = black)
    [int]$PresentationSeconds = 10,   # sampled before X; longer = the fly-by is held, for a PS3_FTRACE window (its start moves by +-4 s from run to run)
    [string]$ShotDir = "",
    [string]$Track = 'pont',   # pont | therapie | c<N> (N DOWN presses under the first circuit of the list)
    [switch]$KeepRunning
)
$ErrorActionPreference = 'Stop'
# Circuits of the 1.06 "Course rapide" list, reached by DOWN presses under its first entry ("Le rock du bagne").
# Dir = the data folder the game asks for when it loads the circuit: its file is absent from the dump, so the log has
# "[fs] open FAIL '.../data/<Dir>/<Dir>.spvs'" (seen in the log of the user's run on therapie, 2026-11-28). Checked once the
# race presentation is up: a menu walk that went one entry astray cannot be told from the draw count alone.
$Presets = @{
    pont     = @{ Downs = 13; Dir = 'track_yerbabuena_v1' }   # "Un pont vers nulle part" (Good Herb; v2 = "Buena vista", the entry below)
    therapie = @{ Downs = 11; Dir = 'track_union_v3' }        # "Therapie shopping" (Downtown)
}
# A one-second sample with at least this many draws is the race scene (Therapie shopping 4700-8700, bridge 4200-5900); under it
# it is the crash camera (700-900), the respawn, a loading or a menu. The scripted bike (R2 held, no steering) crashes within ~15 s.
$SceneDraws = 3500
if ($Presets.ContainsKey($Track)) { $Downs = $Presets[$Track].Downs; $TrackDir = $Presets[$Track].Dir }
elseif ($Track -match '^c([0-9]+)$') { $Downs = [int]$Matches[1]; $TrackDir = '' }
else { throw "unknown -Track '$Track' (known: $($Presets.Keys -join ', '), c<N>)" }
$port = Join-Path $PSScriptRoot '..\port'
$log = Join-Path $port 'run106.log'
$pad = Join-Path $env:TEMP 'motorstorm_pad.txt'

function Write-Pad([string]$v) {
    for ($try = 0; ; $try++) {
        try { Set-Content -Path $pad -Value $v -NoNewline -ErrorAction Stop; break }
        catch { if ($try -ge 50) { throw }; Start-Sleep -Milliseconds 20 }
    }
}
function Get-Title {
    $p = Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
    if ($p) { $p.Refresh(); return $p.MainWindowTitle }
    return $null
}
function Parse-Title([string]$t) {
    if ($t -match 'FPS: ([0-9.]+) \| draws: ([0-9]+)') { return @([double]$Matches[1], [int]$Matches[2]) }
    return $null
}
$marks = Join-Path $port 'race_perf_marks.txt'
Set-Content -Path $marks -Value '' -NoNewline
function Mark([string]$what) {
    # run.log is held exclusively by the cmd redirect: marks go to their own file, with the log's
    # byte size at that moment (split the log per phase with it) and the time since the launch.
    $sz = (Get-Item $log -ErrorAction SilentlyContinue).Length
    $line = "{0} {1:N0}s {2}" -f $sz, ((Get-Date) - $script:launch).TotalSeconds, $what
    Add-Content -Path $marks -Value $line
    Write-Host "[race_perf] $line"
}
# The samples before the first crash of the scripted bike: from the first sample of the race scene (the first seconds can still
# be the countdown or a transition) up to the first sample below $minDraws again (crash camera). What follows (crash camera,
# respawn, the drive after it) is where the FPS peaks and the drop at the end of a run come from (user, 2026-11-28, watching
# the runs): the plain figures of a whole phase mix it all in.
function Get-CleanWindow($rows, [int]$minDraws) {
    $fps = @(); $started = $false; $crashAt = 0
    foreach ($row in $rows) {
        if ($row.Draws -ge $minDraws) { $started = $true; $fps += $row.Fps }
        elseif ($started) { $crashAt = $row.T; break }
    }
    return [pscustomobject]@{ Fps = $fps; CrashAt = $crashAt }
}
function Sample([string]$phase, [int]$seconds) {
    Mark "$phase begin"
    $vals = @(); $scene = @(); $rows = @()
    for ($i = 0; $i -lt $seconds; $i++) {
        Start-Sleep 1
        $r = Parse-Title (Get-Title)
        if ($r) {
            $vals += $r[0]; $script:lastDraws = $r[1]; if ($r[1] -ge $SceneDraws) { $scene += $r[0] }
            $rows += [pscustomobject]@{ T = $i + 1; Fps = $r[0]; Draws = $r[1] }
        }
        if ($ShotDir -and $i % 15 -eq 14 -and $i -lt $seconds - 1) {   # what the phase looked like
            & (Join-Path $PSScriptRoot 'screenshot.ps1') -Out (Join-Path $ShotDir "$SafeLabel-$phase-$($i + 1)s.png") | Out-Null
        }
    }
    Mark "$phase end"
    if ($ShotDir) { & (Join-Path $PSScriptRoot 'screenshot.ps1') -Out (Join-Path $ShotDir "$SafeLabel-$phase.png") | Out-Null }
    # The per-second series (phase,second,fps,draws; "$x" prints numbers with a point whatever the culture): the crash and what
    # follows show in it, the aggregates below cannot.
    if ($rows.Count) {
        try { Add-Content -Path $seriesFile -Value ($rows | ForEach-Object { "$phase,$($_.T),$($_.Fps),$($_.Draws)" }) }
        catch { Write-Warning "series not written: $_" }
    }
    $s = $vals | Sort-Object
    $med = if ($s.Count) { $s[[int][math]::Floor($s.Count / 2)] } else { 0 }
    $mean = if ($s.Count) { ($s | Measure-Object -Average).Average } else { 0 }
    # Samples of the full race scene only (>= $SceneDraws draws): the scripted bike crashes within ~15 s
    # (crash camera, 700-900 draws, 30+ FPS, respawn prompt), which flatters the plain figures.
    $sc = $scene | Sort-Object
    $scMed = if ($sc.Count) { $sc[[int][math]::Floor($sc.Count / 2)] } else { 0 }
    # Driving only: the figures before the first crash (Get-CleanWindow). Null for the other phases.
    $cleanMed = $null; $cleanN = $null; $crashAt = $null
    if ($phase -eq 'drive') {
        $w = Get-CleanWindow $rows $SceneDraws
        $cl = @($w.Fps | Sort-Object)
        $cleanN = $cl.Count
        $cleanMed = if ($cl.Count) { $cl[[int][math]::Floor($cl.Count / 2)] } else { 0 }
        $crashAt = $w.CrashAt
    }
    $min = if ($s.Count) { $s[0] } else { 0 }; $max = if ($s.Count) { $s[-1] } else { 0 }   # no readable title at all: 0, not an exception (pwsh 7)
    return [pscustomobject]@{ Phase = $phase; Median = $med; Mean = [math]::Round($mean, 2); Min = $min; Max = $max; N = $s.Count; Draws = $script:lastDraws; SceneMed = $scMed; SceneN = $sc.Count; CleanMed = $cleanMed; CleanN = $cleanN; CrashAt = $crashAt }
}

if ($ShotDir) { New-Item -ItemType Directory -Force $ShotDir | Out-Null }
$script:launch = Get-Date
$SafeLabel = $Label -replace '[\\/:*?"<>|]', '_'
# 1.06 variant of race_perf.ps1 (same phases and figures): launch + menu walk to the circuit of -Track
# ($Downs DOWN under the first circuit of the list, bike already chosen) instead of goto_race.ps1.
# Pictures that tell which race was measured (the menu walk sometimes lands on another entry, about one run in ten):
# the circuit list with its cursor on the chosen entry, and the start line.
$proof = 'E:\ms_perf\race_perf_shots'; New-Item -ItemType Directory -Force $proof | Out-Null
$stamp = Get-Date -Format 'yyyyMMdd_HHmm'
$seriesFile = Join-Path $proof ("{0}_{1}_series.csv" -f $stamp, $SafeLabel)   # one row per second and phase
Set-Content -Path $seriesFile -Value 'phase,second,fps,draws'
Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue | Stop-Process -Confirm:$false
Start-Sleep 3
Write-Pad ''
$env:PORT_V106 = '1'; $env:PAD_FILE = $pad; $env:PORT_GAME_LOG = 'LogicFullyActive'
foreach ($k in $Env.Keys) { Set-Item -Path "env:$k" -Value $Env[$k] }
Start-Process -FilePath cmd.exe -ArgumentList '/c', (Join-Path $port 'run.bat') -WindowStyle Minimized
foreach ($k in $Env.Keys) { Remove-Item -Path "env:$k" -ErrorAction SilentlyContinue }
Remove-Item Env:PORT_V106, Env:PORT_GAME_LOG -ErrorAction SilentlyContinue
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
# Menu walk, from the main menu (a press = "<mask> <frames> <seconds to wait after>"): DOWN = "Pour le fun", X, X = "Course rapide",
# DOWN x2 = the circuit entry, X = opens the circuit list (cursor on its first entry), $Downs x DOWN, [picture of the list],
# X = circuit chosen, UP x2 = "Depart", X.
function Send-Steps([string[]]$list) {
    foreach ($st in $list) {
        $pp = $st -split ' '
        Write-Pad ($pp[0] + ' ' + $pp[1]); Start-Sleep -Milliseconds 400; Write-Pad ''
        Start-Sleep -Seconds ([double]$pp[2])
    }
}
Send-Steps (@('0x0040 4 2','0x4000 8 6','0x4000 8 8','0x0040 4 2','0x0040 4 2','0x4000 8 4') + (@('0x0040 4 2') * $Downs))
& (Join-Path $PSScriptRoot 'screenshot.ps1') -Out (Join-Path $proof ("{0}_{1}_list.png" -f $stamp, $SafeLabel)) | Out-Null
Send-Steps @('0x4000 8 4','0x0010 4 2','0x0010 4 3','0x4000 8 1')
$t0 = Get-Date
# Race presentation: many draws for a few seconds in a row (loading screen ~7 draws).
$hits = 0; $sawLoading = $false
while ($hits -lt 3) {
    if (-not (Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue)) { throw 'game exited during loading' }
    if (((Get-Date) - $t0).TotalSeconds -gt 400) { throw 'race presentation not reached' }
    # A lost press of the menu walk leaves the game on a menu (2026-12-07: the vehicle list, 190 draws at 59 FPS):
    # no loading screen (a few draws) within 40 s of the last X = stop now, not after 400 s.
    if (-not $sawLoading -and ((Get-Date) - $t0).TotalSeconds -gt 40) {
        & (Join-Path $PSScriptRoot 'screenshot.ps1') -Out (Join-Path $proof ("{0}_{1}_menu_walk_failed.png" -f $stamp, $SafeLabel)) | Out-Null
        throw 'menu walk failed: no loading screen 40 s after the last X (picture *_menu_walk_failed.png); game left on its menu'
    }
    Start-Sleep 2
    $tt = Get-Title
    # Freeze rule: title (FPS) unchanged for 10 s = frozen. Stop at once, game left running for
    # scripts\host_stacks.py / host_locks.py (freeze_watch.ps1 captures them by itself).
    if ($tt -and $tt -eq $script:lastTitle) { $script:sameTitle++ } else { $script:sameTitle = 0; $script:lastTitle = $tt }
    if ($script:sameTitle -ge 5) { throw 'FROZEN during loading (title unchanged for 10 s); game left running' }
    $r = Parse-Title $tt
    if ($r -and $r[1] -lt 60) { $sawLoading = $true }
    if ($r -and $r[1] -gt 500) { $hits++ } else { $hits = 0 }
}
Mark ("presentation after {0:N0}s" -f ((Get-Date) - $t0).TotalSeconds)
# Which circuit was loaded: the last "data/track_<name>/" folder the log names (the "[fs] open FAIL" line of its absent .spvs).
# Flagged, not stopped: a wrong one is still worth its figures for the circuit it is (the id is in the summary line).
$m = Select-String -Path $log -Pattern 'data/(track_[a-z0-9_]+)/' -ErrorAction SilentlyContinue | Select-Object -Last 1
$loadedDir = if ($m) { $m.Matches[0].Groups[1].Value } else { '' }
$trackNote = ''
if ($TrackDir -and $loadedDir -ne $TrackDir) {
    $trackNote = ' [MAUVAISE COURSE: le journal nomme {0}, attendu {1}; run a jeter]' -f $(if ($loadedDir) { $loadedDir } else { 'aucun circuit' }), $TrackDir
    Write-Warning "wrong race: the log names '$loadedDir', expected '$TrackDir'. Discard this run."
}
Mark ("circuit {0}: the log names '{1}'{2}" -f $Track, $loadedDir, $(if ($TrackDir) { " (expected '$TrackDir')" } else { '' }))
$pres = Sample 'presentation' $PresentationSeconds
Write-Pad '0x4000 10'   # X: start
Mark 'X pressed'
$tx = Get-Date; $hits = 0
while ($hits -lt 3 -and ((Get-Date) - $tx).TotalSeconds -lt $StartWait) {
    Start-Sleep 1
    $r = Parse-Title (Get-Title)
    if ($r -and $r[1] -gt 4500) { $hits++ } else { $hits = 0 }
}
Mark ("race scene after {0:N0}s" -f ((Get-Date) - $tx).TotalSeconds)
$idle = if ($IdleSeconds -gt 0) { Sample 'idle' $IdleSeconds } else { $null }
# Always keep one picture of the start line: the scripted menu navigation sometimes lands on another
# race (one DOWN too many = "Buena vista" instead of the bridge), and nothing else tells.
& (Join-Path $PSScriptRoot 'screenshot.ps1') -Out (Join-Path $proof ("{0}_{1}.png" -f $stamp, $SafeLabel)) | Out-Null
Write-Pad ('0x0200 {0}' -f (($DriveSeconds + 10) * 30))   # R2 held
$drive = Sample 'drive' $DriveSeconds
Write-Pad ''
Mark 'done'
$res = @($pres, $idle, $drive) | Where-Object { $_ }
$res | Format-Table -AutoSize | Out-String | Write-Host
$sum = Join-Path $port 'race_perf.txt'
# The start line of the reference race draws 5280-5850 times a frame (more as the game gets faster): anything else is another race
# (scripted menu navigation went astray, about one run in ten) and the figures are worthless.
$wrong = $trackNote   # the log check made once the presentation was up
if ($Track -eq 'pont' -and $idle -and ($idle.Draws -lt 4500 -or $idle.Draws -gt 7000)) {
    $wrong += ' [MAUVAISE COURSE: {0} draws a l''arret, attendu ~5300; run a jeter]' -f $idle.Draws
    Write-Warning "wrong race: $($idle.Draws) draws on the start line (expected ~5300). Discard this run."
}
Add-Content -Path $sum -Value ("{0} {1} [{2}: {3}]{4}  " -f (Get-Date -Format 'yyyy-MM-dd HH:mm'), $Label, $Track, $(if ($loadedDir) { $loadedDir } else { '?' }), $wrong) -NoNewline
Add-Content -Path $sum -Value (($res | ForEach-Object {
    $t = "{0}: med {1} mean {2} ({3}-{4}, draws {5}; scene {6} n={7})" -f $_.Phase, $_.Median, $_.Mean, $_.Min, $_.Max, $_.Draws, $_.SceneMed, $_.SceneN
    # drive only: median over the seconds before the first crash, and when the crash came (none = the whole phase is race scene)
    if ($null -ne $_.CleanN) { $t += " clean {0} n={1} crash@{2}" -f $_.CleanMed, $_.CleanN, $(if ($_.CrashAt) { "$($_.CrashAt)s" } else { 'none' }) }
    $t
}) -join ' | ')
Write-Host "series: $seriesFile"
if (-not $KeepRunning) {
    Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue | Stop-Process -Confirm:$false
}
