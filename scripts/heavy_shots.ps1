# Pictures of the heaviest shots of a circuit's presentation (2026-12-09: the draw table of the backend was full there).
# Launches race_perf_106 (presentation held -Pres seconds, 5120x1440 quality max, cap on) in a second PowerShell, reads the
# window title every 0.4 s and takes a screenshot (screenshot.ps1) whenever the title's draw count is >= -MinDraws, at most
# -Max pictures, never two within -Gap seconds; plus one picture every 10 s whatever the count (files n_*.png).
#   heavy_shots.ps1 -Track c24 -Out <dir> [-ExeDir <dir>] [-MinDraws 16000] [-Pres 50] [-Env @{..}]
# Output: <Out>\h_<seconds since the presentation began>_<draws>.png, n_*.png, titles.txt (every title read).
param([string]$Track = 'c24', [string]$Out = 'E:\ms_perf\scratch\heavy_shots', [string]$ExeDir = '', [int]$MinDraws = 16000,
      [int]$Pres = 50, [int]$Max = 8, [double]$Gap = 1.5, [hashtable]$Env = @{})
$root = 'I:\Projets\Recomp\MotorStorm'
New-Item -ItemType Directory -Force $Out | Out-Null
if (Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue) { throw 'the game is already running' }
$e = @{ PORT_RES = '5120x1440'; PORT_QUALITY = 'max' }
foreach ($k in $Env.Keys) { $e[$k] = $Env[$k] }
if ($ExeDir) { $e['PORT_EXE'] = "$ExeDir\MotorStormApocalypse.exe" }
$envText = ($e.Keys | ForEach-Object { "'$_'='$($e[$_])'" }) -join ';'
$cmd = "& '$root\scripts\race_perf_106.ps1' -Track $Track -Label shots -PresentationSeconds $Pres -IdleSeconds 0 -DriveSeconds 3 -StartWait 300 -Env @{$envText} *> '$Out\run.txt'"
$p = Start-Process pwsh -ArgumentList '-NoProfile', '-Command', $cmd -PassThru -WindowStyle Hidden
$n = 0; $last = [datetime]::MinValue; $lastN = [datetime]::MinValue; $t0 = $null
while (-not $p.HasExited) {
    Start-Sleep -Milliseconds 400
    $g = Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
    if (-not $g) { continue }
    $title = $g.MainWindowTitle
    if ($title -notmatch 'draws: (\d+)') { continue }
    $d = [int]$Matches[1]
    if (-not (Select-String -Path "$Out\run.txt" -Pattern 'presentation begin' -Quiet -ErrorAction SilentlyContinue)) { continue }
    if (Select-String -Path "$Out\run.txt" -Pattern 'presentation end' -Quiet -ErrorAction SilentlyContinue) { continue }
    $now = Get-Date
    if (-not $t0) { $t0 = $now }
    $s = [int]($now - $t0).TotalSeconds
    Add-Content "$Out\titles.txt" ("{0,4} s  {1}" -f $s, $title)
    if ($d -ge $MinDraws -and $n -lt $Max -and ($now - $last).TotalSeconds -ge $Gap) {
        & "$root\scripts\screenshot.ps1" -Out ("$Out\h_{0:000}_{1}.png" -f $s, $d) | Out-Null
        $n++; $last = Get-Date
    } elseif (($now - $lastN).TotalSeconds -ge 10) {
        & "$root\scripts\screenshot.ps1" -Out ("$Out\n_{0:000}_{1}.png" -f $s, $d) | Out-Null
        $lastN = Get-Date
    }
}
"$n heavy pictures in $Out"
