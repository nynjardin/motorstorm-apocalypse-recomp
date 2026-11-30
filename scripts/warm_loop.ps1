# Launch-crash hunt: start the 1.06 game N times, wait for the end of the launch-time pipeline warm-up
# ("[pso-warm] ... pipelines ready"), stop it, count the launches that died before. Arms alternate:
# F = default (drain fast path on), S = SPU_DRAIN_FAST=0.
param([int]$Trials = 40, [string]$Out = 'E:\ms_perf\crash\drainfast_1130\loop', [string[]]$Arms = @('F', 'S'), [int]$After = 3)
$ErrorActionPreference = 'Continue'
$port = 'I:\Projets\Recomp\MotorStorm\port'
$log = Join-Path $port 'run106.log'
New-Item -ItemType Directory -Force $Out | Out-Null
$sum = Join-Path $Out 'loop.txt'
Add-Content $sum ("started " + (Get-Date -Format 'HH:mm:ss') + " trials $Trials arms " + ($Arms -join ','))
for ($n = 1; $n -le $Trials; $n++) {
    $arm = $Arms[($n - 1) % $Arms.Count]
    while (Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue) { Start-Sleep -Seconds 1 }
    Start-Sleep -Seconds 3
    if (Test-Path $log) { Remove-Item $log -ErrorAction SilentlyContinue }
    $env:PORT_V106 = '1'
    if ($arm -eq 'S') { $env:SPU_DRAIN_FAST = '0' } else { Remove-Item Env:SPU_DRAIN_FAST -ErrorAction SilentlyContinue }
    $t0 = Get-Date
    Start-Process -FilePath cmd.exe -ArgumentList '/c', (Join-Path $port 'run.bat') -WindowStyle Minimized
    Remove-Item Env:PORT_V106, Env:SPU_DRAIN_FAST -ErrorAction SilentlyContinue
    $state = 'timeout'; $ready = ''; $seen = $false
    while (((Get-Date) - $t0).TotalSeconds -lt 120) {
        Start-Sleep -Milliseconds 500
        $p = Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue
        if ($p) { $seen = $true }
        $m = $null
        if (Test-Path $log) { $m = Select-String -Path $log -Pattern 'pipelines ready in ([0-9.]+) s' -ErrorAction SilentlyContinue | Select-Object -First 1 }
        if ($m) { $state = 'ok'; $ready = $m.Matches[0].Groups[1].Value; break }
        if ($seen -and -not $p) { $state = 'DIED'; break }
    }
    $dt = [math]::Round(((Get-Date) - $t0).TotalSeconds, 1)
    if ($state -eq 'ok') {
        Start-Sleep -Seconds $After
        if (-not (Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue)) { $state = 'DIED-after' }
    }
    if ($state -ne 'ok') { Copy-Item $log (Join-Path $Out ("trial_${n}_${arm}_$state.log")) -ErrorAction SilentlyContinue }
    Add-Content $sum ("{0,3} {1} {2,-10} t={3,5} s  warm={4}" -f $n, $arm, $state, $dt, $ready)
    Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue | Stop-Process -Force -Confirm:$false -ErrorAction SilentlyContinue
}
Add-Content $sum ("finished " + (Get-Date -Format 'HH:mm:ss'))
Get-Content $sum
