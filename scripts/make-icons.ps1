<#
.SYNOPSIS
  Renders the MicPick logo (blue disc, white microphone — same geometry as app_icon.cpp) to
  windows\res\micpick.ico (16-256 px) and docs\assets\logo.png (256 px).
#>
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$repo = Resolve-Path (Join-Path $PSScriptRoot '..')

function New-Logo([int]$size) {
    $bmp = New-Object System.Drawing.Bitmap $size, $size, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'AntiAlias'; $g.PixelOffsetMode = 'HighQuality'
    $s = [single]$size
    $blue = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 0x4F, 0x8C, 0xFF))
    $white = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::White)
    $g.FillEllipse($blue, 0.015 * $s, 0.015 * $s, 0.97 * $s, 0.97 * $s)
    # capsule
    $p = New-Object System.Drawing.Drawing2D.GraphicsPath
    $x = 0.385 * $s; $y = 0.18 * $s; $w = 0.23 * $s; $h = 0.40 * $s; $r = 0.23 * $s
    $p.AddArc($x, $y, $r, $r, 180, 180); $p.AddArc($x, $y + $h - $r, $r, $r, 0, 180); $p.CloseFigure()
    $g.FillPath($white, $p)
    # holder arc, stem, base
    $pen = New-Object System.Drawing.Pen ([System.Drawing.Color]::White), ([single](0.05 * $s))
    $pen.StartCap = 'Round'; $pen.EndCap = 'Round'
    $g.DrawArc($pen, 0.29 * $s, 0.26 * $s, 0.42 * $s, 0.42 * $s, 0, 180)
    $g.DrawLine($pen, 0.5 * $s, 0.69 * $s, 0.5 * $s, 0.78 * $s)
    $g.DrawLine($pen, 0.385 * $s, 0.80 * $s, 0.615 * $s, 0.80 * $s)
    $g.Dispose()
    return $bmp
}

function Get-PngBytes($bmp) {
    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    return , $ms.ToArray()
}

# .ico with PNG-compressed entries (supported since Windows Vista)
$sizes = 16, 24, 32, 48, 64, 128, 256
$images = foreach ($sz in $sizes) { , (Get-PngBytes (New-Logo $sz)) }
$ico = New-Object System.IO.MemoryStream
$bw = New-Object System.IO.BinaryWriter $ico
$bw.Write([uint16]0); $bw.Write([uint16]1); $bw.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $d = if ($sizes[$i] -ge 256) { 0 } else { $sizes[$i] }
    $bw.Write([byte]$d); $bw.Write([byte]$d); $bw.Write([byte]0); $bw.Write([byte]0)
    $bw.Write([uint16]1); $bw.Write([uint16]32); $bw.Write([uint32]$images[$i].Length); $bw.Write([uint32]$offset)
    $offset += $images[$i].Length
}
foreach ($img in $images) { $bw.Write($img) }
$bw.Flush()
New-Item -ItemType Directory -Force (Join-Path $repo 'windows\res'), (Join-Path $repo 'docs\assets') | Out-Null
[IO.File]::WriteAllBytes((Join-Path $repo 'windows\res\micpick.ico'), $ico.ToArray())
(New-Logo 256).Save((Join-Path $repo 'docs\assets\logo.png'), [System.Drawing.Imaging.ImageFormat]::Png)
# MSI wizard bitmaps (WiX sizes): top banner 493x58 and the Welcome/Finish side panel 493x312.
function Save-Bmp($bmp, $path) {
    $rgb = New-Object System.Drawing.Bitmap $bmp.Width, $bmp.Height, ([System.Drawing.Imaging.PixelFormat]::Format24bppRgb)
    $g = [System.Drawing.Graphics]::FromImage($rgb); $g.DrawImage($bmp, 0, 0, $bmp.Width, $bmp.Height); $g.Dispose()
    $rgb.Save($path, [System.Drawing.Imaging.ImageFormat]::Bmp)
}
$banner = New-Object System.Drawing.Bitmap 493, 58
$g = [System.Drawing.Graphics]::FromImage($banner); $g.Clear([System.Drawing.Color]::White)
$g.DrawImage((New-Logo 40), 440, 9, 40, 40); $g.Dispose()
Save-Bmp $banner (Join-Path $repo 'windows\res\installer-banner.bmp')

$side = New-Object System.Drawing.Bitmap 493, 312
# Right side uses the dialog face colour: MSI checkboxes cannot be transparent.
$g = [System.Drawing.Graphics]::FromImage($side); $g.Clear([System.Drawing.Color]::FromArgb(255, 240, 240, 240))
$g.FillRectangle((New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 0x0F, 0x11, 0x15))), 0, 0, 164, 312)
$g.SmoothingMode = 'AntiAlias'; $g.TextRenderingHint = 'AntiAliasGridFit'
$g.DrawImage((New-Logo 72), 46, 92, 72, 72)
$font = New-Object System.Drawing.Font('Segoe UI Semibold', 14)
$fmt = New-Object System.Drawing.StringFormat; $fmt.Alignment = 'Center'
$g.DrawString('MicPick', $font, [System.Drawing.Brushes]::White, (New-Object System.Drawing.RectangleF 0, 176, 164, 30), $fmt)
$g.Dispose()
Save-Bmp $side (Join-Path $repo 'windows\res\installer-dialog.bmp')

Write-Host 'Wrote windows\res\micpick.ico, installer-banner.bmp, installer-dialog.bmp and docs\assets\logo.png'
