# Publishes a release: builds everything and uploads dist\patch\FIFA98.exe as GitHub release v<mod\VERSION>.
# Players' FIFA98.exe updates itself to the latest release at its next start.
#   .\mod\release.ps1 -Notes "What changed"      (bump mod\VERSION first; an existing tag is refused)
param([string]$Notes = '', [string]$NotesFile = '')
$ErrorActionPreference = 'Stop'
$game = Split-Path -Parent $PSScriptRoot
$version = (Get-Content (Join-Path $PSScriptRoot 'VERSION') -Raw).Trim()
$tag = "v$version"

$ErrorActionPreference = 'Continue'
& gh release view $tag --repo patatties/fifa98-online 2>&1 | Out-Null
$exists = $LASTEXITCODE -eq 0
$ErrorActionPreference = 'Stop'
if ($exists) { throw "Release $tag exists already: raise mod\VERSION first" }
if (git -C $game status --porcelain) { throw 'Commit your changes first (the release is built from what is in git)' }

& (Join-Path $PSScriptRoot 'build.ps1')
$exe = Join-Path $game 'dist\patch\FIFA98.exe'

$ghArgs = @('release', 'create', $tag, $exe, '--repo', 'patatties/fifa98-online', '--title', "FIFA 98 Online $version")
if ($NotesFile) { $ghArgs += @('--notes-file', $NotesFile) } elseif ($Notes) { $ghArgs += @('--notes', $Notes) } else { $ghArgs += '--generate-notes' }
& gh @ghArgs
if ($LASTEXITCODE -ne 0) { throw 'gh release create failed' }
Write-Host "released $tag"
# the full version (whole game in one exe) goes to the PRIVATE repo patatties/full-games
& (Join-Path $PSScriptRoot 'release-full.ps1') -NoBuild
