# What bounds the frame in the heaviest scenes left under 30 FPS at 5120x1440 quality max (2026-12-08): c20 (Interstate v4,
# presentation, 13 000-15 000 draws) and c33 (Haight v3). One race_perf_106 run per config, the presentation held -Pres seconds,
# cap lifted (GCM_SEMA_ACQUIRE=0), PERF=1, a frame trace of -FtLen seconds from -FtStart (game time; the trace file is written when
# its window ends: that stalls the game for 1-3 s, so the window must end before the presentation does and nothing after it counts).
#   heavy_ft.ps1 -Track c20 -FtStart 128 -FtLen 50 -Configs 'base','csum3:TEX_CSUM_THREADS=3' [-Out <dir>] [-ExeDir <dir>]
# The start of the drive on c33 (16 000 draws): -Track c33 -Pres 10 -Drive 35 -FtStart 176 -FtLen 30 (the presentation begins ~167 s after
# the launch there, 136 s on c20; the drive ~4 s after the presentation ends).
# Config = <label>[:<NAME=value>;<NAME=value>...]. Output: <Out>\ft_<n>_<label>.txt, log_*, marks_*, run_*; the per-second series
# is in E:\ms_perf\race_perf_shots\*_hv_<n>_<label>_series.csv.
param([string[]]$Configs = @('base'), [string]$Track = 'c20', [int]$FtStart = 128, [int]$FtLen = 50, [int]$Pres = 60, [int]$Drive = 15,
      [string]$Out = 'E:\ms_perf\scratch\heavy', [string]$ExeDir = '')
$root = 'I:\Projets\Recomp\MotorStorm'
Set-Location $root
New-Item -ItemType Directory -Force $Out | Out-Null
$n = 0
foreach ($c0 in $Configs) {
    $n++
    $parts = $c0 -split ':', 2
    $label = "{0}_{1}" -f $n, $parts[0]
    while (Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue) { Start-Sleep -Seconds 5 }
    Start-Sleep -Seconds 10
    $tr = ("$Out\ft_$label.txt") -replace '\\', '/'
    if (Test-Path $tr) { Remove-Item $tr }
    $envs = @{ GCM_SEMA_ACQUIRE = '0'; PERF = '1'; PORT_RES = '5120x1440'; PORT_QUALITY = 'max';
               PS3_FTRACE = "${FtStart}:${FtLen}:$tr"; PS3_FTRACE_CAP = '12000000' }
    if ($ExeDir) { $envs['PORT_EXE'] = "$ExeDir\MotorStormApocalypse.exe" }      # else the exe of run.bat (the last build)
    if ($parts.Count -gt 1 -and $parts[1]) { foreach ($kv in ($parts[1] -split ';')) { $k, $v = $kv -split '=', 2; $envs[$k] = $v } }
    # Pseudo variables: NOFT=1 = no frame trace; SAMP=<thread> = host profile of one thread (drain = the FIFO thread, or a thread
    # name such as "rsx render", "spurs pm"), every sample kept in samp_<label>.txt (heavy_samp.py cuts it to the heavy seconds
    # with tick_<label>.txt = the host tick at the launch). Several names: SAMP=spurs pm|ppu main. With PS3_SAMPLE_TS=1 and the
    # frame trace left on, every sample carries its time on the trace's clock: scripts\phase_prof.py (profile of one phase of the frame).
    if ($envs.ContainsKey('NOFT')) { $envs.Remove('NOFT'); $envs.Remove('PS3_FTRACE'); $envs.Remove('PS3_FTRACE_CAP') }
    if ($envs.ContainsKey('SAMP')) {
        $who = $envs['SAMP']; $envs.Remove('SAMP')
        $ms = '2'; if ($envs.ContainsKey('SAMP_MS')) { $ms = $envs['SAMP_MS']; $envs.Remove('SAMP_MS') }      # SAMP_MS=<n>: the sampling period
        $envs['PS3_SAMPLE'] = $ms; $envs['PS3_SAMPLE_CALLER'] = '1'; $envs['PS3_SAMPLE_DELAY'] = '120'
        $envs['PS3_SAMPLE_RVAS'] = ("$Out\samp_$label.txt") -replace '\\', '/'
        if ($who -eq 'drain') { $envs['PS3_SAMPLE_DRAIN'] = '1' } else { $envs['PS3_SAMPLE_NAME'] = $who }
    }
    Set-Content "$Out\tick_$label.txt" ([Environment]::TickCount64)
    for ($attempt = 1; $attempt -le 3; $attempt++) {
        $failed = $null
        try { & "$root\scripts\race_perf_106.ps1" -Track $Track -Label "hv_$label" -PresentationSeconds $Pres -IdleSeconds 0 -DriveSeconds $Drive -StartWait 300 -Env $envs *> "$Out\run_$label.txt" }
        catch { $failed = $_.Exception.Message; Add-Content "$Out\run_$label.txt" ("FAILED (attempt $attempt): " + $failed) }
        if (-not $failed -or $failed -notmatch 'menu walk failed') { break }
        Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
        Start-Sleep -Seconds 10
        if (Test-Path $tr) { Remove-Item $tr }
    }
    Copy-Item "$root\port\run106.log" "$Out\log_$label.log" -ErrorAction SilentlyContinue
    Copy-Item "$root\port\race_perf_marks.txt" "$Out\marks_$label.txt" -ErrorAction SilentlyContinue
    Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
}
"done " + (Get-Date -Format 'HH:mm:ss') | Add-Content "$Out\done.txt"
