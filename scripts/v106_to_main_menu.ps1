# From the 1.06 title (after the key press that leaves it) to the MAIN MENU, whether the "After Party" news page comes or not.
# The page used to come at every launch and every script closed it with a blind X; on 2026-12-06 it stopped coming, the X
# opened FESTIVAL and every scripted walk ended in the prologue race. Here: X only while scripts\menu_state.py does not see the
# main menu (cursor on FESTIVAL, its first entry), and only once the picture has stayed "not the main menu" for a few seconds.
#   & scripts\v106_to_main_menu.ps1 [-Pad <pad file>]     returns $true when the main menu is on screen
# The game window must be visible. Call it where the scripts used to press X ~6 s after "LogicFullyActive [AnnouncementDisplayLogic]".
param([string]$Pad = (Join-Path $env:TEMP 'motorstorm_pad.txt'))
$check = Join-Path $PSScriptRoot 'menu_state.py'
function Test-Main { & python $check | Out-Null; return ($LASTEXITCODE -eq 0) }
function Press-X {
    for ($try = 0; ; $try++) {
        try { [IO.File]::WriteAllText($Pad, '0x4000 8'); break } catch { if ($try -ge 50) { throw }; Start-Sleep -Milliseconds 20 }
    }
    Start-Sleep -Milliseconds 400
    try { [IO.File]::WriteAllText($Pad, '') } catch { }
}
$other = 0; $pressed = 0
$t = Get-Date
while (((Get-Date) - $t).TotalSeconds -lt 60) {
    if (Test-Main) { Write-Host "[v106_to_main_menu] main menu ($pressed X)"; return $true }
    $other++
    if ($other -ge 3 -and $pressed -lt 2) { Press-X; $pressed++; $other = 0; Start-Sleep 6 } else { Start-Sleep 2 }
}
Write-Warning "[v106_to_main_menu] main menu not seen after 60 s ($pressed X)"
return $false
