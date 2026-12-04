# Full-game check (2 players per game): run lan2.ps1 first (A hosts, B joined), then C opens the game browser.
# A full game must not be listed for C, and a join from C must be refused by A ("game full" in A's log).
param([double]$wait = 1.5)
$s = Join-Path $PSScriptRoot 'fifa.ps1'
$env:FIFA98_MULTI = '1'
function G([int]$idx) { $env:FIFA_IDX = $idx; powershell -NoProfile -File $s @args }
G 2 start; G 2 tomenu
G 2 click 140 104; Start-Sleep 8      # Multiplayer (game browser); give the list time to fill
G 2 shot C_browser
