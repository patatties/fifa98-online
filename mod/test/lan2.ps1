# Two instances on this PC, side by side: A (left) hosts, B (right) finds the game and joins.
# Intros are skipped with space (fifa.ps1 tomenu); FIFA98_MULTI=1 allows the second instance.
param([double]$wait = 1.5)
$s = Join-Path $PSScriptRoot 'fifa.ps1'
$env:FIFA98_MULTI = '1'
function G([int]$idx) { $env:FIFA_IDX = $idx; powershell -NoProfile -File $s @args }
function W { Start-Sleep -Milliseconds ([int]($wait * 1000)) }

G 0 stop | Out-Null
G 0 start; G 0 tomenu
G 0 click 140 104; W                  # Main menu > Multiplayer (game browser)
G 0 click 448 326; W                  # Host Game -> lobby
G 0 shot A_host

G 1 start; G 1 tomenu
G 1 click 140 104; W; W; W            # Multiplayer; give discovery a moment
G 1 shot B_browser
G 1 click 210 116; W                  # first game in the list
G 1 click 205 326; W; W               # Join Game
G 1 shot B_lobby
G 0 shot A_lobby
