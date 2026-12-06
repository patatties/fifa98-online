# Test helper: fifa.ps1 start | shot <name> | key <keys...> | click <x> <y> | vol <0..1> | stop
# - start: runs dist\full\FIFA98.exe -window -noupdate (the real launcher + vfs path); the windowed
#   dgVoodoo.conf only exists in the launcher's temporary run folder, so the game folder stays fullscreen.
#   Saves, names and logs of tests go to %TEMP%\fifa98-test-saves (FIFA98_TEST_SAVES), not the player's.
#   FIFA98_TEST_EXE=<path> tests another FIFA98.exe. App volume 10%.
#   FIFA98_QUIET=1: the window never takes the focus, the mouse or the keyboard of the person at the PC
# - input goes to the game window as window messages: the user's real mouse cursor is never moved
param([string]$cmd, [Parameter(ValueFromRemainingArguments)]$rest)
$game = 'F:\GAMES\FIFA 98'
$conf = Join-Path $game 'dgVoodoo.conf'
$exe = if ($env:FIFA98_TEST_EXE) { $env:FIFA98_TEST_EXE } else { Join-Path $game 'dist\full\FIFA98.exe' }
$testSaves = Join-Path $env:TEMP 'fifa98-test-saves'
function Restore-FullscreenConf {
  # older versions of this script switched the game folder's dgVoodoo.conf to windowed; undo a leftover
  if (Test-Path "$conf.fullscreen") { Move-Item -Force "$conf.fullscreen" $conf }
}
$shots = Join-Path $env:TEMP 'fifa98-shots'
New-Item -ItemType Directory -Force $shots | Out-Null
Add-Type -AssemblyName System.Drawing
if (-not ('W' -as [type])) {
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class W {
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern uint MapVirtualKey(uint code, uint type);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint f);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  public struct RECT { public int L, T, R, B; }
  public struct POINT { public int X, Y; }
}

