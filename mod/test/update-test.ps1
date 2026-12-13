# Self-update of FIFA98.exe against a fake GitHub on this PC (no internet, nothing is published):
# a local web server answers the releases/latest question with tag v99.0.0 and serves dist\patch\FIFA98.exe
# as its asset, with its SHA-256 digest. FIFA98_UPDATE_URL points the launchers there.
#  1. full build: --update-only rewrites the copy (new launcher + our files from the download, EA files kept),
#     exit 0, version.txt 99.0.0; every file in the new archive has the expected CRC; the copy still opens
#  2. a wrong SHA-256: exit 1, the exe is not touched
#  3. patch build: --update-only swaps in the download, exit 0
#  4. the updated full exe starts the game (windowed, quiet, 10% volume), then it is closed again
# Needs dist\full and dist\patch from mod\build.ps1. Works on copies in %TEMP%\fifa98-update-test.
param([int]$port = 47198, [switch]$NoGame)
$ErrorActionPreference = 'Stop'
. (Join-Path (Split-Path -Parent $PSScriptRoot) 'paths.ps1')   # sets $Repo, $Game, $Work, $Dist
$work = Join-Path $env:TEMP 'fifa98-update-test'
$saves = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'My Games\FIFA 98'
$log = Join-Path $saves 'logs\update.log'
$fail = 0
function Check($ok, $what) { if ($ok) { "PASS $what" } else { "FAIL $what"; $script:fail++ } }

$full = Join-Path $Dist 'full\FIFA98.exe'; $patch = Join-Path $Dist 'patch\FIFA98.exe'
foreach ($f in $full, $patch) { if (-not (Test-Path $f)) { throw "$f missing: run mod\build.ps1 first" } }
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$work\full", "$work\patch", "$work\www" | Out-Null
Copy-Item $full "$work\full\FIFA98.exe"; Copy-Item $patch "$work\patch\FIFA98.exe"; Copy-Item $patch "$work\www\FIFA98.exe"
$sha = (Get-FileHash "$work\www\FIFA98.exe" -Algorithm SHA256).Hash.ToLower()
function Json($digest) {
    '{"tag_name":"v99.0.0","name":"FIFA 98 Online 99.0.0","assets":[{"url":"x","name":"FIFA98.exe","uploader":{"login":"x"},' +
    '"size":1,"digest":"sha256:' + $digest + '","browser_download_url":"http://localhost:' + $port + '/FIFA98.exe"}]}'
}
Set-Content "$work\www\good.json" (Json $sha) -NoNewline
Set-Content "$work\www\bad.json" (Json ('0' * 64)) -NoNewline

# the fake GitHub: a small web server in a background job (http://localhost needs no admin rights)
$server = Start-Job -ArgumentList $port, "$work\www" -ScriptBlock {
    param($port, $www)
    $l = [Net.HttpListener]::new(); $l.Prefixes.Add("http://localhost:$port/"); $l.Start()
    while (-not (Test-Path "$www\stop")) {
        $t = $l.GetContextAsync(); while (-not $t.Wait(250)) { if (Test-Path "$www\stop") { break } }
        if (-not $t.IsCompleted) { break }
        $c = $t.Result; $f = Join-Path $www $c.Request.Url.AbsolutePath.TrimStart('/')
        if (Test-Path $f -PathType Leaf) { $b = [IO.File]::ReadAllBytes($f); $c.Response.OutputStream.Write($b, 0, $b.Length) } else { $c.Response.StatusCode = 404 }
        $c.Response.Close()
    }
    $l.Stop()
}
Start-Sleep 1

# the archive table of a FIFA98.exe (see mod/net/pak.h): name -> kind, flags, result CRC
function Pak($path) {
    $fs = [IO.File]::OpenRead($path); $r = [IO.BinaryReader]::new($fs)
    $fs.Seek(-24, 'End') | Out-Null
    $magic = [Text.Encoding]::ASCII.GetString($r.ReadBytes(8)); $dir = $r.ReadUInt64(); $count = $r.ReadUInt32(); $mode = $r.ReadUInt32()
    if ($magic -ne 'F98PAK01') { $fs.Close(); throw "$path has no archive" }
    $fs.Seek([long]$dir, 'Begin') | Out-Null
    $raw = for ($i = 0; $i -lt $count; $i++) {
        [pscustomobject]@{ no = $r.ReadUInt32(); nl = $r.ReadUInt16(); kind = $r.ReadByte(); flags = $r.ReadByte(); off = $r.ReadUInt64()
                           dsize = $r.ReadUInt32(); size = $r.ReadUInt32(); ocrc = $r.ReadUInt32(); rcrc = $r.ReadUInt32() }
    }
    $t = @{}
    foreach ($e in $raw) { $fs.Seek([long]$e.no, 'Begin') | Out-Null; $t[[Text.Encoding]::ASCII.GetString($r.ReadBytes($e.nl))] = $e }
    $fs.Close()
    [pscustomobject]@{ mode = $mode; e = $t }
}

