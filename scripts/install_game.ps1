# Everything from "a disc folder and a firmware file" to "a game folder that runs", in one command. The launcher's
# "Install the game" page runs this file, which sits beside Launcher.exe; it works alone too:
#
#   powershell -ExecutionPolicy Bypass -File scripts\install_game.ps1 -GameDir <folder that holds PS3_GAME>
#       [-Firmware <PS3UPDAT.PUP>] [-UpdateDir <folder>] [-DownloadUpdate] [-WorkDir <folder>]
#       [-Source <zip or URL of this repository>] [-InstallTools] [-CheckOnly]
#
#   -UpdateDir     a folder that holds the game's six update packages (1.01 to 1.06), for a copy of the disc without
#                  PS3_GAME\INSDIR (DATA000.PKG to DATA005.PKG). They are known by what they hold: their names do not matter.
#   -DownloadUpdate  the packages found neither in INSDIR nor in -UpdateDir come from PlayStation's update server, as on a PS3.
#   -WorkDir       where the tools, the sources and the build go (default: MotorStormBuild at the root of the game's drive).
#                  Short, without spaces or accents. It can be deleted once the game runs; kept, an update is faster.
#   -InstallTools  Microsoft's C++ build tools may be installed when they are missing (Windows asks for permission).
#   -CheckOnly     only says whether the installation can start.
#
# What it downloads, each at a fixed version and checked: Python (nuget.org), 7-Zip's 7zr.exe, RPCS3, SDL 2, FFmpeg, AMD's
# FidelityFX DLLs, Intel's XeSS Frame Generation DLLs, ps3recomp, this repository; the game's update with -DownloadUpdate;
# and Microsoft's build tools (Microsoft's signature is checked).
# RPCS3 installs the firmware and the game's 1.06 update in its own folder under -WorkDir, and decrypts two files there.
# The disc's files are never changed. Nothing made here may be given to others: it is the game's and the firmware's code.
#
# A step already done is not done again: after an error or a stop, start it again.
# Lines for the launcher: "@step <n> <count> <key>", "@progress <percent>", "@error <key> <detail>", "@done". The whole
# output of the tools goes to <WorkDir>\install.log. Written for Windows PowerShell 5.1 (the one every Windows has); ASCII only.
param(
    [Parameter(Mandatory = $true)][string]$GameDir,
    [string]$Firmware = '',
    [string]$UpdateDir = '',
    [switch]$DownloadUpdate,
    [string]$WorkDir = '',
    [string]$Version = 'main',
    [string]$Source = '',
    [switch]$InstallTools,
    [switch]$CheckOnly
)
$ErrorActionPreference = 'Stop'
# Started from PowerShell 7 (or a program it started), this one inherits its module folders and finds no Get-FileHash: its own first.
$env:PSModulePath = "$PSHOME\Modules;$env:PSModulePath"
[Console]::OutputEncoding = New-Object Text.UTF8Encoding $false
# The PC must not go to sleep meanwhile (ES_CONTINUOUS | ES_SYSTEM_REQUIRED, until this process ends).
[void](Add-Type -PassThru -Name Power -Namespace Install -MemberDefinition '[DllImport("kernel32.dll")] public static extern uint SetThreadExecutionState(uint f);')::SetThreadExecutionState([uint32]2147483649)
$ProgressPreference = 'SilentlyContinue'                    # Invoke-WebRequest is many times slower with its bar
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor 3072
Add-Type -AssemblyName System.IO.Compression.FileSystem

