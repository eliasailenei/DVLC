# Draws the DVLC logo (a plain traffic cone between the letters D and V) and writes
#   logo.png (512 px), dvlc.ico (256/64/48/32/16 px) and wizard-small.bmp (for the installer).
# The cone is drawn here from simple shapes; it is not VideoLAN's cone artwork.
param([string]$OutDir = $PSScriptRoot)
Add-Type -AssemblyName System.Drawing

function New-Logo([int]$size, [bool]$tile) {
    $S = 1024
    $bmp = New-Object System.Drawing.Bitmap $S, $S, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'AntiAlias'; $g.TextRenderingHint = 'AntiAliasGridFit'
    $g.Clear([System.Drawing.Color]::Transparent)

    if ($tile) {            # dark rounded tile so the logo reads on any background
        $r = 190; $path = New-Object System.Drawing.Drawing2D.GraphicsPath
        $path.AddArc(0, 0, $r, $r, 180, 90); $path.AddArc($S - $r, 0, $r, $r, 270, 90)
        $path.AddArc($S - $r, $S - $r, $r, $r, 0, 90); $path.AddArc(0, $S - $r, $r, $r, 90, 90); $path.CloseFigure()
        $g.FillPath((New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 23, 23, 28))), $path)
    }

    $orange = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 255, 136, 0))
    $dark   = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 214, 98, 0))
    $white  = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 245, 245, 245))

    # cone body: a trapezoid, narrow at the top
    $top = 200; $bot = 760; $tl = 468; $tr = 556; $bl = 330; $br = 694
    function EdgeL($y) { $tl + ($bl - $tl) * ($y - $top) / ($bot - $top) }
    function EdgeR($y) { $tr + ($br - $tr) * ($y - $top) / ($bot - $top) }
    $g.FillPolygon($orange, [System.Drawing.PointF[]]@(
        (New-Object System.Drawing.PointF $tl, $top), (New-Object System.Drawing.PointF $tr, $top),
        (New-Object System.Drawing.PointF $br, $bot), (New-Object System.Drawing.PointF $bl, $bot)))
    foreach ($band in @(@(330, 430), @(540, 650))) {      # two white stripes
        $a = $band[0]; $b = $band[1]
        $g.FillPolygon($white, [System.Drawing.PointF[]]@(
            (New-Object System.Drawing.PointF (EdgeL $a), $a), (New-Object System.Drawing.PointF (EdgeR $a), $a),
            (New-Object System.Drawing.PointF (EdgeR $b), $b), (New-Object System.Drawing.PointF (EdgeL $b), $b)))
    }
    # base plate
    $bp = New-Object System.Drawing.Drawing2D.GraphicsPath; $x = 262; $y = 760; $w = 500; $h = 84; $r = 40
    $bp.AddArc($x, $y, $r, $r, 180, 90); $bp.AddArc($x + $w - $r, $y, $r, $r, 270, 90)
    $bp.AddArc($x + $w - $r, $y + $h - $r, $r, $r, 0, 90); $bp.AddArc($x, $y + $h - $r, $r, $r, 90, 90); $bp.CloseFigure()
    $g.FillPath($dark, $bp)

    # letters
    $font = New-Object System.Drawing.Font 'Segoe UI', 250, ([System.Drawing.FontStyle]::Bold), ([System.Drawing.GraphicsUnit]::Pixel)
    $fmt = New-Object System.Drawing.StringFormat; $fmt.Alignment = 'Center'; $fmt.LineAlignment = 'Center'
    $ink = if ($tile) { $white } else { New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 30, 30, 34)) }
    $g.DrawString('D', $font, $ink, (New-Object System.Drawing.RectangleF 40, 330, 280, 360), $fmt)
    $g.DrawString('V', $font, $ink, (New-Object System.Drawing.RectangleF 704, 330, 280, 360), $fmt)
    $g.Dispose()

    $out = New-Object System.Drawing.Bitmap $size, $size, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g2 = [System.Drawing.Graphics]::FromImage($out); $g2.InterpolationMode = 'HighQualityBicubic'; $g2.PixelOffsetMode = 'HighQuality'
    $g2.DrawImage($bmp, 0, 0, $size, $size); $g2.Dispose(); $bmp.Dispose()
    return $out
}

(New-Logo 512 $true).Save("$OutDir\logo.png", [System.Drawing.Imaging.ImageFormat]::Png)

# .ico with PNG-compressed entries
$sizes = 256, 64, 48, 32, 16; $pngs = @()
foreach ($s in $sizes) { $ms = New-Object IO.MemoryStream; (New-Logo $s $true).Save($ms, [System.Drawing.Imaging.ImageFormat]::Png); $pngs += ,$ms.ToArray() }
$fs = [IO.File]::Create("$OutDir\dvlc.ico"); $bw = New-Object IO.BinaryWriter $fs
$bw.Write([uint16]0); $bw.Write([uint16]1); $bw.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $dim = if ($sizes[$i] -ge 256) { 0 } else { $sizes[$i] }
    $bw.Write([byte]$dim); $bw.Write([byte]$dim); $bw.Write([byte]0); $bw.Write([byte]0)
    $bw.Write([uint16]1); $bw.Write([uint16]32); $bw.Write([uint32]$pngs[$i].Length); $bw.Write([uint32]$offset)
    $offset += $pngs[$i].Length
}
foreach ($p in $pngs) { $bw.Write($p) }
$bw.Close()

# installer wizard image: logo on white, 24-bit BMP
$small = New-Object System.Drawing.Bitmap 138, 138, ([System.Drawing.Imaging.PixelFormat]::Format24bppRgb)
$g = [System.Drawing.Graphics]::FromImage($small); $g.Clear([System.Drawing.Color]::White); $g.InterpolationMode = 'HighQualityBicubic'
$g.DrawImage((New-Logo 512 $true), 5, 5, 128, 128); $g.Dispose()
$small.Save("$OutDir\wizard-small.bmp", [System.Drawing.Imaging.ImageFormat]::Bmp)
"wrote logo.png, dvlc.ico, wizard-small.bmp to $OutDir"
