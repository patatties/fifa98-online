# Builds mod\launcher\fifa98.ico (256/48/32/24/16, PNG frames) from a logo picture with a transparent
# background. Edges cut out from a white background are cleaned (no white fringe on dark taskbars).
#   .\mod\launcher\make-icon.ps1 -Source logo.png
param([Parameter(Mandatory)][string]$Source)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$dir = $PSScriptRoot
$src = [System.Drawing.Bitmap]::FromFile((Resolve-Path $Source))
$w = $src.Width; $h = $src.Height
$img = New-Object System.Drawing.Bitmap $w, $h, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
for ($y = 0; $y -lt $h; $y++) { for ($x = 0; $x -lt $w; $x++) { $img.SetPixel($x, $y, $src.GetPixel($x, $y)) } }
$src.Dispose()

# 1. near-white opaque pixels connected to the transparent background become transparent (flood fill)
$seen = New-Object 'bool[,]' $w, $h
$q = New-Object System.Collections.Generic.Queue[int[]]
for ($x = 0; $x -lt $w; $x++) { $q.Enqueue(@($x, 0)); $q.Enqueue(@($x, ($h - 1))) }
for ($y = 0; $y -lt $h; $y++) { $q.Enqueue(@(0, $y)); $q.Enqueue(@(($w - 1), $y)) }
while ($q.Count) {
    $p = $q.Dequeue(); $x = $p[0]; $y = $p[1]
    if ($x -lt 0 -or $y -lt 0 -or $x -ge $w -or $y -ge $h -or $seen[$x, $y]) { continue }
    $c = $img.GetPixel($x, $y)
    $whiteish = $c.R -gt 225 -and $c.G -gt 225 -and $c.B -gt 225
    if ($c.A -ne 0 -and -not $whiteish) { continue }
    $seen[$x, $y] = $true
    if ($c.A -ne 0) { $img.SetPixel($x, $y, [System.Drawing.Color]::FromArgb(0, 0, 0, 0)) }
    $q.Enqueue(@(($x + 1), $y)); $q.Enqueue(@(($x - 1), $y)); $q.Enqueue(@($x, ($y + 1))); $q.Enqueue(@($x, ($y - 1)))
}
# 2. semi-transparent edge pixels: take the white back out of their colour
for ($y = 0; $y -lt $h; $y++) { for ($x = 0; $x -lt $w; $x++) {
    $c = $img.GetPixel($x, $y)
    if ($c.A -eq 0 -or $c.A -eq 255) { continue }
    $a = $c.A / 255.0
    $f = { param($v) [int][Math]::Max(0, [Math]::Min(255, ($v - (1 - $a) * 255) / $a)) }
    $img.SetPixel($x, $y, [System.Drawing.Color]::FromArgb($c.A, (& $f $c.R), (& $f $c.G), (& $f $c.B)))
} }
$img.Save((Join-Path $dir 'fifa98-logo.png'), [System.Drawing.Imaging.ImageFormat]::Png)

# 3. icon: square canvas, every size scaled from the cleaned logo, PNG frames in an .ico container
$frames = @()
foreach ($s in 256, 48, 32, 24, 16) {
    $bmp = New-Object System.Drawing.Bitmap $s, $s, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)
    $scale = [Math]::Min($s / $w, $s / $h)
    $dw = [int]($w * $scale); $dh = [int]($h * $scale)
    $g.DrawImage($img, [int](($s - $dw) / 2), [int](($s - $dh) / 2), $dw, $dh)
    $g.Dispose()
    $ms = New-Object System.IO.MemoryStream; $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    $frames += , @($s, $ms.ToArray())
}
$img.Dispose()
$out = New-Object System.IO.MemoryStream; $bw = New-Object System.IO.BinaryWriter $out
$bw.Write([uint16]0); $bw.Write([uint16]1); $bw.Write([uint16]$frames.Count)
$offset = 6 + 16 * $frames.Count
foreach ($fr in $frames) {
    $s = $fr[0]; $data = $fr[1]
    $bw.Write([byte]($s % 256)); $bw.Write([byte]($s % 256)); $bw.Write([byte]0); $bw.Write([byte]0)
    $bw.Write([uint16]1); $bw.Write([uint16]32); $bw.Write([uint32]$data.Length); $bw.Write([uint32]$offset)
    $offset += $data.Length
}
foreach ($fr in $frames) { $bw.Write([byte[]]$fr[1]) }
[IO.File]::WriteAllBytes((Join-Path $dir 'fifa98.ico'), $out.ToArray())
"fifa98.ico: $($frames.Count) sizes, $($out.Length) bytes"