$SourceUrl = 'https://codeload.github.com/nynjardin/motorstorm-apocalypse-recomp/zip'
$Downloads = @{
    python = @('https://www.nuget.org/api/v2/package/python/3.12.10',
        '0eb85c2dfccccf1b17352de4c397f69194035b7d37149eacc16f1147d93de3b8')
    sevenzip = @('https://github.com/ip7z/7zip/releases/download/26.00/7zr.exe',
        '4bec0bc59836a890a11568b58bd12a3e7b23a683557340562da211b6088058ba')
    rpcs3 = @('https://github.com/RPCS3/rpcs3-binaries-win/releases/download/build-717274790b958e4383e6311b86243d21d65ba390/rpcs3-v0.0.44-20782-71727479_win64_msvc.7z',
        '0d9cc6bc0134ed00e1f2255e33e36e38efd30cb718a90aa96826fefb5b26cc23')
    sdl2 = @('https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.zip',
        '12b2dc2eb8f2836100a7916b5d394a0c82f1f7e32693f95f98305403af242f08')
    ffmpeg = @('https://github.com/BtbN/FFmpeg-Builds/releases/download/autobuild-2026-11-30-12-45/ffmpeg-n8.1.3-1018-g945159fc5b-win64-lgpl-shared-8.1.zip',
        'ee25bbe9f737686b2184ff119cada3f3db3371e73d9a5839c63feaee84537d4e')
}
$Ffx = @{
    'amd_fidelityfx_loader_dx12.dll' = 'e2191d3c0828be45eb8affd4e3ec0378f2293adc345b772a7170edcf3b021ecb'
    'amd_fidelityfx_framegeneration_dx12.dll' = 'e6843252f58b0341a0d80f6a20bc0d840643ee95bc48c22cac08745344577bb6'
    'amd_fidelityfx_upscaler_dx12.dll' = 'aad4fccccb29084a655f9a4f9f613bd22c8c03fb4a0f8840148cc6543b4ccace'
}
$FfxUrl = 'https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/v2.4.0/Kits/FidelityFX/signedbin/'
$Xess = @{
    'libxess_fg.dll' = 'ec5e0c65e075570c6ede72618bb666d0be0c2e10b2ea9762c0fe8cb8e375ab27'
    'libxell.dll' = 'd2030dcd694fda8f2ec7e044b13e6db8f0b56d4ba9113a5efad334e3f3ded8c7'
}
$XessUrl = 'https://raw.githubusercontent.com/intel/xess/v3.0.2/bin/'
# The update packages 1.01 to 1.06: size, name on PlayStation's server and SHA-256 there. The disc's own (INSDIR) have the
# same sizes but are encrypted differently: a package is recognised by its header, its size and the SHA-1 it ends with.
$PackUrl = 'http://b0.ww.np.dl.playstation.net/tppkg/np/BCES00484/BCES00484_T7/47d0f0ea0691583c/EP9000-BCES00484_00-MS3APOCALYPSE000-'
$Packs = @(
    @(210567728, 'A0101-V0101-PE.pkg', 'af51f1ccb096c69a4d70689cf09ec3aa3f2f3eede5efd67de25681652bde3dba'),
    @(134978992, 'A0102-V0100-PE.pkg', '611167e2535950ff0516686fe8329bf83fa3d6300b968586f87580d9bd4539e3'),
    @(12506544, 'A0103-V0100-PE.pkg', '4c4497049014c484139f66311ce5f3ea81af7f02c4786792bad1f1c71463afa7'),
    @(246484704, 'A0104-V0100-PE.pkg', '83ac5c97ad51fa14941fa21594eea09b568033635c0759fdeaea87e3c9c2e045'),
    @(44228672, 'A0105-V0100-PE.pkg', 'cba31491a9c6288df3adc6e0affc7532e4c64a66795ea1e5b92dfefda4dbba5f'),
    @(35984688, 'A0106-V0100-PE.pkg', '77089175519547e37e31345a7e0267479d560bd8171d1032f40c7c72526ae43a')
)
$EbootSha1 = '2904f10d9b0a721a39c425338fedc0e4cb96cc42'    # the 1.06 EBOOT.elf (prepare_106.py)
$UpdateSizes = 187306383, 124802843, 2334454, 236276968, 33812240, 25566221     # ms3patchv0101..0106.psarc
$Steps = 'check', 'download', 'tools', 'rpcs3', 'translate', 'build', 'finish'

# ---- talking
$script:log = $null
function Log([string]$t) { if ($script:log) { $script:log.WriteLine($t) } }
function Say([string]$t) { [Console]::Out.WriteLine($t); [Console]::Out.Flush(); Log $t }
function Step([string]$key) { Say ('@step {0} {1} {2}' -f ([array]::IndexOf($Steps, $key) + 1), $Steps.Count, $key); $script:pct = -1 }
function Progress([double]$p) { $n = [int][Math]::Floor($p); if ($n -ne $script:pct) { $script:pct = $n; Say "@progress $n" } }
class Stop : Exception { [string]$Key; Stop([string]$k, [string]$d) : base($d) { $this.Key = $k } }
function Fail([string]$key, [string]$detail = '') { throw [Stop]::new($key, $detail) }

