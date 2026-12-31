# Rebuilds fifartwc.exe from the original exe + mod\patches\fifartwc.patch,
# and fifa98net.dll (LAN/Steam transports) from mod\net with the portable llvm-mingw in mod\tools\llvm-mingw.
# -Sign: a release, our fifa98net.dll is signed before it is packed
param([switch]$Sign, [string]$SignTool = "C:\DEV\GamesDev\twofly\tools\sign.ps1")
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'paths.ps1')   # sets $Repo, $Game, $Work, $Dist
$orig = Join-Path $game 'fifartwc_origineel.exe'
if (-not (Test-Path $orig)) { throw "Missing $orig (keep an untouched copy of the original fifartwc.exe there)" }

$tool = Join-Path $PSScriptRoot 'tools\petool'
dotnet build $tool -c Release -o (Join-Path $tool 'bin\out') --nologo -v q | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'petool build failed' }

# Everything is built in mod\build first and then copied into the game folder; a file that is in use
# (game running) is skipped with a warning, the rest of the build goes on.
$out = Join-Path $PSScriptRoot 'build'
New-Item -ItemType Directory -Force $out, (Join-Path $out 'COMMON'), (Join-Path $out 'FEPACK') | Out-Null
function Install-Built($src, $dst) {
    if ((Test-Path $dst) -and ((Get-FileHash $src).Hash -eq (Get-FileHash $dst).Hash)) { return }
    try { Copy-Item $src $dst -Force -ErrorAction Stop } catch { Write-Warning "$dst is in use (game running?), not updated" }
}

& (Join-Path $tool 'bin\out\petool.exe') apply $orig (Join-Path $out 'fifartwc.exe') (Join-Path $PSScriptRoot 'patches\fifartwc.patch')
if ($LASTEXITCODE -ne 0) { throw 'patching failed' }
Install-Built (Join-Path $out 'fifartwc.exe') (Join-Path $game 'fifartwc.exe')

$cc = Join-Path $PSScriptRoot 'tools\llvm-mingw\bin\i686-w64-mingw32-clang.exe'
if (-not (Test-Path $cc)) { throw "Missing $cc (unpack llvm-mingw ucrt-x86_64 release to mod\tools\llvm-mingw)" }
$version = (Get-Content (Join-Path $PSScriptRoot 'VERSION') -Raw).Trim()   # release version (mod\VERSION)
$ErrorActionPreference = 'Continue'   # compiler warnings go to stderr
& $cc -O2 -Wall -shared -s -static "-DFIFA98_VERSION_RAW=$version" -o (Join-Path $out 'fifa98net.dll') (Join-Path $PSScriptRoot 'net\fifa98net.c') -lws2_32 -lshlwapi -lshell32 -lwinmm 2>&1 | ForEach-Object { "$_" }
$ErrorActionPreference = 'Stop'
if ($LASTEXITCODE -ne 0) { throw 'fifa98net.dll build failed' }
if ($Sign) {
    # Our own program is signed before anything is packed or hashed: every byte written to it later breaks the signature.
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $SignTool (Join-Path $out 'fifa98net.dll')
    if ($LASTEXITCODE) { throw "signing failed or is not set up (exit $LASTEXITCODE): no release without signatures" }
}
Install-Built (Join-Path $out 'fifa98net.dll') (Join-Path $game 'fifa98net.dll')
Write-Host 'built fifa98net.dll'

# Interface texts: originals are kept in _original\COMMON (first run copies the untouched files there)
$origText = Join-Path $game '_original\COMMON'
if (-not (Test-Path $origText)) {
    New-Item -ItemType Directory -Force $origText | Out-Null
    Copy-Item (Join-Path $game 'COMMON\FC*.BIN') $origText
}
& (Join-Path $tool 'bin\out\petool.exe') langpatch $origText (Join-Path $out 'COMMON') (Join-Path $PSScriptRoot 'patches\text.patch')
if ($LASTEXITCODE -ne 0) { throw 'text patch failed' }
foreach ($f in Get-ChildItem (Join-Path $out 'COMMON')) { Install-Built $f.FullName (Join-Path $game "COMMON\$($f.Name)") }

