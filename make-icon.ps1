# Draws the app icon (the shapes in docs\icon.svg, on a 64-unit grid) at each Windows icon size and writes src\app.ico.
# Run after changing the icon:  powershell -ExecutionPolicy Bypass -File make-icon.ps1
Add-Type -AssemblyName System.Drawing
$ErrorActionPreference = 'Stop'

function RoundRect($x, $y, $w, $h, $r) {
    $p = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = 2 * $r
    $p.AddArc($x, $y, $d, $d, 180, 90); $p.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
    $p.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90); $p.AddArc($x, $y + $h - $d, $d, $d, 90, 90)
    $p.CloseFigure(); $p
}
function Pen($hex, $width) {
    $pen = New-Object System.Drawing.Pen ([System.Drawing.ColorTranslator]::FromHtml($hex)), $width
    $pen.StartCap = 'Round'; $pen.EndCap = 'Round'; $pen.LineJoin = 'Round'; $pen
}
function Brush($hex) { New-Object System.Drawing.SolidBrush ([System.Drawing.ColorTranslator]::FromHtml($hex)) }

$images = foreach ($size in 16, 20, 24, 32, 40, 48, 64, 256) {
    $bmp = New-Object System.Drawing.Bitmap $size, $size
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'AntiAlias'
    $g.ScaleTransform($size / 64, $size / 64)
    $g.FillPath((Brush '#1a2128'), (RoundRect 1 1 62 62 14))
    $g.DrawPath((Pen '#c9d2da' 3.5), (RoundRect 9 14 46 34 5))
    $g.FillPath((Brush '#c9d2da'), (RoundRect 27 51 10 3 1.5))
    $g.DrawEllipse((Pen '#ffb347' 3.5), 21, 20, 22, 22)
    $pts = (14, 31.5), (22, 31.5), (25.5, 25), (29.5, 38), (33.5, 21), (37, 31.5), (50, 31.5) | % { New-Object System.Drawing.PointF $_[0], $_[1] }
    $g.DrawLines((Pen '#ff6b5e' 3), [System.Drawing.PointF[]]$pts)
    $g.Dispose()
    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    , @($size, $ms.ToArray())
}

# ICO: header, one 16-byte entry per image, then the PNGs (PNG entries work on Windows Vista and later).
$out = New-Object System.IO.MemoryStream
$w = New-Object System.IO.BinaryWriter $out
$w.Write([UInt16]0); $w.Write([UInt16]1); $w.Write([UInt16]$images.Count)
$offset = 6 + 16 * $images.Count
foreach ($i in $images) {
    $s = $i[0] % 256  # 0 means 256
    $w.Write([byte]$s); $w.Write([byte]$s); $w.Write([byte]0); $w.Write([byte]0)
    $w.Write([UInt16]1); $w.Write([UInt16]32); $w.Write([UInt32]$i[1].Length); $w.Write([UInt32]$offset)
    $offset += $i[1].Length
}
foreach ($i in $images) { $w.Write($i[1]) }
[System.IO.File]::WriteAllBytes("$PSScriptRoot\src\app.ico", $out.ToArray())
"Wrote src\app.ico ($($out.Length) bytes)"