# ---- helpers
function Run([string]$exe, [string[]]$arguments, [scriptblock]$each = $null) {      # -> exit code; the output to the log
    Log "> $exe $arguments"
    $ErrorActionPreference = 'Continue'                     # a line on stderr is not an error here
    & $exe @arguments 2>&1 | ForEach-Object { $l = "$_"; Log $l; if ($each) { & $each $l } }
    $LASTEXITCODE
}
function Move-New([string]$from, [string]$to) {             # new files: an antivirus may still be reading them, for some seconds
    foreach ($try in 1..40) {
        try { Move-Item -LiteralPath $from $to -Force; return }
        catch { if ($try -eq 40) { throw }; if ($try -eq 1) { Log "waiting: $_" }; Start-Sleep -Milliseconds 500 }
    }
}
function Get-Checked([string]$url, [string]$sha256, [string]$to) {
    if ((Test-Path -LiteralPath $to) -and (Get-FileHash -LiteralPath $to).Hash -eq $sha256) { return }
    Say "downloading $url"
    foreach ($try in 1..3) {
        try { Invoke-WebRequest $url -OutFile "$to.part" -UseBasicParsing; break }
        catch { Log "$_"; if ($try -eq 3) { Fail 'network' "$url : $($_.Exception.Message)" }; Start-Sleep 3 }
    }
    if ($sha256 -and (Get-FileHash -LiteralPath "$to.part").Hash -ne $sha256) { Fail 'download' $url }
    Move-New "$to.part" $to
}
function Expand([string]$zip, [string]$to) {                # whole or not at all
    $tmp = "$to.part"
    if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Recurse -Force }
    [IO.Compression.ZipFile]::ExtractToDirectory($zip, $tmp)
    $inside = @(Get-ChildItem -LiteralPath $tmp)
    if ($inside.Count -eq 1 -and $inside[0].PSIsContainer) {        # a zip with one folder in it: that folder
        Move-New $inside[0].FullName $to
        Remove-Item -LiteralPath $tmp -Recurse -Force
    } else { Move-New $tmp $to }
}
function Free-GB([string]$path) { [Math]::Round((New-Object IO.DriveInfo ([IO.Path]::GetPathRoot($path))).AvailableFreeSpace / 1GB, 1) }
function Sfo-Has([string]$sfo, [string]$text) {
    (Test-Path -LiteralPath $sfo) -and [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($sfo)).Contains($text)
}
function Eboot-Ok([string]$p) { (Test-Path -LiteralPath $p) -and (Get-FileHash -LiteralPath $p -Algorithm SHA1).Hash -eq $EbootSha1 }
function Update-Ok([string]$dir) {
    foreach ($n in 1..6) {
        $f = Join-Path $dir "ms3patchv010$n.psarc"
        if (-not (Test-Path -LiteralPath $f) -or (Get-Item -LiteralPath $f).Length -ne $UpdateSizes[$n - 1]) { return $false }
    }
    $true
}

function Find-Packs([string[]]$dirs) {                      # -> six paths, '' = not found; the first folder that has one wins
    $found = @('') * 6
    foreach ($d in $dirs) {
        if (-not $d -or -not (Test-Path -LiteralPath $d -PathType Container)) { continue }
        foreach ($f in Get-ChildItem -LiteralPath $d -File | Where-Object { $_.Extension -eq '.pkg' }) {
            $n = 0..5 | Where-Object { $Packs[$_][0] -eq $f.Length }
            if ($null -eq $n -or $found[$n]) { continue }
            $s = [IO.File]::OpenRead($f.FullName)
            try { $b = New-Object byte[] 96; [void]$s.Read($b, 0, 96) } finally { $s.Close() }
            $h = [Text.Encoding]::ASCII.GetString($b)
            if ($b[0] -eq 0x7F -and $h.Substring(1, 3) -eq 'PKG' -and $h.Substring(48, 16) -eq 'EP9000-BCES00484') { $found[$n] = $f.FullName }
        }
    }
    , $found
}
function Pack-Whole([string]$p) {                           # a package ends with the SHA-1 of what precedes, then 12 zeros
    $sha = [Security.Cryptography.SHA1]::Create()
    $s = [IO.File]::OpenRead($p)
    try {
        $left = $s.Length - 32; $b = New-Object byte[] 4194304
        while ($left -gt 0) {
            $n = $s.Read($b, 0, [int][Math]::Min($b.Length, $left))
            if ($n -le 0) { return $false }
            [void]$sha.TransformBlock($b, 0, $n, $null, 0); $left -= $n
        }
        [void]$sha.TransformFinalBlock($b, 0, 0)
        $end = New-Object byte[] 20; [void]$s.Read($end, 0, 20)
        [BitConverter]::ToString($sha.Hash) -eq [BitConverter]::ToString($end)
    } finally { $s.Close(); $sha.Dispose() }
}