# Title graphic of the multiplayer screens: "modem/network" -> "multiplayer", built from the game's own
# title font (glyphs from the main menu / penalty / modem titles). Original kept in _original\FEPACK.
$origFe = Join-Path $game '_original\FEPACK'
if (-not (Test-Path (Join-Path $origFe 'MODNET.ALL'))) {
    New-Item -ItemType Directory -Force $origFe | Out-Null
    Copy-Item (Join-Path $game 'FEPACK\MODNET.ALL') $origFe
}
if (-not (Test-Path (Join-Path $origFe 'MAINMENU.ALL'))) {
    New-Item -ItemType Directory -Force $origFe | Out-Null
    Copy-Item (Join-Path $game 'FEPACK\MAINMENU.ALL') $origFe
}
& (Join-Path $tool 'bin\out\petool.exe') mktitle (Join-Path $origFe 'MODNET.ALL') (Join-Path $game 'FEPACK\MAINMENU.ALL') (Join-Path $game 'FEPACK\PENALTY.ALL') (Join-Path $out 'FEPACK\MODNET.ALL') multiplayer | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'title graphic failed' }
Install-Built (Join-Path $out 'FEPACK\MODNET.ALL') (Join-Path $game 'FEPACK\MODNET.ALL')
Write-Host 'built multiplayer title graphic'

# Small mod version in the main menu: stamped into the red panel behind the EA logo (menulogo.fsh of
# MAINMENU.ALL), like part of the menu artwork, so it shows in every mode and at every resolution.
$modVer = "mod v$version"
& (Join-Path $tool 'bin\out\petool.exe') stamp (Join-Path $origFe 'MAINMENU.ALL') menulogo.fsh (Join-Path $out 'FEPACK\MAINMENU.ALL') $modVer 240 35 11 | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'version label failed' }
Install-Built (Join-Path $out 'FEPACK\MAINMENU.ALL') (Join-Path $game 'FEPACK\MAINMENU.ALL')
Write-Host "built main menu version label ($modVer)"

# ---- FIFA98.exe: launcher + archive (mod/launcher, mod/net/pak.h, mod/net/vfs.c), output in dist\ (never in git)
# dist\full\FIFA98.exe   the whole game in one exe (EA files inside: for yourself, not for sharing)
# dist\patch\FIFA98.exe  only our work + changes to EA files as diffs; put it next to the original fifartwc.exe
$launcherDir = Join-Path $PSScriptRoot 'launcher'
$launcherExe = Join-Path $launcherDir 'build\FIFA98-launcher.exe'
New-Item -ItemType Directory -Force (Split-Path $launcherExe) | Out-Null
$ErrorActionPreference = 'Continue'
$version = (Get-Content (Join-Path $PSScriptRoot 'VERSION') -Raw).Trim()
$res = Join-Path $launcherDir 'build\launcher-res.o'     # icon + version resource (version from mod\VERSION)
$vv = @($version -split '\.' | ForEach-Object { [int]($_ -replace '[^0-9].*$', '') })
while ($vv.Count -lt 4) { $vv += 0 }
$verNum = $vv[0..3] -join ','
$rcText = @"
1 ICON "fifa98.ico"
1 VERSIONINFO
FILEVERSION $verNum
PRODUCTVERSION $verNum
FILEFLAGSMASK 0x3fL
FILEFLAGS 0x0L
FILEOS 0x40004L
FILETYPE 0x1L
FILESUBTYPE 0x0L
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904B0"
    BEGIN
      VALUE "CompanyName", "patatties"
      VALUE "FileDescription", "FIFA 98 Online"
      VALUE "FileVersion", "$version"
      VALUE "InternalName", "FIFA98"
      VALUE "OriginalFilename", "FIFA98.exe"
      VALUE "ProductName", "FIFA 98 Online"
      VALUE "ProductVersion", "$version"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x409, 1200
  END
END
"@
Set-Content (Join-Path $launcherDir 'build\launcher.rc') $rcText -Encoding ASCII
Push-Location $launcherDir   # llvm-rc finds fifa98.ico relative to the current folder
& (Join-Path $PSScriptRoot 'tools\llvm-mingw\bin\i686-w64-mingw32-windres.exe') 'build\launcher.rc' -o $res 2>&1 | ForEach-Object { "$_" }
Pop-Location
if ($LASTEXITCODE -ne 0) { $ErrorActionPreference = 'Stop'; throw 'launcher resources failed' }
# the signed update list (updatelist.h, C++)
$updlist = Join-Path $launcherDir 'build\updlist.o'
& ($cc -replace 'clang\.exe$', 'clang++.exe') -O2 -Wall -Wextra -Wno-unused-function -c -o $updlist (Join-Path $launcherDir 'updlist.cpp') 2>&1 | ForEach-Object { "$_" }
if ($LASTEXITCODE -ne 0) { $ErrorActionPreference = 'Stop'; throw 'updlist.cpp build failed' }
& $cc -O2 -Wall -mwindows -s -static "-DFIFA98_VERSION_RAW=$version" -o $launcherExe (Join-Path $launcherDir 'launcher.c') $updlist $res -lshell32 -lwinhttp -lbcrypt -lc++ -lunwind 2>&1 | ForEach-Object { "$_" }
$ErrorActionPreference = 'Stop'
if ($LASTEXITCODE -ne 0) { throw 'launcher build failed' }

