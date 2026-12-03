# Rebuilds fifartwc.exe from the original exe + mod\patches\fifartwc.patch
$ErrorActionPreference = 'Stop'
$game = Split-Path -Parent $PSScriptRoot
$orig = Join-Path $game 'fifartwc_origineel.exe'
if (-not (Test-Path $orig)) { throw "Missing $orig (keep an untouched copy of the original fifartwc.exe there)" }

$tool = Join-Path $PSScriptRoot 'tools\petool'
dotnet build $tool -c Release -o (Join-Path $tool 'bin\out') --nologo -v q | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'petool build failed' }

& (Join-Path $tool 'bin\out\petool.exe') apply $orig (Join-Path $game 'fifartwc.exe') (Join-Path $PSScriptRoot 'patches\fifartwc.patch')
if ($LASTEXITCODE -ne 0) { throw 'patching failed' }