[Guid("BCDE0395-E52F-467C-8E3D-C4579291692E"), ComImport] public class MMDeviceEnumerator {}
[Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface IMMDeviceEnumerator { int NotImpl1(); int GetDefaultAudioEndpoint(int dataFlow, int role, out IMMDevice dev); }
[Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface IMMDevice { int Activate(ref Guid iid, int ctx, IntPtr p, [MarshalAs(UnmanagedType.IUnknown)] out object o); }
[Guid("77AA99A0-1BD6-484F-8BC7-2C654C9A9B6F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface IAudioSessionManager2 { int NotImpl1(); int NotImpl2(); int GetSessionEnumerator(out IAudioSessionEnumerator e); }
[Guid("E2F5BB11-0570-40CA-ACDD-3AA01277DEE8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface IAudioSessionEnumerator { int GetCount(out int n); int GetSession(int i, out IAudioSessionControl2 s); }
[Guid("BFB7FF88-7239-4FC9-8FA2-07C950BE9C6D"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface IAudioSessionControl2 {
  int n1(); int n2(); int n3(); int n4(); int n5(); int n6(); int n7(); int n8(); int n9(); int n10(); int n11();
  int GetProcessId(out uint pid);
}
[Guid("87CE5498-68D6-44E5-9215-6DA47EF883D8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface ISimpleAudioVolume { int SetMasterVolume(float v, ref Guid ctx); int GetMasterVolume(out float v); }
public static class Vol {
  public static int Set(uint pid, float v) {
    var en = (IMMDeviceEnumerator)new MMDeviceEnumerator(); IMMDevice dev; en.GetDefaultAudioEndpoint(0, 1, out dev);
    var iid = typeof(IAudioSessionManager2).GUID; object o; dev.Activate(ref iid, 23, IntPtr.Zero, out o);
    IAudioSessionEnumerator se; ((IAudioSessionManager2)o).GetSessionEnumerator(out se);
    int n, hits = 0; se.GetCount(out n);
    for (int i = 0; i < n; i++) {
      IAudioSessionControl2 s; se.GetSession(i, out s); uint p; s.GetProcessId(out p);
      if (p == pid) { var g = Guid.Empty; ((ISimpleAudioVolume)s).SetMasterVolume(v, ref g); hits++; }
    }
    return hits;
  }
}
'@
}
function Get-Win { $i = if ($env:FIFA_IDX) { [int]$env:FIFA_IDX } else { 0 }; $p = Get-Process fifartwc -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Sort-Object StartTime | Select-Object -Skip $i -First 1; if (-not $p) { throw 'game not running' }; $p }
function Set-GameVolume([float]$v) {
  $p = Get-Win
  for ($i = 0; $i -lt 20; $i++) { if ([Vol]::Set([uint32]$p.Id, $v) -gt 0) { return "volume $([int]($v*100))%" }; Start-Sleep -Milliseconds 500 }
  'no audio session yet'
}
function Set-Placement {
  # instance 0 top-left, instance 1 below it (not activated)
  Add-Type -AssemblyName System.Windows.Forms
  $wa = [System.Windows.Forms.Screen]::PrimaryScreen.WorkingArea
  $p = Get-Win; $h = $p.MainWindowHandle
  $r = New-Object W+RECT; [W]::GetWindowRect($h, [ref]$r) | Out-Null
  $w = $r.R - $r.L; $i = if ($env:FIFA_IDX) { [int]$env:FIFA_IDX } else { 0 }
  # left half of the primary screen: instance 0 in the top half, instance 1 in the bottom half,
  # both left-aligned against the left edge of the screen (VS Code lives on the right half)
  # a third or fourth instance goes in a second column next to them
  $x = $wa.X + [Math]::Floor($i / 2) * $w
  $y = $wa.Y + ($i % 2) * [int]($wa.Height / 2)
  [W]::SetWindowPos($h, [IntPtr]::Zero, $x, $y, 0, 0, 0x0001 -bor 0x0004 -bor 0x0010) | Out-Null
}
function New-LParam([int]$x, [int]$y) { [IntPtr](($y -shl 16) -bor ($x -band 0xFFFF)) }
function Get-GamePixel([int]$x, [int]$y) {
  # pixel at 640x480 game coordinates of the game window (screen capture)
  $h = (Get-Win).MainWindowHandle
  $r = New-Object W+RECT; [W]::GetClientRect($h, [ref]$r) | Out-Null
  $pt = New-Object W+POINT; [W]::ClientToScreen($h, [ref]$pt) | Out-Null
  $bmp = New-Object System.Drawing.Bitmap 1, 1; $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($pt.X + [int]($x * $r.R / 640), $pt.Y + [int]($y * $r.B / 480), 0, 0, $bmp.Size)
  $c = $bmp.GetPixel(0, 0); $g.Dispose(); $bmp.Dispose(); $c
}
function Test-MainMenu {
  # red title bar, dark blue "Match Select" button, white ball
  $a = Get-GamePixel 450 20; $b = Get-GamePixel 60 68; $d = Get-GamePixel 600 380
  $a.R -gt 90 -and $a.G -lt 30 -and $a.B -lt 30 -and $b.R -lt 30 -and $b.G -lt 30 -and $b.B -gt 60 -and $b.B -lt 130 -and $d.R -gt 200 -and $d.G -gt 200 -and $d.B -gt 200
}
function Send-GameKey([int]$vk) {
  $h = (Get-Win).MainWindowHandle; $sc = [W]::MapVirtualKey($vk, 0)
  [W]::PostMessage($h, 0x100, [IntPtr]$vk, [IntPtr](1 -bor ($sc -shl 16))) | Out-Null; Start-Sleep -Milliseconds 40
  [W]::PostMessage($h, 0x101, [IntPtr]$vk, [IntPtr]([int](1 -bor ($sc -shl 16) -bor 0x40000000) -bor [int]0x80000000)) | Out-Null
}
function Send-GameClick([int]$x, [int]$y) {
  $h = (Get-Win).MainWindowHandle
  $r = New-Object W+RECT; [W]::GetClientRect($h, [ref]$r) | Out-Null
  $l = New-LParam ([int]($x * $r.R / 640)) ([int]($y * $r.B / 480))
  [W]::PostMessage($h, 0x200, [IntPtr]0, $l) | Out-Null; [W]::PostMessage($h, 0x201, [IntPtr]1, $l) | Out-Null; [W]::PostMessage($h, 0x202, [IntPtr]0, $l) | Out-Null
}
switch ($cmd) {
  'start' {
    Restore-FullscreenConf
    if (-not (Test-Path $exe)) { throw "Missing $exe (run mod\build.ps1 first)" }
    New-Item -ItemType Directory -Force (Join-Path $testSaves 'USER') | Out-Null
    # quiet test window (fifa98net.dll): windowed at its place right away, never takes focus/mouse/keyboard
    Add-Type -AssemblyName System.Windows.Forms
    $wa = [System.Windows.Forms.Screen]::PrimaryScreen.WorkingArea
    $n = @(Get-Process fifartwc -ErrorAction SilentlyContinue).Count
    $env:FIFA98_QUIET = '1'
    $env:FIFA98_TEST_SAVES = $testSaves
    $env:FIFA98_POS = "$($wa.X + [Math]::Floor($n / 2) * 660),$($wa.Y + ($n % 2) * [int]($wa.Height / 2))"
    Start-Process $exe -ArgumentList '-window', '-noupdate' -WorkingDirectory (Split-Path $exe) | Out-Null
    for ($k = 0; $k -lt 80 -and -not (Get-Process fifartwc -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -Skip ([int]$env:FIFA_IDX)); $k++) { Start-Sleep -Milliseconds 250 }
    if (Get-Process fifartwc | Select-Object -Skip 1) { $env:FIFA_IDX = 1 }; Set-Placement; 'started (volume is set by tomenu as soon as there is sound)'
  }
  'place' { Set-Placement; 'placed' }
  'type' {
    # type <text>: WM_KEYDOWN/WM_CHAR/WM_KEYUP per character (window messages)
    $h = (Get-Win).MainWindowHandle
    foreach ($ch in (($rest -join ' ').ToCharArray())) {
      $vk = [int][char]([string]$ch).ToUpper(); $sc = [W]::MapVirtualKey($vk, 0)
      [W]::PostMessage($h, 0x102, [IntPtr][int]$ch, [IntPtr](1 -bor ($sc -shl 16))) | Out-Null
      Start-Sleep -Milliseconds 120
    }
    'typed'
  }
  'tomenu' {
    # skip the EA logo and the trailer straight away (space, plus a click) until the main menu shows
    $sw = [Diagnostics.Stopwatch]::StartNew(); $volSet = $false
    while ($sw.Elapsed.TotalSeconds -lt 60) {
      try { if (-not $volSet) { $volSet = [Vol]::Set([uint32](Get-Win).Id, 0.10) -gt 0 }; if (Test-MainMenu) { if (-not $volSet) { Set-GameVolume 0.10 | Out-Null }; return "main menu after $([int]$sw.Elapsed.TotalSeconds) s" }; Send-GameKey 0x20; Send-GameClick 320 240 } catch { }
      Start-Sleep -Milliseconds 250
    }
    'main menu not reached'
  }
  'vol' { Set-GameVolume ([float]$rest[0]) }
  'shot' {
    $p = Get-Win; $h = $p.MainWindowHandle
    $r = New-Object W+RECT; [W]::GetClientRect($h, [ref]$r) | Out-Null
    $pt = New-Object W+POINT; [W]::ClientToScreen($h, [ref]$pt) | Out-Null
    $bmp = New-Object System.Drawing.Bitmap ($r.R), ($r.B)
    $g = [System.Drawing.Graphics]::FromImage($bmp); $g.CopyFromScreen($pt.X, $pt.Y, 0, 0, $bmp.Size)
    $f = Join-Path $shots ("$($rest[0]).png"); $bmp.Save($f); $f
  }
  'key' {
    $h = (Get-Win).MainWindowHandle
    $map = @{ enter = 0x0D; esc = 0x1B; up = 0x26; down = 0x28; left = 0x25; right = 0x27; space = 0x20; tab = 0x09; back = 0x08 }
    foreach ($k in $rest) {
      $n = 1; if ($k -match '^(\w+)\*(\d+)$') { $k = $Matches[1]; $n = [int]$Matches[2] }
      $vk = if ($map.ContainsKey($k)) { $map[$k] } else { [int][char]$k.ToUpper() }
      $sc = [W]::MapVirtualKey($vk, 0); $ext = if ($vk -in 0x25..0x28) { 1 -shl 24 } else { 0 }
      for ($i = 0; $i -lt $n; $i++) {
        [W]::PostMessage($h, 0x100, [IntPtr]$vk, [IntPtr](1 -bor ($sc -shl 16) -bor $ext)) | Out-Null; Start-Sleep -Milliseconds 80
        [W]::PostMessage($h, 0x101, [IntPtr]$vk, [IntPtr]([int](1 -bor ($sc -shl 16) -bor $ext -bor 0x40000000) -bor [int]0x80000000)) | Out-Null; Start-Sleep -Milliseconds 350
      }
    }
    'ok'
  }
  'pixel' {
    # pixel <x> <y>: "R G B" of the game window at 640x480 coordinates
    $p = Get-GamePixel ([int]$rest[0]) ([int]$rest[1]); "$($p.R) $($p.G) $($p.B)"
  }
  'move' {
    # move <x> <y>: WM_MOUSEMOVE only (640x480 game coordinates)
    $h = (Get-Win).MainWindowHandle
    $r = New-Object W+RECT; [W]::GetClientRect($h, [ref]$r) | Out-Null
    [W]::PostMessage($h, 0x200, [IntPtr]0, (New-LParam ([int]([int]$rest[0] * $r.R / 640)) ([int]([int]$rest[1] * $r.B / 480)))) | Out-Null
    'moved'
  }
  'click' {
    # click <x> <y> in 640x480 game coordinates, sent as window messages (real cursor untouched)
    $h = (Get-Win).MainWindowHandle
    $r = New-Object W+RECT; [W]::GetClientRect($h, [ref]$r) | Out-Null
    $x = [int]([int]$rest[0] * $r.R / 640); $y = [int]([int]$rest[1] * $r.B / 480)
    [W]::PostMessage($h, 0x200, [IntPtr]0, (New-LParam $x $y)) | Out-Null; Start-Sleep -Milliseconds 300
    [W]::PostMessage($h, 0x201, [IntPtr]1, (New-LParam $x $y)) | Out-Null; Start-Sleep -Milliseconds 100
    [W]::PostMessage($h, 0x202, [IntPtr]0, (New-LParam $x $y)) | Out-Null
    'clicked'
  }
  'stop' {
    # the launcher (FIFA98.exe) removes its run folder once the game has gone
    Get-Process fifartwc -ErrorAction SilentlyContinue | Stop-Process -Force
    Restore-FullscreenConf
    'stopped'
  }
}