try {
    # ---- 1. full build
    $env:FIFA98_UPDATE_URL = "http://localhost:$port/good.json"
    $p = Start-Process "$work\full\FIFA98.exe" -ArgumentList '--update-only' -PassThru -Wait
    Check ($p.ExitCode -eq 0) "full --update-only: exit $($p.ExitCode) (want 0)"
    Get-Content $log -Tail 4 | ForEach-Object { "  log: $_" }
    Check ((Get-Content (Join-Path $saves 'version.txt')) -eq '99.0.0') "version.txt says 99.0.0"
    Check (-not (Test-Path "$work\full\FIFA98.exe.new")) "no FIFA98.exe.new left"
    $before = Pak $full; $after = Pak "$work\full\FIFA98.exe"; $pp = Pak $patch
    $bad = @()
    foreach ($n in $before.e.Keys) {
        $want = if ($pp.e[$n] -and $pp.e[$n].kind -ne 2) { $pp.e[$n].rcrc } else { $before.e[$n].rcrc }
        if (-not $after.e[$n] -or $after.e[$n].rcrc -ne $want -or $after.e[$n].kind -ne 0) { $bad += $n }
    }
    Check ($after.mode -eq 0 -and $after.e.Count -eq $before.e.Count -and $bad.Count -eq 0) "new archive: full, $($after.e.Count) files ($($before.e.Count) before), wrong: $($bad -join ', ')"
    Check ($before.e.ContainsKey('_original\fifartwc.exe')) "the full build keeps the original fifartwc.exe for later updates"
    $p = Start-Process "$work\full\FIFA98.exe" -ArgumentList '--update-only', '-noupdate' -PassThru -Wait
    Check ($p.ExitCode -eq 2) "the updated full exe opens (--update-only -noupdate: exit $($p.ExitCode), want 2)"

    # ---- 2. wrong SHA-256
    Copy-Item $full "$work\full2.exe"; $t0 = (Get-Item "$work\full2.exe").LastWriteTimeUtc
    $env:FIFA98_UPDATE_URL = "http://localhost:$port/bad.json"
    $p = Start-Process "$work\full2.exe" -ArgumentList '--update-only' -PassThru -Wait
    Check ($p.ExitCode -eq 1 -and (Get-Item "$work\full2.exe").LastWriteTimeUtc -eq $t0) "wrong SHA-256: exit $($p.ExitCode) (want 1), exe untouched"
    Get-Content $log -Tail 2 | ForEach-Object { "  log: $_" }
    Remove-Item "$work\full2.exe"

    # ---- 3. patch build
    $env:FIFA98_UPDATE_URL = "http://localhost:$port/good.json"
    $p = Start-Process "$work\patch\FIFA98.exe" -ArgumentList '--update-only' -PassThru -Wait
    Check ($p.ExitCode -eq 0 -and (Get-FileHash "$work\patch\FIFA98.exe").Hash -eq (Get-FileHash $patch).Hash) "patch --update-only: exit $($p.ExitCode) (want 0), exe swapped"

    # ---- 4. the updated full exe plays
    if (-not $NoGame) {
        Remove-Item Env:FIFA98_UPDATE_URL
        $env:FIFA98_QUIET = '1'
        $netlog = Join-Path $saves 'logs\fifa98net.log'; $t = Get-Date
        Start-Process "$work\full\FIFA98.exe" -ArgumentList '-window', '-noupdate' | Out-Null
        $ok = $false
        for ($i = 0; $i -lt 40 -and -not $ok; $i++) {
            Start-Sleep 1
            $g = Get-Process fifartwc -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 -and $_.StartTime -gt $t }
            $ok = $g -and (Test-Path $netlog) -and (Get-Item $netlog).LastWriteTime -gt $t -and (Select-String $netlog -Pattern 'single-exe build' -Quiet)
        }
        if ($g) { & (Join-Path $PSScriptRoot 'fifa.ps1') vol 0.1 | Out-Null; Start-Sleep 8; & (Join-Path $PSScriptRoot 'fifa.ps1') shot update_full | Out-Null }
        Check $ok "the updated full exe starts the game (log: single-exe build)"
        Get-Process fifartwc -ErrorAction SilentlyContinue | Where-Object { $_.StartTime -gt $t } | Stop-Process -Force
        Remove-Item Env:FIFA98_QUIET
    }
}
finally {
    Remove-Item Env:FIFA98_UPDATE_URL -ErrorAction SilentlyContinue
    New-Item "$work\www\stop" -ItemType File -Force | Out-Null
    Wait-Job $server -Timeout 5 | Out-Null; Remove-Job $server -Force
}
"$fail failed"
exit $fail
