# Two instances on this PC: A hosts (Initiate Network Game), B opens Network Connect and looks for games.
$s = Join-Path $PSScriptRoot 'fifa.ps1'
function F { param([int]$idx) $env:FIFA_IDX = $idx; powershell -NoProfile -File $s @args }
$env:FIFA98_MULTI = '1'

function To-NetConnect([int]$idx) {
  $env:FIFA_IDX = $idx
  powershell -NoProfile -File $s click 320 240; Start-Sleep 6        # skip title
  powershell -NoProfile -File $s click 140 104; Start-Sleep 1
  powershell -NoProfile -File $s click 140 104; Start-Sleep 5        # Modem/Network
  powershell -NoProfile -File $s click 295 241; Start-Sleep 5        # Network Connect
}

$env:FIFA_IDX = 0; powershell -NoProfile -File $s start; Start-Sleep 14
To-NetConnect 0
$env:FIFA_IDX = 0; powershell -NoProfile -File $s click 448 326; Start-Sleep 4   # Initiate
powershell -NoProfile -File $s shot A_host

powershell -NoProfile -File $s start; Start-Sleep 14
To-NetConnect 1
Start-Sleep 6
$env:FIFA_IDX = 1; powershell -NoProfile -File $s shot B_netconnect
# B joins the first game in the list
$env:FIFA_IDX = 1; powershell -NoProfile -File $s click 210 116; Start-Sleep 2
powershell -NoProfile -File $s click 205 326; Start-Sleep 6
powershell -NoProfile -File $s shot B_join
$env:FIFA_IDX = 0; powershell -NoProfile -File $s shot A_after_join
