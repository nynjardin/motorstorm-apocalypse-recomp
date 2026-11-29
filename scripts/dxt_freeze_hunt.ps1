# Hunt for the dxtblendjob-skip freeze (docs/journal/2026-11-29.md): runs Therapie shopping with the memo skip on until the
# game is frozen, then leaves it RUNNING for scripts\host_stacks.py / guest_bt.py / host_ppuctx.py.
#
#   scripts\dxt_freeze_hunt.ps1 [-Tries 4] [-Env @{PORT_DXT_MEMO='1'; PORT_LOCK_TRACE='1'}] [-Presentation 45]
#
# Each try = race_perf_106.ps1 -Track therapie with the presentation held -Presentation seconds (the slow state, 34 dxtblendjob
# per frame, is in about one run out of two; a skip then freezes the game within 1-2 frames). A try is "fast state" when the
# log shows no "[dxt-memo]" counter line (no dxtblendjob job at all): the game is stopped and the next try starts. A try is
# frozen when the window title (FPS) is unchanged for 12 s after the run: the game is kept, its pid and the log are printed.
# Needs an exe built with port\dxtblend_memo.cpp + scripts\patch_dxtblend_skip.py applied (PORT_V106 build).
param(
    [int]$Tries = 4,
    [hashtable]$Env = @{ PORT_DXT_MEMO = '1'; PORT_LOCK_TRACE = '1' },
    [int]$Presentation = 45,
    [string]$OutDir = 'E:\ms_perf\dxt'
)
$ErrorActionPreference = 'Stop'
$port = Join-Path $PSScriptRoot '..\port'
$log = Join-Path $port 'run106.log'
function Get-Title {
    $p = Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
    if ($p) { $p.Refresh(); return $p.MainWindowTitle }
    return $null
}
New-Item -ItemType Directory -Force $OutDir | Out-Null
$stamp = Get-Date -Format 'MMdd_HHmm'
for ($t = 1; $t -le $Tries; $t++) {
    Write-Host "=== try $t / $Tries"
    try {
        & (Join-Path $PSScriptRoot 'race_perf_106.ps1') -Track therapie -Label "hunt$t" -IdleSeconds 0 -DriveSeconds 1 -PresentationSeconds $Presentation -StartWait 5 -KeepRunning -Env $Env
    } catch { Write-Warning "race_perf_106: $_" }
    $t1 = Get-Title; Start-Sleep 12; $t2 = Get-Title
    $saved = Join-Path $OutDir ("hunt_{0}_try{1}.log" -f $stamp, $t)
    Copy-Item $log $saved -ErrorAction SilentlyContinue
    $memo = Select-String -Path $saved -Pattern '\[dxt-memo\] jobs' -ErrorAction SilentlyContinue | Select-Object -Last 1
    $frozen = ($t1 -and $t1 -eq $t2)
    Write-Host ("try {0}: title '{1}' / '{2}' frozen={3} memo={4}" -f $t, $t1, $t2, $frozen, $(if ($memo) { $memo.Line } else { 'none (fast state)' }))
    if ($frozen) {
        $pidv = (Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue | Select-Object -First 1).Id
        Write-Host "FROZEN: game kept running, pid $pidv, log copy $saved"
        Add-Content (Join-Path $OutDir "hunt_$stamp.txt") "try $t frozen pid $pidv log $saved"
        exit 0
    }
    Get-Process MotorStormApocalypse -ErrorAction SilentlyContinue | Stop-Process -Confirm:$false
    Start-Sleep 4
}
Write-Host "no freeze in $Tries tries"
exit 1
