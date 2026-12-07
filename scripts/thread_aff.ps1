# Thread affinity of the running game, set from outside by thread name (ps3_thread_name / SetThreadDescription):
# an experiment tool for "which threads share a physical core" (hyper-threading), no rebuild needed.
#   scripts\thread_aff.ps1 -List [-Seconds 2]                       threads, CPU share over the window, current mask
#   scripts\thread_aff.ps1 -Rules '<regex>=<cpus>[/each]',... [-Default <cpus>] [-Seconds 2]
# <cpus> = logical processors, e.g. 0,2,4,6,8 or 1-15 (with hyper-threading, 2k and 2k+1 are usually the two threads of core k).
# The threads matching a rule are sorted by the CPU they used over the window (busiest first). With /each the n-th
# one gets the n-th processor alone (the ones past the list get -Default); without it they all get the whole set.
# '<unnamed>' as the regex = threads without a name (the port's FIFO thread is the busiest of them).
# -Default = every thread no rule matched. A thread created later keeps the process mask (all processors).
param([string[]]$Rules = @(), [string]$Default = '', [switch]$List, [double]$Seconds = 2)
Add-Type -Namespace W -Name A -MemberDefinition @'
[DllImport("kernel32.dll")] public static extern IntPtr OpenThread(uint access, bool inherit, uint tid);
[DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
[DllImport("kernel32.dll")] public static extern int GetThreadDescription(IntPtr h, out IntPtr desc);
[DllImport("kernel32.dll")] public static extern IntPtr LocalFree(IntPtr p);
[DllImport("kernel32.dll")] public static extern UIntPtr SetThreadAffinityMask(IntPtr h, UIntPtr mask);
'@
function Get-Mask([string]$s) {
    [uint64]$m = 0
    foreach ($part in ($s -split ',')) {
        if ($part -match '^(\d+)-(\d+)$') { foreach ($i in ([int]$Matches[1])..([int]$Matches[2])) { $m = $m -bor ([uint64]1 -shl $i) } }
        elseif ($part -match '^\d+$') { $m = $m -bor ([uint64]1 -shl [int]$part) }
    }
    return $m
}
function Get-Cpus([string]$s) {
    $o = @()
    foreach ($part in ($s -split ',')) {
        if ($part -match '^(\d+)-(\d+)$') { $o += ([int]$Matches[1])..([int]$Matches[2]) } elseif ($part -match '^\d+$') { $o += [int]$part }
    }
    return $o
}
function Get-Name([int]$tid) {
    $h = [W.A]::OpenThread(0x0800, $false, [uint32]$tid)
    if ($h -eq [IntPtr]::Zero) { return '' }
    $p = [IntPtr]::Zero; $n = ''
    if ([W.A]::GetThreadDescription($h, [ref]$p) -ge 0 -and $p -ne [IntPtr]::Zero) {
        $n = [Runtime.InteropServices.Marshal]::PtrToStringUni($p); [void][W.A]::LocalFree($p)
    }
    [void][W.A]::CloseHandle($h); return $n
}
function Set-Mask([int]$tid, [uint64]$mask) {
    $h = [W.A]::OpenThread(0x0060, $false, [uint32]$tid)      # THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION
    if ($h -eq [IntPtr]::Zero) { return [uint64]0 }
    $old = [W.A]::SetThreadAffinityMask($h, [UIntPtr]$mask)
    [void][W.A]::CloseHandle($h); return $old.ToUInt64()
}
$p = Get-Process MotorStormApocalypse -ErrorAction Stop | Select-Object -First 1
$a = @{}; foreach ($t in $p.Threads) { try { $a[$t.Id] = $t.TotalProcessorTime.TotalMilliseconds } catch {} }
Start-Sleep -Milliseconds ([int]($Seconds * 1000))
$p.Refresh()
$th = foreach ($t in $p.Threads) {
    try { $ms = $t.TotalProcessorTime.TotalMilliseconds } catch { continue }
    $d = if ($a.ContainsKey($t.Id)) { $ms - $a[$t.Id] } else { 0 }
    [pscustomobject]@{ Tid = $t.Id; Name = (Get-Name $t.Id); Pct = [math]::Round(100 * $d / ($Seconds * 1000), 1); Rule = ''; Mask = [uint64]0 }
}
$th = @($th | Sort-Object Pct -Descending)
if ($List) { $th | Where-Object { $_.Pct -ge 0.5 } | Format-Table Tid, Pct, Name -AutoSize; return }
foreach ($r in $Rules) {
    $rx, $spec = $r -split '=', 2
    $each = $spec -match '/each$'; $spec = $spec -replace '/each$', ''
    $cpus = @(Get-Cpus $spec); $i = 0
    foreach ($t in $th) {
        if ($t.Rule) { continue }
        $hit = if ($rx -eq '<unnamed>') { -not $t.Name } else { $t.Name -match $rx }
        if (-not $hit) { continue }
        if ($each) {
            if ($i -ge $cpus.Count) { continue }               # past the list: the default
            $t.Mask = [uint64]1 -shl $cpus[$i]; $i++
        } else { $t.Mask = Get-Mask $spec }
        $t.Rule = $r
        if ($rx -eq '<unnamed>' -and -not $each) { break }      # one thread only: the busiest unnamed one
    }
}
if ($Default) { $dm = Get-Mask $Default; foreach ($t in $th) { if (-not $t.Rule) { $t.Rule = 'default'; $t.Mask = $dm } } }
foreach ($t in $th) { if ($t.Rule) { $old = Set-Mask $t.Tid $t.Mask; if (-not $old) { $t.Rule += ' (FAILED)' } } }
$th | Where-Object { $_.Rule -and ($_.Rule -ne 'default' -or $_.Pct -ge 2) } |
    Format-Table Tid, Pct, Name, @{ n = 'Mask'; e = { '{0:X4}' -f $_.Mask } }, Rule -AutoSize
