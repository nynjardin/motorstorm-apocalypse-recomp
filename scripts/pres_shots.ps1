# A series of screenshots of a race presentation, to compare two set-ups picture by picture (2026-12-08).
# Run it WHILE a race_perf_106.ps1 run is on its way to the race (started in the background): it waits for that run's
# "presentation begin" mark (port\race_perf_marks.txt), then takes -Count screenshots, one every -Every seconds, named by
# the seconds since the mark and the frame number of the window title (the fly-by is a loop on the game's clock: with the
# 30 FPS cap on, two runs show the same view at the same second, within a second or so).
#   pres_shots.ps1 -Out E:\ms_perf\scratch\shots_a [-Count 14] [-Every 3] [-WaitSeconds 300]
param([string]$Out, [int]$Count = 14, [int]$Every = 3, [string]$Log = 'I:\Projets\Recomp\MotorStorm\port\race_perf_marks.txt', [int]$WaitSeconds = 300)
New-Item -ItemType Directory -Force $Out | Out-Null
$t0 = Get-Date
$seen = $false
while (((Get-Date) - $t0).TotalSeconds -lt $WaitSeconds) {
    if ((Test-Path $Log) -and (Get-Item $Log).LastWriteTime -gt $t0.AddSeconds(-5)) {
        try {
            $fs = [System.IO.File]::Open($Log, 'Open', 'Read', 'ReadWrite')
            $sr = New-Object System.IO.StreamReader($fs)
            $txt = $sr.ReadToEnd(); $sr.Close(); $fs.Close()
            if ($txt -match 'presentation begin') { $seen = $true; break }
        } catch { }
    }
    Start-Sleep -Milliseconds 500
}
if (-not $seen) { "no 'presentation begin' mark in $Log after $WaitSeconds s"; exit 1 }
$m = Get-Date
for ($i = 0; $i -lt $Count; $i++) {
    $at = $m.AddSeconds($i * $Every)
    $left = ($at - (Get-Date)).TotalMilliseconds
    if ($left -gt 0) { Start-Sleep -Milliseconds ([int]$left) }
    $p = Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
    if (-not $p) { "the game is gone"; break }
    $f = if ($p.MainWindowTitle -match 'f (\d+)') { $Matches[1] } else { 'x' }
    $name = "{0:D2}s_f{1}.png" -f ($i * $Every), $f
    & (Join-Path $PSScriptRoot 'screenshot.ps1') -Out (Join-Path $Out $name) | Out-Null
    $name
}