$ours = 'fifa98net.dll', 'steam_api.dll', 'DDraw.dll', 'D3DImm.dll', 'Glide.dll', 'Glide2x.dll', 'Glide3x.dll',
        'dgVoodoo.conf', 'dsound.dll', 'dsoal-aldrv.dll', 'alsoft.ini'
$dataDirs = 'AUDIO', 'COMM', 'COMMON', 'FEPACK', 'INGAME', 'Video', 'thrash'
function Rel($f) { $f.FullName.Substring($game.Length + 1) }

# full build: every game file, the modded ones as they are now in the game folder
$m = @()
function Src($f) {
    # a running test (mod/test/fifa.ps1) switches dgVoodoo.conf to windowed; the real one is kept aside
    if ($f -eq 'dgVoodoo.conf' -and (Test-Path (Join-Path $game 'dgVoodoo.conf.fullscreen'))) { return Join-Path $game 'dgVoodoo.conf.fullscreen' }
    $b = Join-Path $out $f; if (Test-Path $b) { $b } else { Join-Path $game $f }
}
foreach ($f in $ours + 'fifartwc.exe', 'EACSND.dll') { $m += "raw|$f|$(Src $f)|x" }
# the untouched originals of the EA files we change: the full build's self-update applies a new release's
# diffs to them (mod/launcher/launcher.c, full_rewrite). Never extracted, never read by the game.
$m += "raw|_original\fifartwc.exe|$(Join-Path $game 'fifartwc_origineel.exe')"
foreach ($f in Get-ChildItem (Join-Path $game '_original\COMMON') -File) { $m += "raw|_original\COMMON\$($f.Name)|$($f.FullName)" }
foreach ($f in 'MODNET.ALL', 'MAINMENU.ALL') { $m += "raw|_original\FEPACK\$f|$(Join-Path $game "_original\FEPACK\$f")" }
foreach ($d in $dataDirs) {
    foreach ($f in Get-ChildItem (Join-Path $game $d) -Recurse -File) {
        $x = if ($d -eq 'thrash') { '|x' } else { '' }
        $m += "raw|$(Rel $f)|$(Src (Rel $f))$x"
    }
}
$manFull = Join-Path $launcherDir 'build\full.manifest'; Set-Content $manFull $m -Encoding utf8
# patch build: our files + diffs against the originals
$m = @()
foreach ($f in $ours) { $m += "raw|$f|$(Src $f)|x" }
$m += "diff|fifartwc.exe|$(Join-Path $game 'fifartwc_origineel.exe')|$(Src 'fifartwc.exe')|x"
$m += 'orig|EACSND.dll|x'
foreach ($f in Get-ChildItem (Join-Path $game 'thrash') -File) { $m += "orig|$(Rel $f)|x" }
foreach ($f in Get-ChildItem (Join-Path $game '_original\COMMON') -File) { $m += "diff|COMMON\$($f.Name)|$($f.FullName)|$(Src "COMMON\$($f.Name)")" }
$m += "diff|FEPACK\MODNET.ALL|$(Join-Path $game '_original\FEPACK\MODNET.ALL')|$(Src 'FEPACK\MODNET.ALL')"
$m += "diff|FEPACK\MAINMENU.ALL|$(Join-Path $game '_original\FEPACK\MAINMENU.ALL')|$(Src 'FEPACK\MAINMENU.ALL')"
$manPatch = Join-Path $launcherDir 'build\patch.manifest'; Set-Content $manPatch $m -Encoding utf8

foreach ($kind in 'full', 'patch') {
    $outDir = Join-Path $Dist $kind; New-Item -ItemType Directory -Force $outDir | Out-Null
    & (Join-Path $tool 'bin\out\petool.exe') pack $launcherExe (Join-Path $outDir 'FIFA98.exe') $kind (Join-Path $launcherDir "build\$kind.manifest")
    if ($LASTEXITCODE -ne 0) { throw "pack $kind failed" }
}

