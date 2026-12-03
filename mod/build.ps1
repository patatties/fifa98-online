# Rebuilds fifartwc.exe from the original exe + mod\patches\fifartwc.patch,
# and fifa98net.dll (LAN/Steam transports) from mod\net with the portable llvm-mingw in mod\tools\llvm-mingw.
$ErrorActionPreference = 'Stop'
$game = Split-Path -Parent $PSScriptRoot
$orig = Join-Path $game 'fifartwc_origineel.exe'
if (-not (Test-Path $orig)) { throw "Missing $orig (keep an untouched copy of the original fifartwc.exe there)" }

$tool = Join-Path $PSScriptRoot 'tools\petool'
dotnet build $tool -c Release -o (Join-Path $tool 'bin\out') --nologo -v q | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'petool build failed' }

& (Join-Path $tool 'bin\out\petool.exe') apply $orig (Join-Path $game 'fifartwc.exe') (Join-Path $PSScriptRoot 'patches\fifartwc.patch')
if ($LASTEXITCODE -ne 0) { throw 'patching failed' }

$cc = Join-Path $PSScriptRoot 'tools\llvm-mingw\bin\i686-w64-mingw32-clang.exe'
if (-not (Test-Path $cc)) { throw "Missing $cc (unpack llvm-mingw ucrt-x86_64 release to mod\tools\llvm-mingw)" }
$ErrorActionPreference = 'Continue'   # compiler warnings go to stderr
& $cc -O2 -Wall -shared -s -static -o (Join-Path $game 'fifa98net.dll') (Join-Path $PSScriptRoot 'net\fifa98net.c') -lws2_32 2>&1 | ForEach-Object { "$_" }
$ErrorActionPreference = 'Stop'
if ($LASTEXITCODE -ne 0) { throw 'fifa98net.dll build failed' }
Write-Host "built fifa98net.dll -> $game"

# Interface texts: originals are kept in _original\COMMON (first run copies the untouched files there)
$origText = Join-Path $game '_original\COMMON'
if (-not (Test-Path $origText)) {
    New-Item -ItemType Directory -Force $origText | Out-Null
    Copy-Item (Join-Path $game 'COMMON\FC*.BIN') $origText
}
& (Join-Path $tool 'bin\out\petool.exe') langpatch $origText (Join-Path $game 'COMMON') (Join-Path $PSScriptRoot 'patches\text.patch')
if ($LASTEXITCODE -ne 0) { throw 'text patch failed' }

# Title graphic of the multiplayer screens: "modem/network" -> "multiplayer", built from the game's own
# title font (glyphs from the main menu / penalty / modem titles). Original kept in _original\FEPACK.
$origFe = Join-Path $game '_original\FEPACK'
if (-not (Test-Path (Join-Path $origFe 'MODNET.ALL'))) {
    New-Item -ItemType Directory -Force $origFe | Out-Null
    Copy-Item (Join-Path $game 'FEPACK\MODNET.ALL') $origFe
}
& (Join-Path $tool 'bin\out\petool.exe') mktitle (Join-Path $origFe 'MODNET.ALL') (Join-Path $game 'FEPACK\MAINMENU.ALL') (Join-Path $game 'FEPACK\PENALTY.ALL') (Join-Path $game 'FEPACK\MODNET.ALL') multiplayer | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'title graphic failed' }
Write-Host 'built multiplayer title graphic'
