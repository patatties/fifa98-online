# Self-update of FIFA98.exe against a fake GitHub on this PC (no internet, nothing is published):
# a local web server answers the releases/latest question with tag v99.0.0 and serves dist\patch\FIFA98.exe
# as its asset, with its SHA-256 digest and a checksums.txt. FIFA98_UPDATE_URL points the launchers there.
# FIFA98_DOCS keeps logs, version.txt and cache in an isolated folder under scratch\fix-fifa98.
#  1. full build: --update-only rewrites the copy (new launcher + our files from the download, EA files kept),
#     exit 0, version.txt 99.0.0; every file in the new archive has the expected CRC; the copy still opens
#  2. wrong GitHub digest: exit 1, the exe is not touched (even with a good checksums.txt)
#  3. wrong checksums.txt (good digest): exit 1, the exe is not touched
#  4. release without checksums.txt: exit 1, the exe is not touched
#  5. patch build: --update-only swaps in the download, exit 0
#  6. read-only folder (ACL denies writes): patch update is staged in cache\update\99.0.0\FIFA98.exe,
#     the next start uses the cached exe, and after the folder is writable again it is swapped in and
#     the cache is cleaned up; the same staging is checked for the full build
#  7. real GitHub check (no FIFA98_UPDATE_URL): 0.4.4 is newer than the published 0.4.3 -> up to date, exit 0
# Needs dist\full and dist\patch from mod\build.ps1. Works on copies under scratch\fix-fifa98.
param([int]$port = 47198, [switch]$NoGame)
$ErrorActionPreference = 'Stop'
. (Join-Path (Split-Path -Parent $PSScriptRoot) 'paths.ps1')   # sets $Repo, $Game, $Work, $Dist
$root = Join-Path $env:LOCALAPPDATA 'hermes\cache\scratch\fix-fifa98\update-test'
$work = Join-Path $root 'files'
$fail = 0
function Check($ok, $what) { if ($ok) { "PASS $what" } else { "FAIL $what"; $script:fail++ } }
function Docs($name) {
    $d = Join-Path $root "docs\$name"
    New-Item -ItemType Directory -Force $d | Out-Null
    $script:docs = $d
    $script:saves = Join-Path $d 'My Games\FIFA 98'
    $script:log = Join-Path $script:saves 'logs\update.log'
    $env:FIFA98_DOCS = $d
    return $d
}
function RunExe($exe, $argList, $json) {
    if ($json) { $env:FIFA98_UPDATE_URL = $json } else { Remove-Item Env:FIFA98_UPDATE_URL -ErrorAction SilentlyContinue }
    $p = Start-Process $exe -ArgumentList $argList -PassThru -Wait
    return $p.ExitCode
}

