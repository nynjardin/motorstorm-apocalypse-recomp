# deployed_boot.ps1: does the exe just deployed in the player's game folder start from there?
#   scripts\deployed_boot.ps1 -Out <dir> [-Seconds 45] [-Expect '<regex>','<regex>']
# Starts <game>\MotorStormApocalypse.exe as the launcher would (no variable of ours: the exe's own defaults,
# port\portable.cpp, and the player's Save\settings.ini), waits -Seconds, takes a capture of the window
# (<Out>\boot.png), keeps the log of that boot (<Out>\boot_run.log), stops the game, then puts the player's
# Save\run.log and Save\run.prev.log back as they were (the exe rotates them at each start).
# Prints the window title and the log lines matching -Expect (default: the lines of the defaults of 2026-12-08).
param([string]$Out = 'E:\ms_perf\scratch\deployed_boot', [int]$Seconds = 45,
      [string[]]$Expect = @('\[rj-split\] lists', 'PORT_FIFO_WAIT='),
      [string]$GameDir = 'F:\Jeux\PS3\MotorStorm - Apocalypse (Europe) (En,Fr,De,Es,It,Nl,Pt,Sv,No,Da,Fi,Ko,Pl,Ru) (v02.00)')
$ErrorActionPreference = 'Stop'
if (Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue) { throw 'a game is already running' }
New-Item -ItemType Directory -Force $Out | Out-Null
$save = Join-Path $GameDir 'Save'
$keep = Join-Path $Out 'player_logs'
New-Item -ItemType Directory -Force $keep | Out-Null
foreach ($f in 'run.log', 'run.prev.log') {
    $p = Join-Path $save $f
    if (Test-Path -LiteralPath $p) { Copy-Item -LiteralPath $p (Join-Path $keep $f) -Force }
}
$proc = Start-Process -FilePath (Join-Path $GameDir 'MotorStormApocalypse.exe') -WorkingDirectory $GameDir -PassThru
try {
    $t0 = Get-Date; $title = ''; $last = ''; $same = 0
    while (((Get-Date) - $t0).TotalSeconds -lt $Seconds) {
        Start-Sleep -Seconds 5
        $w = Get-Process -Id $proc.Id -ErrorAction SilentlyContinue
        if (-not $w) { 'the game ended by itself after ' + [int]((Get-Date) - $t0).TotalSeconds + ' s'; break }
        $title = $w.MainWindowTitle
        if ($title -and $title -eq $last) { $same++ } else { $same = 0 }
        $last = $title
        ('{0,3} s  {1}' -f [int]((Get-Date) - $t0).TotalSeconds, $title)
    }
    if (Get-Process -Id $proc.Id -ErrorAction SilentlyContinue) {
        & (Join-Path $PSScriptRoot 'screenshot.ps1') -Out (Join-Path $Out 'boot.png') | Out-Null
        if ($same -ge 2) { 'WARNING: the title did not change over the last ' + (5 * $same) + ' s' }
    }
}
finally {
    Get-Process -Id $proc.Id -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Seconds 4
    $log = Join-Path $save 'run.log'
    if (Test-Path -LiteralPath $log) { Copy-Item -LiteralPath $log (Join-Path $Out 'boot_run.log') -Force }
    foreach ($f in 'run.log', 'run.prev.log') {
        $k = Join-Path $keep $f
        if (Test-Path $k) { Copy-Item $k (Join-Path $save $f) -Force }
    }
}
$b = Join-Path $Out 'boot_run.log'
if (Test-Path $b) {
    foreach ($e in $Expect) {
        $m = Select-String -Path $b -Pattern $e | Select-Object -First 1
        if ($m) { 'log: ' + $m.Line } else { 'log: NOTHING matches ' + $e }
    }
    $bad = @(Select-String -Path $b -Pattern '\[CRASH\]|STUCK|HOTREAD|\[stall\] no frame')
    'trouble lines: ' + $bad.Count
}
