# Publishes a release: builds everything and uploads dist\patch\FIFA98.exe, checksums.txt and
# twofly.json as GitHub release v<mod\VERSION>. Players' FIFA98.exe updates itself to the latest
# release at its next start and checks the download against checksums.txt (AGENTS.md 6, 9).
#   .\mod\release.ps1 -Notes "What changed"      (bump mod\VERSION and twofly.json first; an existing tag is refused)
# Notes are required (TwoFly shows them as "What's new"): English, plain text, starting with what changed for the
# player, one "- " line per change under "New:", "Changed:", "Fixed:". See CLAUDE.md, "Release notes".
# The assets are staged in ..\work\release-v<version>\ for the record.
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

$twofly = Join-Path $Repo 'twofly.json'
$twoflyVersion = (Get-Content $twofly -Raw | ConvertFrom-Json).version
if ($twoflyVersion -ne $version) { throw "twofly.json says version $twoflyVersion, mod\VERSION says ${version}: update both" }

& (Join-Path $PSScriptRoot 'build.ps1') -Sign
$exe = Join-Path $Dist 'patch\FIFA98.exe'

# stage the release assets: patch FIFA98.exe, checksums.txt (SHA-256 of each asset) and twofly.json
$stage = Join-Path $Work "release-$tag"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force $stage | Out-Null
Copy-Item $exe (Join-Path $stage 'FIFA98.exe')
Copy-Item $twofly (Join-Path $stage 'twofly.json')
$sums = foreach ($name in 'FIFA98.exe', 'twofly.json') {
    "$((Get-FileHash (Join-Path $stage $name) -Algorithm SHA256).Hash.ToLower()) *$name"
}
[IO.File]::WriteAllText((Join-Path $stage 'checksums.txt'), (($sums -join "`n") + "`n"), [Text.Encoding]::ASCII)
if ($NotesFile) { Copy-Item $NotesFile (Join-Path $stage 'notes.txt') } else { [IO.File]::WriteAllText((Join-Path $stage 'notes.txt'), $Notes + "`n", [Text.Encoding]::UTF8) }

$ghArgs = @('release', 'create', $tag,
    (Join-Path $stage 'FIFA98.exe'), (Join-Path $stage 'checksums.txt'), (Join-Path $stage 'twofly.json'),
    '--repo', 'patatties/fifa98-online', '--title', "FIFA 98 Online $version")
if ($NotesFile) { $ghArgs += @('--notes-file', $NotesFile) } else { $ghArgs += @('--notes', $Notes) }
& gh @ghArgs
if ($LASTEXITCODE -ne 0) { throw 'gh release create failed' }
Write-Host "released $tag (staged in $stage)"
# the full version (whole game in one exe) goes to the PRIVATE repo patatties/full-games
& (Join-Path $PSScriptRoot 'release-full.ps1') -NoBuild
