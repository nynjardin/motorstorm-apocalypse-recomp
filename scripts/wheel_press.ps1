# Drives the fake wheel of port\usb_wheel.cpp (PORT_WHEEL=fake, WHEEL_FILE=<file>) in the running game.
#   scripts\wheel_press.ps1 -P '1 8 5','0 4 1' [-Shot <png>]     buttons (hex), hat (0 up, 2 right, 4 down, 6 left, 8 none), seconds after
#   scripts\wheel_press.ps1 -Hold '-600 500 0 0' [-Shot <png>]   steering -1000..1000, throttle, brake, clutch 0..1000, held until the next call
# Buttons: 1 cross, 2 square, 4 circle, 8 triangle, 10 R1, 20 L1, 40 R2, 80 L2, 100 select, 200 start.
# With the wheel plugged in, the wheel is player 1: the scripted pad (PAD_FILE) no longer goes through the menus.
param([string[]]$P = @(), [string]$Hold = '', [string]$Shot = '', [string]$File = $env:WHEEL_FILE)
if (-not $File) { throw 'give -File or set WHEEL_FILE (the same file as the running game)' }
function Set-Wheel([string]$s) {
    for ($t = 0; ; $t++) { try { [IO.File]::WriteAllText($File, $s); break } catch { if ($t -ge 50) { throw }; Start-Sleep -Milliseconds 10 } }
}
foreach ($x in $P) {
    $a = $x -split ' '
    Set-Wheel "0 0 0 0 $($a[0]) $($a[1])"; Start-Sleep -Milliseconds 150
    Set-Wheel '0 0 0 0 0 8'; Start-Sleep -Milliseconds ([int]([double]$a[2] * 1000))
}
if ($Hold) { Set-Wheel "$Hold 0 8" }
if ($Shot) { & (Join-Path $PSScriptRoot 'screenshot.ps1') -Out $Shot }
