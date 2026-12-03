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
G 0 click 448 326; W                  # Host Game -> Match Select (choose the type first)
G 0 click 540 142; Start-Sleep 4      # Friendly -> the mod hosts the game -> lobby
G 0 shot A_host

G 1 start; G 1 tomenu
G 1 click 140 104; W                  # Multiplayer (game browser)
function Bright([string]$rgb) { ($rgb -split ' ' | ForEach-Object { [int]$_ } | Measure-Object -Minimum).Minimum -gt 150 }
function GameListed { foreach ($x in 118, 124, 130, 136, 142, 148) { if (Bright (G 1 pixel $x 117)) { return $true } }; $false }
for ($k = 0; $k -lt 20 -and -not (GameListed); $k++) { Start-Sleep -Milliseconds 500 }   # wait for the host's game in the list
G 1 shot B_browser
for ($try = 1; $try -le 3; $try++) {
    G 1 click 210 116 | Out-Null; Start-Sleep -Milliseconds 700     # select the first game
    G 1 click 205 326 | Out-Null; Start-Sleep 4                      # Join Game
    if (-not (GameListed)) { break }                                 # browser list gone: we are in the lobby
    G 1 click 465 262 | Out-Null; Start-Sleep 1                      # close a possible error box (OK) and retry
}
G 1 shot B_lobby
G 0 shot A_lobby



