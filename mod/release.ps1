# Publishes a release: builds everything and uploads dist\patch\FIFA98.exe as GitHub release v<mod\VERSION>.
# Players' FIFA98.exe updates itself to the latest release at its next start.
#   .\mod\release.ps1 -Notes "What changed"      (bump mod\VERSION first; an existing tag is refused)
# Notes are required (TwoFly shows them as "What's new"): English, plain text, starting with what changed for the
# player, one "- " line per change under "New:", "Changed:", "Fixed:". See CLAUDE.md, "Release notes".
param([string]$Notes = '', [string]$NotesFile = '')
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'paths.ps1')   # sets $Repo, $Game, $Work, $Dist
$version = (Get-Content (Join-Path $PSScriptRoot 'VERSION') -Raw).Trim()
$tag = "v$version"
if (-not $Notes -and -not $NotesFile) { throw 'Give the release notes (-NotesFile or -Notes): what changed for the player, see CLAUDE.md' }

$ErrorActionPreference = 'Continue'
& gh release view $tag --repo patatties/fifa98-online 2>&1 | Out-Null
$exists = $LASTEXITCODE -eq 0
$ErrorActionPreference = 'Stop'
if ($exists) { throw "Release $tag exists already: raise mod\VERSION first" }
if (git -C $Repo status --porcelain) { throw 'Commit your changes first (the release is built from what is in git)' }

& (Join-Path $PSScriptRoot 'build.ps1')
$exe = Join-Path $Dist 'patch\FIFA98.exe'

$ghArgs = @('release', 'create', $tag, $exe, '--repo', 'patatties/fifa98-online', '--title', "FIFA 98 Online $version")
if ($NotesFile) { $ghArgs += @('--notes-file', $NotesFile) } else { $ghArgs += @('--notes', $Notes) }
& gh @ghArgs
if ($LASTEXITCODE -ne 0) { throw 'gh release create failed' }
Write-Host "released $tag"
# the full version (whole game in one exe) goes to the PRIVATE repo patatties/full-games
& (Join-Path $PSScriptRoot 'release-full.ps1') -NoBuild
