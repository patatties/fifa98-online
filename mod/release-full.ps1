# Builds dist\full\FIFA98.exe (the whole game in one file, EA's files inside) and puts it in the PRIVATE
# repo patatties/full-games, release "fifa98" (replaced each time). Never upload it anywhere public.
#   .\mod\release-full.ps1          (commit first: the release notes name the commit)
param([switch]$NoBuild)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'paths.ps1')   # sets $Repo, $Game, $Work, $Dist
$target = 'patatties/full-games'
$tag = 'fifa98'

$vis = gh repo view $target --json visibility --jq .visibility
if ($vis -ne 'PRIVATE') { throw "$target is $vis, not PRIVATE: not uploading" }
if (git -C $repo status --porcelain) { throw 'Commit your changes first' }

if (-not $NoBuild) { & (Join-Path $PSScriptRoot 'build.ps1') -Sign }
$exe = Join-Path $Dist 'full\FIFA98.exe'
$version = (Get-Content (Join-Path $PSScriptRoot 'VERSION') -Raw).Trim()
$commit = git -C $repo rev-parse --short HEAD
$notes = "FIFA 98 $version (fifa98-online $commit), built $(Get-Date -Format 'yyyy-MM-dd HH:mm'). Whole game in one exe: start it, saves in Documents\My Games\FIFA 98."

$ErrorActionPreference = 'Continue'
gh release view $tag --repo $target 2>&1 | Out-Null
$exists = $LASTEXITCODE -eq 0
$ErrorActionPreference = 'Stop'
if ($exists) {
    gh release upload $tag $exe --repo $target --clobber
    if ($LASTEXITCODE -ne 0) { throw 'upload failed' }
    gh release edit $tag --repo $target --title "FIFA 98 $version" --notes $notes | Out-Null
} else {
    gh release create $tag $exe --repo $target --title "FIFA 98 $version" --notes $notes
    if ($LASTEXITCODE -ne 0) { throw 'release failed' }
}
"uploaded FIFA98.exe $version ($commit) to $target release '$tag'"

# the repack end product also lives in C:\DEV\GamesDev\fifa-98\repack\dist (outside git)
$repackDist = Join-Path (Split-Path -Parent $Repo) 'repack\dist'
New-Item -ItemType Directory -Force $repackDist | Out-Null
Copy-Item $exe (Join-Path $repackDist 'FIFA98.exe') -Force
"copied FIFA98.exe to $repackDist"

# and a copy next to the other games in OneDrive\Games\Games (C:\DEV\GamesDev\AGENTS.md 3.1); one exe, so loose in that folder
$od = @($env:OneDriveCommercial, $env:OneDriveConsumer, $env:OneDrive, (Join-Path $env:USERPROFILE 'OneDrive')) |
    Where-Object { $_ -and (Test-Path (Join-Path $_ 'Games\Games')) } | Select-Object -First 1
if (-not $od) { throw 'OneDrive\Games\Games not found' }
$dest = Join-Path $od 'Games\Games'
New-Item -ItemType Directory -Force $dest | Out-Null
$target = Join-Path $dest (Split-Path -Leaf $exe)
Get-ChildItem $dest -Filter '*.old-*' -ErrorAction SilentlyContinue | Remove-Item -ErrorAction SilentlyContinue   # left by earlier runs
try { Copy-Item $exe $target -Force -ErrorAction Stop }
catch {
    # the game is running from it: a running exe can be renamed, then the new one goes in its place
    $old = "$target.old-$(Get-Date -Format yyyyMMddHHmmss)"
    Move-Item $target $old -ErrorAction Stop
    Copy-Item $exe $target -Force -ErrorAction Stop
    "the old exe was in use: renamed to $(Split-Path -Leaf $old) (removed at the next run)"
}
"copied $(Split-Path -Leaf $exe) to $dest"