$full = Join-Path $Dist 'full\FIFA98.exe'; $patch = Join-Path $Dist 'patch\FIFA98.exe'
foreach ($f in $full, $patch) { if (-not (Test-Path $f)) { throw "$f missing: run mod\build.ps1 first" } }
Remove-Item $root -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$work\full", "$work\patch", "$work\www" | Out-Null
Copy-Item $full "$work\full\FIFA98.exe"; Copy-Item $patch "$work\patch\FIFA98.exe"; Copy-Item $patch "$work\www\FIFA98.exe"
$sha = (Get-FileHash "$work\www\FIFA98.exe" -Algorithm SHA256).Hash.ToLower()
function Json($digest, $csum) {
    $a = '{"name":"FIFA98.exe","size":1,"digest":"sha256:' + $digest + '","browser_download_url":"http://localhost:' + $port + '/FIFA98.exe"}'
    if ($csum) { $a += ',{"name":"checksums.txt","size":1,"browser_download_url":"http://localhost:' + $port + '/' + $csum + '"}' }
    '{"tag_name":"v99.0.0","name":"FIFA 98 Online 99.0.0","assets":[' + $a + ']}'
}
[IO.File]::WriteAllText("$work\www\checksums-good.txt", "$sha *FIFA98.exe`n", [Text.Encoding]::ASCII)
[IO.File]::WriteAllText("$work\www\checksums-bad.txt", ('0' * 64) + " *FIFA98.exe`n", [Text.Encoding]::ASCII)
Set-Content "$work\www\good.json" (Json $sha 'checksums-good.txt') -NoNewline
Set-Content "$work\www\baddigest.json" (Json ('0' * 64) 'checksums-good.txt') -NoNewline
Set-Content "$work\www\badchecksum.json" (Json $sha 'checksums-bad.txt') -NoNewline
Set-Content "$work\www\nocsum.json" (Json $sha '') -NoNewline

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
    # ---- 1. full build (checksums.txt and digest both good)
    Docs 'full-good' | Out-Null
    $rc = RunExe "$work\full\FIFA98.exe" '--update-only' "http://localhost:$port/good.json"
    Check ($rc -eq 0) "full --update-only: exit $rc (want 0)"
    Get-Content $log -Tail 5 | ForEach-Object { "  log: $_" }
    Check ((Get-Content (Join-Path $saves 'version.txt')) -eq '99.0.0') "version.txt says 99.0.0"
    Check (Select-String $log -Pattern 'matches the release digest and checksums.txt' -Quiet) "log shows digest + checksums.txt verified"
    Check (-not (Test-Path "$work\full\FIFA98.exe.new")) "no FIFA98.exe.new left"
    $before = Pak $full; $after = Pak "$work\full\FIFA98.exe"; $pp = Pak $patch
    $bad = @()
    foreach ($n in $before.e.Keys) {
        $want = if ($pp.e[$n] -and $pp.e[$n].kind -ne 2) { $pp.e[$n].rcrc } else { $before.e[$n].rcrc }
        if (-not $after.e[$n] -or $after.e[$n].rcrc -ne $want -or $after.e[$n].kind -ne 0) { $bad += $n }
    }
    Check ($after.mode -eq 0 -and $after.e.Count -eq $before.e.Count -and $bad.Count -eq 0) "new archive: full, $($after.e.Count) files ($($before.e.Count) before), wrong: $($bad -join ', ')"
    Check ($before.e.ContainsKey('_original\fifartwc.exe')) "the full build keeps the original fifartwc.exe for later updates"
    $rc = RunExe "$work\full\FIFA98.exe" '--update-only', '-noupdate' $null
    Check ($rc -eq 2) "the updated full exe opens (--update-only -noupdate: exit $rc, want 2)"

    # ---- 2. wrong GitHub digest, checksums.txt good
    Docs 'bad-digest' | Out-Null
    Copy-Item $full "$work\full2.exe"; $t0 = (Get-Item "$work\full2.exe").LastWriteTimeUtc
    $rc = RunExe "$work\full2.exe" '--update-only' "http://localhost:$port/baddigest.json"
    Check ($rc -eq 1 -and (Get-Item "$work\full2.exe").LastWriteTimeUtc -eq $t0) "wrong digest: exit $rc (want 1), exe untouched"
    Check (Select-String $log -Pattern 'release digest' -Quiet) "log names the release digest mismatch"
    Get-Content $log -Tail 3 | ForEach-Object { "  log: $_" }
    Remove-Item "$work\full2.exe"

    # ---- 3. wrong checksums.txt, GitHub digest good
    Docs 'bad-checksum' | Out-Null
    Copy-Item $full "$work\full3.exe"; $t0 = (Get-Item "$work\full3.exe").LastWriteTimeUtc
    $rc = RunExe "$work\full3.exe" '--update-only' "http://localhost:$port/badchecksum.json"
    Check ($rc -eq 1 -and (Get-Item "$work\full3.exe").LastWriteTimeUtc -eq $t0) "wrong checksums.txt: exit $rc (want 1), exe untouched"
    Check (Select-String $log -Pattern 'does not match checksums.txt' -Quiet) "log names the checksums.txt mismatch"
    Get-Content $log -Tail 3 | ForEach-Object { "  log: $_" }
    Remove-Item "$work\full3.exe"

    # ---- 4. release without checksums.txt
    Docs 'no-checksums' | Out-Null
    Copy-Item $full "$work\full4.exe"; $t0 = (Get-Item "$work\full4.exe").LastWriteTimeUtc
    $rc = RunExe "$work\full4.exe" '--update-only' "http://localhost:$port/nocsum.json"
    Check ($rc -eq 1 -and (Get-Item "$work\full4.exe").LastWriteTimeUtc -eq $t0) "missing checksums.txt: exit $rc (want 1), exe untouched"
    Check (Select-String $log -Pattern 'has no checksums.txt' -Quiet) "log says checksums.txt is missing"
    Remove-Item "$work\full4.exe"

    # ---- 5. patch build
    Docs 'patch-good' | Out-Null
    $rc = RunExe "$work\patch\FIFA98.exe" '--update-only' "http://localhost:$port/good.json"
    Check ($rc -eq 0 -and (Get-FileHash "$work\patch\FIFA98.exe").Hash -eq (Get-FileHash $patch).Hash) "patch --update-only: exit $rc (want 0), exe swapped"

    # ---- 6. read-only folder: patch build staged in cache, used on next start, promoted when writable
    $ro = "$root\ro-patch"; New-Item -ItemType Directory -Force $ro | Out-Null
    Copy-Item $patch "$ro\FIFA98.exe"
    $roHash = (Get-FileHash "$ro\FIFA98.exe").Hash; $roTime = (Get-Item "$ro\FIFA98.exe").LastWriteTimeUtc
    Docs 'readonly-patch' | Out-Null
    & icacls $ro /deny '*S-1-1-0:(W,D,DC)' | Out-Null   # directory only: blocks writes in the folder, exe still starts
    $locked = (Test-Path "$ro\probe-write-test.tmp")
    try { Set-Content "$ro\probe-write-test.tmp" 'x' -ErrorAction Stop; $locked = $false } catch { $locked = $true }
    Check $locked "test setup: $ro denies writes"
    $rc = RunExe "$ro\FIFA98.exe" '--update-only' "http://localhost:$port/good.json"
    $cached = Join-Path $saves 'cache\update\99.0.0\FIFA98.exe'
    Check ($rc -eq 0) "read-only patch --update-only: exit $rc (want 0)"
    Check ((Get-FileHash "$ro\FIFA98.exe").Hash -eq $roHash -and (Get-Item "$ro\FIFA98.exe").LastWriteTimeUtc -eq $roTime) "read-only patch: original exe untouched"
    Check ((Test-Path $cached) -and (Get-FileHash $cached).Hash -eq (Get-FileHash $patch).Hash) "read-only patch: update staged in cache\update\99.0.0\FIFA98.exe"
    Check ((Get-Content (Join-Path $saves 'version.txt')) -eq '99.0.0') "read-only patch: version.txt says 99.0.0"
    Check (Select-String $log -Pattern 'staged in .*cache\\update\\99\.0\.0\\FIFA98\.exe' -Quiet) "read-only patch: log shows the staging path"
    Get-Content $log -Tail 5 | ForEach-Object { "  log: $_" }
    # next start of the old exe finds the cache (folder still read-only) and runs the cached exe
    $rc = RunExe "$ro\FIFA98.exe" '--update-only' "http://localhost:$port/good.json"
    Check ($rc -eq 0) "read-only patch next start: exit $rc (want 0)"
    Check ((Select-String $log -Pattern 'cached update 99\.0\.0 found' -Quiet) -and (Select-String $log -Pattern 'using cached update 99\.0\.0' -Quiet)) "read-only patch next start: log shows the cached exe is used"
    Check ((Get-FileHash "$ro\FIFA98.exe").Hash -eq $roHash) "read-only patch next start: original exe still untouched"
    Check (Test-Path $cached) "read-only patch next start: cache still present"
    Get-Content $log -Tail 5 | ForEach-Object { "  log: $_" }
    # folder writable again: cached exe is swapped in and the cache is cleaned up
    & icacls $ro /reset /T | Out-Null
    $rc = RunExe "$ro\FIFA98.exe" '--update-only' "http://localhost:$port/good.json"
    Check ($rc -eq 0 -and (Get-FileHash "$ro\FIFA98.exe").Hash -eq (Get-FileHash $patch).Hash) "writable again: cached exe promoted in place, exit $rc"
    Check (-not (Test-Path (Join-Path $saves 'cache\update'))) "writable again: cache\update cleaned up"
    Check ((Get-Content (Join-Path $saves 'version.txt')) -eq '99.0.0') "writable again: version.txt says 99.0.0"
    Get-Content $log -Tail 5 | ForEach-Object { "  log: $_" }

    # ---- 6b. read-only folder: full build is rebuilt into the cache
    $rof = "$root\ro-full"; New-Item -ItemType Directory -Force $rof | Out-Null
    Copy-Item $full "$rof\FIFA98.exe"
    $rofHash = (Get-FileHash "$rof\FIFA98.exe").Hash
    Docs 'readonly-full' | Out-Null
    & icacls $rof /deny '*S-1-1-0:(W,D,DC)' | Out-Null
    $rc = RunExe "$rof\FIFA98.exe" '--update-only' "http://localhost:$port/good.json"
    $cachedf = Join-Path $saves 'cache\update\99.0.0\FIFA98.exe'
    Check ($rc -eq 0) "read-only full --update-only: exit $rc (want 0)"
    Check ((Get-FileHash "$rof\FIFA98.exe").Hash -eq $rofHash) "read-only full: original exe untouched"
    Check ((Test-Path $cachedf) -and (Pak $cachedf).mode -eq 0) "read-only full: rebuilt full exe staged in cache"
    Check (Select-String $log -Pattern 'staged full update' -Quiet) "read-only full: log shows the staging"
    Get-Content $log -Tail 4 | ForEach-Object { "  log: $_" }
    & icacls $rof /reset /T | Out-Null

    # ---- 7. real GitHub check: published latest is v0.4.3, this build is 0.4.4 -> up to date
    Docs 'real-check' | Out-Null
    $rc = RunExe "$work\patch\FIFA98.exe" '--update-only' $null
    if ($rc -eq 0) {
        Check (Select-String $log -Pattern 'up to date \(0\.4\.4, latest v0\.4\.3' -Quiet) "real GitHub: up to date 0.4.4 vs latest v0.4.3"
    } elseif ($rc -eq 1) {
        "SKIP real GitHub check: offline or GitHub not reachable (log: $(Get-Content $log -Tail 1))"
    } else { Check $false "real GitHub check: unexpected exit $rc" }
    Get-Content $log -Tail 2 | ForEach-Object { "  log: $_" }

    # ---- 8. the updated full exe plays
    if (-not $NoGame) {
        Docs 'play' | Out-Null
        Remove-Item Env:FIFA98_UPDATE_URL -ErrorAction SilentlyContinue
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
    Remove-Item Env:FIFA98_DOCS -ErrorAction SilentlyContinue
    if (Test-Path "$root\ro-patch") { & icacls "$root\ro-patch" /reset /T 2>&1 | Out-Null }
    if (Test-Path "$root\ro-full") { & icacls "$root\ro-full" /reset /T 2>&1 | Out-Null }
    New-Item "$work\www\stop" -ItemType File -Force | Out-Null
    Wait-Job $server -Timeout 5 | Out-Null; Remove-Job $server -Force
}
"$fail failed"
exit $fail
