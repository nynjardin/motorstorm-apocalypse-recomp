# Moves the made-up wheel and controller of port\wheel_sdl.cpp (WHEEL_VIRTUAL=<file>, PORT_WHEEL=auto): the whole path of a
# real wheel, SDL included, without the hardware. For the game's own side only, PORT_WHEEL=fake + wheel_press.ps1.
#   scripts\wheel_virtual.ps1 -Pad 'cross 5','down 1' [-Shot <png>]    controller presses, seconds after each
#   scripts\wheel_virtual.ps1 -Button 'cross 5','up 1'                 wheel presses
#   scripts\wheel_virtual.ps1 -Hold '-9000 32767 -32768 32767'         raw axes held (steering, axis 1, 2, 3)
#   scripts\wheel_virtual.ps1 -Unplug  /  -Plug
param([string[]]$Pad = @(), [string[]]$Button = @(), [string]$Hold = '', [switch]$Unplug, [switch]$Plug, [string]$Shot = '',
      [string]$Rest = '0 32767 32767 32767', [string]$File = $env:WHEEL_VIRTUAL)
if (-not $File) { throw 'give -File or set WHEEL_VIRTUAL (the same file as the running game)' }
$padBits = @{ cross=0x1; circle=0x2; square=0x4; triangle=0x8; select=0x10; start=0x40; l3=0x80; r3=0x100; l1=0x200; r1=0x400; up=0x800; down=0x1000; left=0x2000; right=0x4000 }
$wheelBits = @{ cross=0x1; square=0x2; circle=0x4; triangle=0x8; r1=0x10; l1=0x20; r2=0x40; l2=0x80; select=0x100; start=0x200; r3=0x400; l3=0x800 }
$hats = @{ up=1; right=2; down=4; left=8 }
function Set-State([string]$wheel, [string]$controller) {
    for ($t = 0; ; $t++) { try { [IO.File]::WriteAllText($File, "$wheel`n$controller`n"); break } catch { if ($t -ge 50) { throw }; Start-Sleep -Milliseconds 10 } }
}
$idle = "w $Rest 0 0"; $padIdle = 'p 0 0 0 0'
if ($Unplug) { Set-State 'x' $padIdle; Start-Sleep 1 }
if ($Plug) { Set-State $idle $padIdle; Start-Sleep 1 }
$wheelNow = if ($Unplug) { 'x' } else { $idle }
foreach ($x in $Pad) {
    $a = $x -split ' '
    if (-not $padBits.ContainsKey($a[0])) { throw "unknown press '$($a[0])'" }
    Set-State $wheelNow ('p {0:x} 0 0 0' -f $padBits[$a[0]]); Start-Sleep -Milliseconds 150
    Set-State $wheelNow $padIdle; Start-Sleep -Milliseconds ([int]([double]$a[1] * 1000))
}
foreach ($x in $Button) {
    $a = $x -split ' '
    if ($hats.ContainsKey($a[0])) { Set-State "w $Rest 0 $($hats[$a[0]])" $padIdle }
    elseif ($wheelBits.ContainsKey($a[0])) { Set-State ('w {0} {1:x} 0' -f $Rest, $wheelBits[$a[0]]) $padIdle }
    else { throw "unknown press '$($a[0])'" }
    Start-Sleep -Milliseconds 150
    Set-State $idle $padIdle; Start-Sleep -Milliseconds ([int]([double]$a[1] * 1000))
}
if ($Hold) { Set-State "w $Hold 0 0" $padIdle }
if ($Shot) { & (Join-Path $PSScriptRoot 'screenshot.ps1') -Out $Shot }
