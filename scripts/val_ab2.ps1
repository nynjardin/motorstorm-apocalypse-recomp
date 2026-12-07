# 2026-12-08 night: alternating runs of several set-ups on several circuits, 30 FPS cap ON (what the player gets), 5120x1440
# quality max. One race_perf_106 run per item of -Seq ("<who>:<track>"), who = a key of -Who:
#   val_ab2.ps1 -Seq 'B:c33','S:c33' -Who @{ B = 'E:\ms_perf\exe\prio_1208'; S = 'E:\ms_perf\exe\envcache_1208|SPURS_NSPUS=6;TEX_CSUM_THREADS=3' }
# Value of -Who = <exe dir>[|NAME=value;NAME=value...]. -Uncapped adds GCM_SEMA_ACQUIRE=0.
# Output: <Out>\run_<n>_<who>_<track>.txt (the phase table), log_<n>_<who>_<track>.log; series in E:\ms_perf\race_perf_shots
# (*_v2_<n>_<who>_<track>_series.csv). Summary: val_ab2_sum.py <Out>.
param([string[]]$Seq, [hashtable]$Who, [string]$Out = 'E:\ms_perf\scratch\val_ab2', [int]$Pres = 30, [int]$Drive = 30, [switch]$Uncapped)
$root = 'I:\Projets\Recomp\MotorStorm'
Set-Location $root
New-Item -ItemType Directory -Force $Out | Out-Null
$n = 0
foreach ($s in $Seq) {
    $n++
    $w, $t = $s -split ':', 2          # not $who: PowerShell names are case-insensitive, it would be the -Who table
    $spec = $Who[$w] -split '\|', 2
    while (Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue) { Start-Sleep -Seconds 5 }
    Start-Sleep -Seconds 10
    $envs = @{ PORT_RES = '5120x1440'; PORT_QUALITY = 'max'; PORT_EXE = ($spec[0] + '\MotorStormApocalypse.exe') }
    if ($Uncapped) { $envs['GCM_SEMA_ACQUIRE'] = '0' }
    if ($spec.Count -gt 1 -and $spec[1]) { foreach ($kv in ($spec[1] -split ';')) { $k, $v = $kv -split '=', 2; $envs[$k] = $v } }
    $txt = "$Out\run_${n}_${w}_$t.txt"
    for ($attempt = 1; $attempt -le 3; $attempt++) {
        $failed = $null
        try { & "$root\scripts\race_perf_106.ps1" -Track $t -Label "v2_${n}_${w}_$t" -PresentationSeconds $Pres -IdleSeconds 0 -DriveSeconds $Drive -StartWait 300 -Env $envs *> $txt }
        catch { $failed = $_.Exception.Message; Add-Content $txt ("FAILED (attempt $attempt): " + $failed) }
        if (-not $failed -or $failed -notmatch 'menu walk failed') { break }
        Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
        Start-Sleep -Seconds 10
    }
    Copy-Item "$root\port\run106.log" "$Out\log_${n}_${w}_$t.log" -ErrorAction SilentlyContinue
    Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
}
"done " + (Get-Date -Format 'HH:mm:ss') | Add-Content "$Out\done.txt"
