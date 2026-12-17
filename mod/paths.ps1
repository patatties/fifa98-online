# Where things live (C:\DEV\GamesDev\AGENTS.md, section 3): this repo is C:\DEV\GamesDev\fifa-98\mod,
# the game install it builds against is ..\work\game and build output goes to ..\work\dist (never in git).
# $env:FIFA98_GAME overrides the game folder. Without a work\game next to the repo, the repo root is the game folder.
$Repo = Split-Path -Parent $PSScriptRoot
$Work = Join-Path (Split-Path -Parent $Repo) 'work'
if ($env:FIFA98_GAME) { $Game = $env:FIFA98_GAME }
elseif (Test-Path (Join-Path $Work 'game\fifartwc_origineel.exe')) { $Game = Join-Path $Work 'game' }
else { $Game = $Repo }
$Dist = if ($Game -eq $Repo) { Join-Path $Repo 'dist' } else { Join-Path $Work 'dist' }
