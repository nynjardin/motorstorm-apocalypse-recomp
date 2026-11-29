# Precise A/B on the 1.06 build: 16 s of frame timeline (PS3_FTRACE 120:16) in the held race presentation, cap lifted, arms alternated.
# Per run: frames, frame median / mean, main-thread "running" and wait sites (ftrace_idle.py) into <Out>\summary.txt.
#   -Exes @{ A = '<exe>'; C = '<exe>' } -Order A,C,C,A -ArmEnv @{ C = @{ COH_FENCE = 'mfence' } }
# Each exe goes in its own folder as MotorStormApocalypse.exe (the scripts find the game by process name). ~3 min a run, leave
# the machine alone. Traces <Out>\<Tag>_<n>_<arm>.txt, game logs <Tag>_<n>_<arm>.log (-Env @{SPU_JOBSTATS='5'} etc.).
# TWO STATES on Therapie shopping (2026-11-29): about half of the runs (8 of 18) have dxtblendjob (34 jobs a frame, +3.5 ms): check every trace with
# scripts\ftrace_phases.py (column m231) and only compare runs of the same state; the frame median alone is not readable.
# Kill any stray race_perf_106.ps1 child first (a leftover one stops the game of the next run when its own phase ends).
param(
    [hashtable]$Exes,
    [string[]]$Order,
    [string]$Out = 'E:\ms_perf\ab_ft',
    [string]$Tag = 'ft',
    [string]$Track = 'therapie',
    [hashtable]$ArmEnv = @{},
    [hashtable]$Env = @{}
)
$ErrorActionPreference = 'Continue'
Set-Location I:\Projets\Recomp\MotorStorm
New-Item -ItemType Directory -Force $Out | Out-Null
$fi = 'I:\Projets\Recomp\MotorStorm\scripts\ftrace_idle.py'
$py = 'I:/Projets/Recomp/.venv/Scripts/python.exe'
$sum = Join-Path $Out "${Tag}_summary.txt"
Add-Content $sum ("started " + (Get-Date -Format 'yyyy-MM-dd HH:mm:ss') + " order: " + ($Order -join ' '))
$n = 0
foreach ($arm in $Order) {
    $n++
    for ($try = 1; $try -le 2; $try++) {
        while (Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue) { Start-Sleep -Seconds 5 }
        Start-Sleep -Seconds 12
        $tr = ("$Out\${Tag}_${n}_$arm.txt") -replace '\\', '/'
        if (Test-Path $tr) { Remove-Item $tr }
        $e = @{ GCM_SEMA_ACQUIRE = '0'; PS3_FTRACE = "120:16:$tr"; PORT_EXE = $Exes[$arm] } + $Env
        if ($ArmEnv[$arm]) { foreach ($k in $ArmEnv[$arm].Keys) { $e[$k] = $ArmEnv[$arm][$k] } }
        $err = $null
        try { & .\scripts\race_perf_106.ps1 -Track $Track -Label "${Tag}_${n}_$arm" -IdleSeconds 0 -DriveSeconds 3 -PresentationSeconds 35 -StartWait 300 -Env $e *> "$Out\${Tag}_${n}_${arm}_run.txt" } catch { $err = $_.Exception.Message }
        Copy-Item I:\Projets\Recomp\MotorStorm\port\run106.log "$Out\${Tag}_${n}_${arm}.log" -ErrorAction SilentlyContinue
        if (-not $err -and (Test-Path $tr)) {
            $r = & $py $fi $tr 2>&1 | Select-Object -First 14 | Where-Object { $_ -match '^frames:|^  running|^  usleep|^  syscall' }
            Add-Content $sum ("== $n $arm try $try " + (Get-Date -Format 'HH:mm:ss'))
            Add-Content $sum ($r -join "`n")
            break
        }
        Add-Content $sum ("== $n $arm try $try FAILED: $err (trace exists: " + (Test-Path $tr) + ")")
        Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    }
}
Add-Content $sum ("finished " + (Get-Date -Format 'HH:mm:ss'))