function Install {
    # ---- 1. can it work?
    $game = [IO.Path]::GetFullPath($GameDir).TrimEnd('\')
    if (-not $WorkDir) { $script:WorkDir = Join-Path ([IO.Path]::GetPathRoot($game)) 'MotorStormBuild' }
    $work = [IO.Path]::GetFullPath($WorkDir).TrimEnd('\')
    Step 'check'
    if (-not (Test-Path -LiteralPath "$game\PS3_GAME\USRDIR\ms3.psarc")) { Fail 'nogame' $game }
    if (-not (Sfo-Has "$game\PS3_GAME\PARAM.SFO" 'BCES00484')) { Fail 'region' "$game\PS3_GAME\PARAM.SFO" }
    if ($work -notmatch '^[A-Za-z]:\\[A-Za-z0-9_.\\-]+$' -or $work.Length -gt 60) { Fail 'workdir' $work }
    $rpcs3 = "$work\tools\rpcs3"
    $update = "$rpcs3\dev_hdd0\game\BCES00484\USRDIR"
    $flash = "$rpcs3\dev_flash"
    $flashOk = { (Test-Path -LiteralPath "$flash\sys\external\flashMP3.pic") -and (Test-Path -LiteralPath "$flash\sys\external\libsre.sprx") }
    # The update: the disc's own packages, else a folder of six put together under these names in the work folder.
    $packDir = "$game\PS3_GAME\INSDIR"
    $packs6 = $null
    if (-not (Update-Ok $update) -and @(0..5 | Where-Object { -not (Test-Path -LiteralPath "$packDir\DATA00$_.PKG") }).Count) {
        $packDir = "$work\downloads\update"
        $packs6 = Find-Packs @("$game\PS3_GAME\INSDIR", $UpdateDir, $packDir, $game)
        $missing = @(0..5 | Where-Object { -not $packs6[$_] })
        if ($missing.Count -and -not $DownloadUpdate) { Fail 'noupdate' (($missing | ForEach-Object { "1.0$($_ + 1)" }) -join ', ') }
    }
    if (-not (& $flashOk)) {
        if (-not $Firmware) { foreach ($p in "$game\PS3_UPDATE\PS3UPDAT.PUP", "$game\PS3UPDAT.PUP") { if (Test-Path -LiteralPath $p) { $script:Firmware = $p; break } } }
        if (-not $Firmware -or -not (Test-Path -LiteralPath $Firmware)) { Fail 'nofirmware' $Firmware }
        $s = [IO.File]::OpenRead($Firmware); $b = New-Object byte[] 5; [void]$s.Read($b, 0, 5); $s.Close()
        if ([Text.Encoding]::ASCII.GetString($b) -ne 'SCEUF') { Fail 'badfirmware' $Firmware }
    }
    $ram = [Math]::Round((Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory / 1GB)
    if ($ram -lt 7) { Fail 'memory' "$ram GB" }
    $need = if (Test-Path -LiteralPath "$work\install.log") { 3 } else { 8 }
    if ($packs6) { $need++ }
    if ((Free-GB $work) -lt $need) { Fail 'disk' "$([IO.Path]::GetPathRoot($work)) $(Free-GB $work) GB / $need GB" }
    if ([IO.Path]::GetPathRoot($game) -ne [IO.Path]::GetPathRoot($work) -and (Free-GB $game) -lt 2) { Fail 'disk' "$([IO.Path]::GetPathRoot($game)) $(Free-GB $game) GB / 2 GB" }
    if ($CheckOnly) { return }
    New-Item -ItemType Directory -Force "$work\tools", "$work\downloads" | Out-Null
    $file = New-Object IO.FileStream "$work\install.log", Append, Write, ReadWrite      # readable meanwhile
    $script:log = New-Object IO.StreamWriter $file
    $script:log.AutoFlush = $true
    Log "`r`n==== $(Get-Date -Format s)  version $Version, $ram GB, $env:NUMBER_OF_PROCESSORS processors, Windows $([Environment]::OSVersion.Version)"

    # ---- 2. the sources and the small tools
    Step 'download'
    $dl = "$work\downloads"
    $i = 0
    foreach ($k in 'python', 'sevenzip', 'rpcs3', 'sdl2', 'ffmpeg') {
        Get-Checked $Downloads[$k][0] $Downloads[$k][1] "$dl\$k$(if ($k -eq 'sevenzip') { '.exe' } else { '.zip' })"
        Progress (10 * ++$i)
    }
    New-Item -ItemType Directory -Force "$work\tools\ffx" | Out-Null
    foreach ($f in $Ffx.Keys) { Get-Checked ($FfxUrl + $f) $Ffx[$f] "$work\tools\ffx\$f" }
    New-Item -ItemType Directory -Force "$work\tools\xess" | Out-Null
    foreach ($f in $Xess.Keys) { Get-Checked ($XessUrl + $f) $Xess[$f] "$work\tools\xess\$f" }
    Progress 60
    if ($packs6) {
        New-Item -ItemType Directory -Force $packDir | Out-Null
        foreach ($n in 0..5) {
            $to = "$packDir\DATA00$n.PKG"
            $from = $packs6[$n]
            if ($from -and $from -ne $to) { Log "update 1.0$($n + 1): $from"; Copy-Item -LiteralPath $from $to -Force }
            if (-not $from -or -not (Pack-Whole $to)) {
                if (-not $DownloadUpdate) { Remove-Item -LiteralPath $to -Force; Fail 'badupdate' $from }
                Get-Checked ($PackUrl + $Packs[$n][1]) $Packs[$n][2] $to
            }
            Progress (61 + 2 * $n)
        }
    }
    Progress 72
    if (-not (Test-Path "$work\tools\python\tools\python.exe")) { Expand "$dl\python.zip" "$work\tools\python" }
    if (-not (Test-Path "$work\tools\sdl2_src\CMakeLists.txt")) { Expand "$dl\sdl2.zip" "$work\tools\sdl2_src" }
    if (-not (Test-Path "$work\tools\ffmpeg\bin")) { Expand "$dl\ffmpeg.zip" "$work\tools\ffmpeg" }
    if (-not (Test-Path "$rpcs3\rpcs3.exe")) {
        if ((Run "$dl\sevenzip.exe" @('x', '-y', "-o$rpcs3", "$dl\rpcs3.zip")) -ne 0) { Fail 'tool' '7zr' }
    }
    $python = "$work\tools\python\tools\python.exe"
    Progress 80
    # one folder per version: a new version starts from clean sources, and keeps the tools
    $top = "$work\src-$($Version -replace '[^A-Za-z0-9._-]', '_')"
    $repo = "$top\MotorStorm"
    New-Item -ItemType Directory -Force $top | Out-Null
    if (-not (Test-Path "$top\sources.done")) {
        $zip = $Source
        if (-not $zip -or $zip -match '^https://') {
            if (-not $zip) { $zip = "$SourceUrl/$(if ($Version -match '^\d') { "refs/tags/v$Version" } else { "refs/heads/$Version" })" }
            Remove-Item "$dl\repository.zip" -ErrorAction SilentlyContinue
            Get-Checked $zip '' "$dl\repository.zip"
            $zip = "$dl\repository.zip"
        }
        foreach ($d in $repo, "$top\ps3recomp") { if (Test-Path $d) { Remove-Item $d -Recurse -Force } }
        Expand $zip $repo
        $commit = (Select-String "$repo\toolkit\BASE.txt" -Pattern '\b[0-9a-f]{40}\b').Matches[0].Value
        if (-not (Test-Path "$dl\ps3recomp-$commit.zip")) { Get-Checked "https://codeload.github.com/sp00nznet/ps3recomp/zip/$commit" '' "$dl\ps3recomp-$commit.zip" }
        Expand "$dl\ps3recomp-$commit.zip" "$top\ps3recomp"
        if ((Run $python @("$repo\scripts\apply_diff.py", "$repo\toolkit\ps3recomp_local.diff", "$top\ps3recomp")) -ne 0) { Fail 'tool' 'apply_diff.py' }
        Copy-Item "$repo\toolkit\new_files\*" "$top\ps3recomp" -Recurse -Force
        Set-Content "$top\sources.done" 'ok'
    }
    Progress 100

    # What the .bat and Python scripts read (port\paths.bat, scripts\local_paths.py): the environment wins over their files.
    $env:PS3_VFS_ROOT = $game
    $env:MS_UPDATE_DIR = $update
    $env:PS3_DEV_FLASH = $flash
    $env:PS3RECOMP_DIR = "$top\ps3recomp"
    $env:PORT_PYTHON = $python
    $env:PORT_DATA_ROOT = "$top\data"
    $env:PORT_BUILD_106 = "$top\build"
    $env:PORT_SDL2_DIR = "$work\tools\sdl2"
    $env:PORT_FFMPEG_DIR = "$work\tools\ffmpeg"
    $env:PORT_FFX_BIN = "$work\tools\ffx"
    $env:PORT_XESS_BIN = "$work\tools\xess"
    foreach ($v in 'PORT_DISC', 'PORT_BUILD_DIR', 'PORT_RECOMP_DIR', 'PORT_PGO_PROFILE', 'PYTHONHOME', 'PYTHONPATH') { Remove-Item "env:$v" -ErrorAction SilentlyContinue }
    $env:PYTHONUNBUFFERED = '1'
    $env:PORT_NO_WARNINGS = '1'
    # The biggest translated files take about 1.6 GB each to compile.
    $env:PORT_JOBS = [string][Math]::Max(1, [Math]::Min([Math]::Min(10, [int]$env:NUMBER_OF_PROCESSORS), [int][Math]::Floor(($ram - 3) / 1.6)))

    # ---- 3. Microsoft's compiler
    Step 'tools'
    $probe = "$work\tools\probe.bat"
    Set-Content $probe -Encoding ASCII -Value '@echo off', "call `"$repo\port\vsenv.bat`" || exit /b 1", 'where cmake || exit /b 1', 'where ninja || exit /b 1'
    if ((Run $probe @()) -ne 0) {
        if (-not $InstallTools) { Fail 'compiler' }
        Install-BuildTools
        if ((Run $probe @()) -ne 0) { Fail 'compilerinstall' }
    }
    Progress 100

    # ---- 4. the firmware, the update, the two files to decrypt
    Step 'rpcs3'
    if (-not (& $flashOk)) { Rpcs3 @('--headless', '--installfw', $Firmware); if (-not (& $flashOk)) { Fail 'firmwareinstall' $Firmware } }
    Progress 40
    if (-not (Update-Ok $update)) { Rpcs3 @('--headless', '--installpkg', $packDir); if (-not (Update-Ok $update)) { Fail 'updateinstall' } }
    Progress 80
    $elf = "$repo\game\BCES00484_106\EBOOT.elf"
    $prx = "$repo\game\firmware\libsre.prx"
    New-Item -ItemType Directory -Force "$repo\game\BCES00484_106", "$repo\game\firmware" | Out-Null
    if (-not (Eboot-Ok $elf)) { Decrypt "$update\EBOOT.BIN" 'EBOOT.elf' $elf; if (-not (Eboot-Ok $elf)) { Fail 'decrypt' 'EBOOT.BIN' } }
    if (-not (Test-Path $prx)) { Decrypt "$flash\sys\external\libsre.sprx" 'libsre.prx' $prx }
    Copy-Item "$rpcs3\dev_hdd0\game\BCES00484\PARAM.SFO" "$repo\game\BCES00484_106\" -Force
    Progress 100

    # ---- 5. the translation
    Step 'translate'
    if (-not (Test-Path "$top\translate.done")) {
        $parts = @{ ppu = 0; hooks = 40; spu = 42; libsre = 90; menus = 93 }
        $code = Run $python @("$repo\scripts\prepare_106.py") { param($l) if ($l -match '^==== (\w+)$' -and $parts.ContainsKey($Matches[1])) { Progress $parts[$Matches[1]] } }
        if ($code -ne 0) { Fail 'translate' }
        Set-Content "$top\translate.done" 'ok'
    }
    if (-not (Test-Path "$repo\port\pad_glyphs_xbox.bin")) {       # Xbox pictograms: without them the game shows PlayStation's
        if ((Run $python @('-m', 'pip', 'install', '--disable-pip-version-check', '--no-warn-script-location', 'pillow==12.0.0')) -eq 0) {
            if ((Run $python @("$repo\scripts\make_pad_glyphs.py")) -ne 0) { Say 'the Xbox pictograms could not be made (not needed to play)' }
        }
    }
    Progress 100

    # ---- 6. the build
    Step 'build'
    $ninja = { param($l) if ($l -match '^\[(\d+)/(\d+)\]') { Progress (100.0 * [int]$Matches[1] / [int]$Matches[2]) } }
    if (-not (Test-Path "$work\tools\sdl2\cmake")) { if ((Run "$repo\port\build_sdl2.bat" @("$work\tools\sdl2_src")) -ne 0) { Fail 'build' 'SDL2' } }
    if ((Run "$repo\port\build.bat" @('configure') $ninja) -ne 0) { Fail 'build' }
    Progress 100

    # ---- 7. into the game's folder
    Step 'finish'
    if ((Run 'powershell' @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "$repo\scripts\deploy_game.ps1", '-KeepLauncher')) -ne 0) { Fail 'deploy' }
    Progress 100
}

function Rpcs3([string[]]$arguments) {
    # Its exit code says nothing (0.0.44 crashes while it closes, its work done): the caller looks at the files.
    Log "> rpcs3 $arguments"
    $quoted = $arguments | ForEach-Object { if ($_ -match ' ') { "`"$_`"" } else { $_ } }
    $p = Start-Process "$rpcs3\rpcs3.exe" -ArgumentList $quoted -WorkingDirectory $rpcs3 -WindowStyle Hidden -PassThru
    if (-not $p.WaitForExit(600000)) { Stop-Process -Id $p.Id -Force; Fail 'rpcs3' "$arguments" }
}
function Decrypt([string]$file, [string]$result, [string]$to) {      # beside a copy: the installed file stays as it is
    $dir = "$work\tools\decrypt"
    New-Item -ItemType Directory -Force $dir | Out-Null
    Remove-Item "$dir\*" -Force
    $copy = Join-Path $dir (Split-Path $file -Leaf)
    Copy-Item -LiteralPath $file $copy
    Rpcs3 @('--decrypt', $copy)
    if (-not (Test-Path "$dir\$result")) { Fail 'decrypt' (Split-Path $file -Leaf) }
    Move-Item "$dir\$result" $to -Force
}
function Install-BuildTools {
    $where = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $has = if (Test-Path $where) { & $where -latest -products * -version '[17.0,18.0)' -property installationPath }
    $parts = '--add Microsoft.VisualStudio.Component.VC.Tools.x86.x64 --add Microsoft.VisualStudio.Component.VC.Llvm.Clang ' +
        '--add Microsoft.VisualStudio.Component.VC.CMake.Project --add Microsoft.VisualStudio.Component.Windows11SDK.22621 --passive --norestart'
    if ($has) {
        $exe = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\setup.exe"
        $line = "modify --installPath `"$has`" $parts"
    } else {
        $exe = "$work\downloads\vs_BuildTools.exe"
        Get-Checked 'https://aka.ms/vs/17/release/vs_BuildTools.exe' '' $exe
        $line = "$parts --wait"
    }
    $sign = Get-AuthenticodeSignature -LiteralPath $exe
    if ($sign.Status -ne 'Valid' -or $sign.SignerCertificate.Subject -notmatch 'O=Microsoft Corporation') { Fail 'download' $exe }
    Say 'installing Microsoft''s C++ build tools'
    Log "> $exe $line"
    try { $p = Start-Process $exe -ArgumentList $line -Verb RunAs -Wait -PassThru } catch { Fail 'permission' }
    Log "exit code $($p.ExitCode)"
}

try {
    . Install
    Say '@done'
    exit 0
} catch {
    $e = $_.Exception
    if ($e -isnot [Stop] -and $e.InnerException -is [Stop]) { $e = $e.InnerException }
    Log ($_ | Out-String); Log $_.ScriptStackTrace
    if ($e -is [Stop]) { Say "@error $($e.Key) $($e.Message)" } else { Say "@error unexpected $($e.Message -replace '\s+', ' ')" }
    exit 1
}
