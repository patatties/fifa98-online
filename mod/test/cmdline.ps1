# Command line options of FIFA98.exe (tracker issue: TwoFly), on this PC:
#  1. --update-only on dist\patch and dist\full: exit code, no game process, version.txt, logs\update.log
#     (the update itself against a fake GitHub: mod\test\update-test.ps1)
#  2. -host / -join: A (top) hosts by itself, B (below) joins by itself; nothing is clicked by this script.
#     The game gets the options as FIFA98_HOST / FIFA98_JOIN / FIFA98_NAME (what FIFA98.exe passes on).
# Pass: B's log says "auto: in the lobby" within 90 s. Screenshots in %TEMP%\fifa98-shots.
param([int]$timeout = 90)
$ErrorActionPreference = 'Stop'
. (Join-Path (Split-Path -Parent $PSScriptRoot) 'paths.ps1')   # sets $Repo, $Game, $Work, $Dist
$s = Join-Path $PSScriptRoot 'fifa.ps1'
$logs = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'My Games\FIFA 98\logs'
$fail = 0

# ---- 1. --update-only
foreach ($kind in 'patch', 'full') {
    $exe = Join-Path $Dist "$kind\FIFA98.exe"
    if (-not (Test-Path $exe)) { "SKIP update-only ($kind): $exe missing"; continue }
    $before = @(Get-Process fifartwc -ErrorAction SilentlyContinue).Count
    $p = Start-Process $exe -ArgumentList '--update-only' -PassThru -Wait
    $after = @(Get-Process fifartwc -ErrorAction SilentlyContinue).Count
    $want = 0   # both builds update themselves (exit 2 only when updates are off)
    $line = (Get-Content (Join-Path $logs 'update.log') -Tail 1)
    $ok = $p.ExitCode -eq $want -and $after -eq $before
    if (-not $ok) { $fail++ }
    "{0} update-only ({1}): exit {2} (want {3}), game started: {4}, log: {5}" -f ($(if ($ok) { 'PASS' } else { 'FAIL' })), $kind, $p.ExitCode, $want, ($after -ne $before), $line
}
"version.txt: $(Get-Content (Join-Path (Split-Path $logs) 'version.txt') -ErrorAction SilentlyContinue)"

# ---- 2. -host / -join (two instances)
$env:FIFA98_MULTI = '1'
function G([int]$idx) { $env:FIFA_IDX = $idx; powershell -NoProfile -File $s @args }
# the LAN address: the adapter with the default route (not a Hyper-V/WSL virtual switch)
$ip = (Get-NetIPConfiguration | Where-Object { $_.IPv4DefaultGateway -and $_.NetAdapter.Status -eq 'Up' } | Select-Object -First 1).IPv4Address.IPAddress
if (-not $ip) { $ip = (Get-NetIPAddress -AddressFamily IPv4 | Where-Object { $_.IPAddress -notlike '127.*' -and $_.IPAddress -notlike '169.254.*' } | Select-Object -First 1).IPAddress }

G 0 stop | Out-Null
# a log of an earlier run would make the check below pass without a join
$log2 = Join-Path $logs 'fifa98net-2.log'
Remove-Item $log2 -ErrorAction SilentlyContinue
$env:FIFA98_HOST = 'lan'; $env:FIFA98_NAME = 'Host Test'
G 0 start
Remove-Item Env:FIFA98_HOST, Env:FIFA98_NAME
Start-Sleep 20
if (-not (Get-Process fifartwc -ErrorAction SilentlyContinue)) { $fail++; 'FAIL host/join: the host is not running 20 s after its start'; exit $fail }
$env:FIFA98_JOIN = "lan:$ip"; $env:FIFA98_NAME = 'Join Test'
G 1 start
Remove-Item Env:FIFA98_JOIN, Env:FIFA98_NAME

$sw = [Diagnostics.Stopwatch]::StartNew(); $joined = $false
while ($sw.Elapsed.TotalSeconds -lt $timeout -and -not $joined) {
    Start-Sleep 2
    $joined = [bool](Select-String -Path $log2 -Pattern 'auto: in the lobby' -Quiet -ErrorAction SilentlyContinue)
    if (Select-String -Path $log2 -Pattern 'carry on by hand' -Quiet -ErrorAction SilentlyContinue) { break }
}
G 0 shot cmdline_A | Out-Null
G 1 shot cmdline_B | Out-Null
if (-not $joined) { $fail++ }
"{0} host/join: joined after {1} s (join to lan:{2})" -f ($(if ($joined) { 'PASS' } else { 'FAIL' })), [int]$sw.Elapsed.TotalSeconds, $ip
Select-String -Path (Join-Path $logs 'fifa98net.log'), $log2 -Pattern 'auto:|player name' | ForEach-Object { "  $($_.Filename): $($_.Line)" }
G 1 stop | Out-Null
G 0 stop | Out-Null
exit $fail
