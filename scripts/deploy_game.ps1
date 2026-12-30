# Put the port in the game folder ("portable" layout: port\portable.cpp, docs\lanceur.md):
#   <game>\MotorStormApocalypse.exe, <game>\Launcher.exe     at the root, beside PS3_GAME
#   <game>\recomp\                                           everything else (see below)
#   scripts\deploy_game.ps1 [-GameDir <root>] [-Exe <game exe>] [-Launcher <Launcher.exe>] [-NoData]
# Since 2026-11-28 the game folder holds the 1.06 UPDATE build of the game (the version kept at the end):
# the exe port\build.bat makes (PORT_BUILD_106 of port\paths.bat), recomp\EBOOT.elf = the decrypted
# EBOOT of the update (game\BCES00484_106), recomp\psarc_patches.bin = port\psarc_patches_106.bin and the six
# data archives of the update in recomp\dev_hdd0\game\BLES00000\USRDIR (from the RPCS3 install).
# The dump itself (PS3_GAME, PS3_DISC.SFB) is never touched and nothing is ever deleted.
#   - before the first 1.06 deployment what it replaces (exe, launcher, EBOOT.elf, psarc_patches.bin) is
#     copied to PORT_DATA_ROOT\deployed_before_106\ (only while that folder holds no file yet);
#   - our build outputs are replaced by the current ones: the two exes, the three Visual C++ runtime
#     DLLs beside them (msvcp140, vcruntime140, vcruntime140_1), recomp\psarc_patches.bin,
#     recomp\libsre_image.bin, recomp\EBOOT.elf;
#   - what belongs to the player is copied ONLY WHEN ABSENT, from where port\run.bat keeps it:
#     Save\ beside the exe (port\gamedata; not when an old recomp\save is there: the exe moves that one
#     there itself at its next launch), recomp\dev_hdd0 and dev_hdd1 (the title's HDD cache, 1.2 GB:
#     without the copy the first boot rebuilds it; the update's archives are left out of that copy and
#     put separately), recomp\shader_cache, recomp\dev_flash (firmware files of the RPCS3 install).
#     -NoData skips this second group (the six archives are always checked).
# The folder then runs from anywhere (every path is relative to the exe): copy it whole to
# another PC. NOT to be published: the game exe is the game's own code recompiled, EBOOT.elf,
# dev_flash and libsre_image.bin come from the disc and the firmware.
param(
    [string]$GameDir = '',           # default: PS3_VFS_ROOT of port\local_paths.bat
    [string]$Exe = '',
    [string]$Launcher = '',          # default: the one launcher\build.bat makes
    [switch]$KeepLauncher,           # the launcher in the folder stays (it is the one that runs scripts\install_game.ps1)
    [switch]$NoData
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
# The folders of this PC: what port\paths.bat gives (port\local_paths.bat, then its defaults).
$loc = @{}
foreach ($l in (cmd /d /c "call `"$repo\port\paths.bat`" & set")) { if ($l -match '^([^=]+)=(.*)$') { $loc[$Matches[1]] = $Matches[2] } }
if (-not $GameDir) { $GameDir = $loc.PS3_VFS_ROOT }
if (-not $Exe) { $Exe = Join-Path $loc.PORT_BUILD_106 'MotorStormApocalypse.exe' }
if (-not $Launcher) {
    $Launcher = Join-Path $loc.MS_LAUNCHER_TARGET 'release\Launcher.exe'
}
# The update's pieces must all exist: a 1.06 EBOOT with a disc exe (or the reverse) does not run.
$elf106 = Join-Path $repo 'game\BCES00484_106\EBOOT.elf'
$patches106 = Join-Path $repo 'port\psarc_patches_106.bin'
$rpcs3Update = $loc.MS_UPDATE_DIR
foreach ($p in $Exe, $elf106, $patches106) { if (-not (Test-Path -LiteralPath $p)) { throw "missing, cannot deploy the 1.06 build: $p" } }
if (-not (Test-Path -LiteralPath (Join-Path $GameDir 'PS3_GAME\USRDIR\ms3.psarc'))) { throw "not a MotorStorm: Apocalypse folder: $GameDir" }
# "Launcher" is a common process name: only one that runs from this game folder counts (Lanceur.exe
# is the launcher's name of before 2026-11-25, left in place by this script: nothing is deleted).
$busy = Get-Process MotorStormApocalypse, Launcher, Lanceur -ErrorAction SilentlyContinue |
    Where-Object { -not $KeepLauncher -or $_.ProcessName -eq 'MotorStormApocalypse' } |
    Where-Object { $_.ProcessName -eq 'MotorStormApocalypse' -or ($_.Path -and $_.Path.StartsWith($GameDir, [StringComparison]::OrdinalIgnoreCase)) }
if ($busy) { throw 'the game or the launcher is running: close them first' }
$data = Join-Path $GameDir 'recomp'
New-Item -ItemType Directory -Force -Path $data | Out-Null

function Put([string]$from, [string]$to) {             # our outputs: replaced
    if (-not (Test-Path -LiteralPath $from)) { Write-Host "  missing, skipped: $from"; return }
    Copy-Item -LiteralPath $from -Destination $to -Force
    Write-Host ("  {0}  ({1:N1} MB)" -f $to.Substring($GameDir.Length + 1), ((Get-Item -LiteralPath $to).Length / 1MB))
}
function Seed([string]$from, [string]$to, [string[]]$exclude = @()) {            # the player's: only when absent
    $name = $to.Substring($GameDir.Length + 1)
    if (Test-Path -LiteralPath $to) { Write-Host "  kept as it is: $name"; return }
    if (-not (Test-Path -LiteralPath $from)) { Write-Host "  no source, the game will create it: $name"; return }
    $xf = @(); if ($exclude.Count) { $xf = @('/XF') + $exclude }
    robocopy $from $to /E /NFL /NDL /NJH /NJS /NP @xf | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "robocopy $from -> $to failed ($LASTEXITCODE)" }
    $m = Get-ChildItem -LiteralPath $to -Recurse -File | Measure-Object Length -Sum
    Write-Host ("  {0}  ({1} files, {2:N0} MB)" -f $name, $m.Count, ($m.Sum / 1MB))
}

Write-Host "game folder: $GameDir"
# First 1.06 deployment: keep what is replaced (the previous, disc-version setup).
$bak = Join-Path $loc.PORT_DATA_ROOT 'deployed_before_106'
if (-not (Test-Path -LiteralPath $bak) -or -not (Get-ChildItem -LiteralPath $bak -File -ErrorAction SilentlyContinue)) {
    New-Item -ItemType Directory -Force -Path $bak | Out-Null
    foreach ($f in 'MotorStormApocalypse.exe', 'Launcher.exe', 'recomp\EBOOT.elf', 'recomp\psarc_patches.bin') {
        $src = Join-Path $GameDir $f
        if (Test-Path -LiteralPath $src) { Copy-Item -LiteralPath $src -Destination (Join-Path $bak (Split-Path $f -Leaf)) }
    }
    Write-Host "  previous exe / launcher / EBOOT.elf / psarc_patches.bin kept in $bak"
}
Put $Exe (Join-Path $GameDir 'MotorStormApocalypse.exe')
if (-not $KeepLauncher) {
    Put $Launcher (Join-Path $GameDir 'Launcher.exe')
    Put (Join-Path $PSScriptRoot 'install_game.ps1') (Join-Path $GameDir 'install_game.ps1')      # its "Install the game" page runs it
}
# The licences of the third-party code built into the exe (ps3recomp, AMD FSR 1.0: MIT, the notice must travel with it).
Put (Join-Path $repo 'toolkit\NOTICE.md') (Join-Path $data 'THIRD_PARTY_NOTICES.md')
# The Visual C++ runtime the game exe imports, beside it: the folder then starts on a PC that has no
# "Visual C++ Redistributable 2015-2022 x64". Taken from System32, the version this PC runs the
# build with: a copy beside the exe wins over the system one, so it must never be OLDER than the
# toolset that built the exe (the Redist folders of Visual Studio here are older than System32).
foreach ($dll in 'msvcp140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll') {
    Put (Join-Path $env:SystemRoot "System32\$dll") (Join-Path $GameDir $dll)
}
# FFmpeg (LGPL, shared build, never in Git): the movies are decoded with it (XVID video, AC-3 audio);
# loaded at run time by the toolkit, beside the exe. Without these three DLLs the movies are skipped.
$ffbin = Join-Path $loc.PORT_FFMPEG_DIR 'bin'
foreach ($dll in 'avcodec-62.dll', 'avutil-60.dll', 'swresample-6.dll') {
    Put (Join-Path $ffbin $dll) (Join-Path $GameDir $dll)
}
# AMD FSR frame generation (launcher: "Frame generation", PORT_FRAMEGEN=on; toolkit patch #127): the SDK's
# signed binaries (binary-redistribution licence, reproduced in THIRD_PARTY_NOTICES.md; never in Git),
# loaded at run time beside the exe. Without them the option stays off. The upscaler DLL is the FSR temporal
# anti-aliasing (PORT_AA=fsr, toolkit patch #155).
$ffxbin = if ($loc.PORT_FFX_BIN) { $loc.PORT_FFX_BIN } else { Join-Path $loc.MS_BASE 'fsr-sdk-2.4.0\Kits\FidelityFX\signedbin' }
foreach ($dll in 'amd_fidelityfx_loader_dx12.dll', 'amd_fidelityfx_framegeneration_dx12.dll', 'amd_fidelityfx_upscaler_dx12.dll') {
    Put (Join-Path $ffxbin $dll) (Join-Path $GameDir $dll)
}
# Intel's XeSS Frame Generation and its latency module (PORT_FRAMEGEN=xess, toolkit patch #167): the XeSS SDK's signed
# binaries, unchanged (Intel Simplified Software License, reproduced in THIRD_PARTY_NOTICES.md; never in Git).
$xessbin = if ($loc.PORT_XESS_BIN) { $loc.PORT_XESS_BIN } else { Join-Path $loc.MS_BASE 'xess-sdk-3.0.2\bin' }
foreach ($dll in 'libxess_fg.dll', 'libxell.dll') {
    Put (Join-Path $xessbin $dll) (Join-Path $GameDir $dll)
}
Put $elf106 (Join-Path $data 'EBOOT.elf')
Put $patches106 (Join-Path $data 'psarc_patches.bin')
# The same list with a distance-quality profile (launcher: "Distance quality", PORT_QUALITY=max | min;
# scripts\psarc_patch.py --edits port\psarc_edits_106.json --edits port\psarc_quality_<q>.json).
foreach ($q in 'max', 'min') {
    Put (Join-Path $repo "port\psarc_patches_106_q$q.bin") (Join-Path $data "psarc_patches_q$q.bin")
}
# Xbox button pictograms (launcher: "Button pictograms", PORT_PAD_GLYPHS=xbox; scripts\make_pad_glyphs.py).
Put (Join-Path $repo 'port\pad_glyphs_xbox.bin') (Join-Path $data 'pad_glyphs_xbox.bin')
Put (Join-Path $repo 'work\firmware\libsre\libsre_image.bin') (Join-Path $data 'libsre_image.bin')
if (-not $NoData) {
    # The save sits beside the exe, outside recomp\ (since 2026-12-04); the exe itself moves an old recomp\save there.
    if (-not (Test-Path -LiteralPath (Join-Path $data 'save'))) { Seed (Join-Path $repo 'port\gamedata') (Join-Path $GameDir 'Save') }
    Seed (Join-Path $loc.PORT_DATA_ROOT 'dev_hdd0') (Join-Path $data 'dev_hdd0') @('ms3patchv01*.psarc')
    Seed (Join-Path $loc.PORT_DATA_ROOT 'dev_hdd1') (Join-Path $data 'dev_hdd1')
    Seed (Join-Path $loc.PORT_DATA_ROOT 'shader_cache') (Join-Path $data 'shader_cache')
    Seed $loc.PS3_DEV_FLASH (Join-Path $data 'dev_flash')
}
# The update's six data archives (610 MB), where the title looks for them; only when absent. After the Seed
# above (creating the folder first would make Seed think dev_hdd0 is already there). The DISC build of the game
# must never find them there (it loads for ever): this folder holds the 1.06 build only.
$usrdir = Join-Path $data 'dev_hdd0\game\BLES00000\USRDIR'
New-Item -ItemType Directory -Force -Path $usrdir | Out-Null
foreach ($n in 1..6) {
    $name = 'ms3patchv010{0}.psarc' -f $n
    $dst = Join-Path $usrdir $name
    if (Test-Path -LiteralPath $dst) { Write-Host "  kept as it is: recomp\dev_hdd0\game\BLES00000\USRDIR\$name"; continue }
    $src = Join-Path $rpcs3Update $name
    if (-not (Test-Path -LiteralPath $src)) { throw "the update's archive is missing: $src" }
    Copy-Item -LiteralPath $src -Destination $dst
    Write-Host ("  recomp\dev_hdd0\game\BLES00000\USRDIR\{0}  ({1:N0} MB)" -f $name, ((Get-Item -LiteralPath $dst).Length / 1MB))
}
$readme = @(
    'MotorStorm: Apocalypse, PC version (static recompilation)',
    '',
    'To play: Launcher.exe (player name, local network, settings), or MotorStormApocalypse.exe directly.',
    'Both must stay at the root of the game folder, beside PS3_GAME, with msvcp140.dll,',
    'vcruntime140.dll and vcruntime140_1.dll (the Visual C++ runtime the game needs).',
    '',
    'The Save folder beside the exe holds what concerns this player only: the game''s save and trophies, the launcher''s',
    'settings (lanceur.json, settings.ini), the logs (run.log, run.prev.log). Keep it, or leave it out of a copy of the',
    'game: it is made again (empty) when missing.',
    '',
    'This recomp folder holds everything else the port adds to the game; the disc (PS3_GAME) is never modified.',
    '  dev_hdd0\, dev_hdd1\   the cache the game builds the first time it runs (may be deleted: it is rebuilt)',
    '  shader_cache\         shaders already compiled (same)',
    '  EBOOT.elf             the decrypted executable of the game''s 1.06 update (rpcs3.exe --decrypt on its EBOOT.BIN)',
    '  dev_hdd0\game\BLES00000\USRDIR\ms3patchv0101..0106.psarc   the data of the 1.06 update (more circuits and modes)',
    '  dev_flash\, libsre_image.bin   files of the PS3 firmware',
    '  psarc_patches.bin     game menus changed as they are read (LAN games, results)',
    '',
    'This folder holds the game in its 1.06 version (the disc plus the update): everybody who plays together on a',
    'network should have the same build.',
    '',
    'Every path is relative: the game folder can be moved or copied as it is to another PC.',
    'Do not distribute: MotorStormApocalypse.exe (the game''s code, recompiled), EBOOT.elf, dev_flash, libsre_image.bin.',
    '',
    '----------------------------------------------------------------------',
    '',
    'MotorStorm: Apocalypse, version PC (recompilation statique)',
    '',
    'Lancer : Launcher.exe (pseudo, reseau local, reglages), ou MotorStormApocalypse.exe directement.',
    'Les deux doivent rester a la racine du dossier du jeu, a cote de PS3_GAME, avec msvcp140.dll,',
    'vcruntime140.dll et vcruntime140_1.dll (le runtime Visual C++ dont le jeu a besoin).',
    '',
    'Le dossier Save a cote de l''exe contient ce qui ne concerne que ce joueur : la sauvegarde et les trophees, les reglages',
    'du lanceur (lanceur.json, settings.ini), les journaux (run.log, run.prev.log). A garder, ou a exclure d''une copie du',
    'jeu : il est recree (vide) s''il manque.',
    '',
    'Ce dossier recomp contient tout le reste de ce que le portage ajoute au jeu ; le disque (PS3_GAME) n''est jamais modifie.',
    '  dev_hdd0\, dev_hdd1\   le cache que le jeu construit a son premier lancement (peut etre supprime : il le refait)',
    '  shader_cache\         shaders deja compiles (idem)',
    '  EBOOT.elf             l''executable dechiffre de la mise a jour 1.06 du jeu (rpcs3.exe --decrypt sur son EBOOT.BIN)',
    '  dev_hdd0\game\BLES00000\USRDIR\ms3patchv0101..0106.psarc   les donnees de la mise a jour 1.06 (plus de circuits et de modes)',
    '  dev_flash\, libsre_image.bin   fichiers du firmware de la PS3',
    '  psarc_patches.bin     menus du jeu modifies a la lecture (parties LAN, resultats)',
    '',
    'Ce dossier contient le jeu en version 1.06 (le disque plus la mise a jour) : tous ceux qui jouent ensemble',
    'en reseau doivent avoir la meme version.',
    '',
    'Tout est en chemins relatifs : le dossier du jeu peut etre deplace ou copie tel quel sur un autre PC.',
    'A ne pas diffuser : MotorStormApocalypse.exe (le code du jeu recompile), EBOOT.elf, dev_flash, libsre_image.bin.'
)
# What the launcher compares with its own version ("your game is older than the launcher").
$version = (Get-Content -LiteralPath (Join-Path $repo 'launcher\src-tauri\tauri.conf.json') -Raw | ConvertFrom-Json).version
Set-Content -LiteralPath (Join-Path $data 'game_version.txt') -Value $version -Encoding ASCII
Write-Host "  recomp\game_version.txt ($version)"
# English first, then French, in one file (LISEZ-MOI.txt was its name before 2026-11-25).
Set-Content -LiteralPath (Join-Path $data 'README.txt') -Value $readme -Encoding ASCII
Write-Host '  recomp\README.txt'
Write-Host 'done: start Launcher.exe in the game folder.'
exit 0      # robocopy leaves 1 ("files copied") in $LASTEXITCODE
