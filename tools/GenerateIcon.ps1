param(
    [string]$OutIco = "assets\penguinbox.ico",
    [string]$OutLogoPng = "assets\penguinbox_logo.png",
    [string]$PreviewPng = "tools\penguinbox_preview.png"
)

Add-Type -AssemblyName System.Drawing

function New-RoundedRectPath {
    param([float]$x, [float]$y, [float]$w, [float]$h, [float]$r)
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = $r * 2
    if ($d -gt $w) { $d = $w }
    if ($d -gt $h) { $d = $h }
    $path.AddArc($x, $y, $d, $d, 180, 90)
    $path.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
    $path.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90)
    $path.AddArc($x, $y + $h - $d, $d, $d, 90, 90)
    $path.CloseFigure()
    return $path
}

function Render-PenguinBoxBitmap {
    param([int]$size)
    $bmp = New-Object System.Drawing.Bitmap($size, $size, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)

    $s = $size / 256.0
    $g.ScaleTransform($s, $s)

    # Colors
    $outline = [System.Drawing.Color]::FromArgb(255, 62, 42, 28)
    $boxInterior = [System.Drawing.Color]::FromArgb(255, 134, 88, 49)
    $boxInteriorShadow = [System.Drawing.Color]::FromArgb(255, 108, 68, 36)
    $boxFrontTop = [System.Drawing.Color]::FromArgb(255, 224, 175, 120)
    $boxFrontBot = [System.Drawing.Color]::FromArgb(255, 196, 141, 86)
    $boxFlapLight = [System.Drawing.Color]::FromArgb(255, 238, 198, 148)
    $boxFlapMid = [System.Drawing.Color]::FromArgb(255, 212, 158, 102)
    $tapeColor = [System.Drawing.Color]::FromArgb(145, 250, 236, 210)
    $penguinDark = [System.Drawing.Color]::FromArgb(255, 34, 48, 68)
    $penguinHeadHi = [System.Drawing.Color]::FromArgb(255, 52, 72, 100)
    $penguinWhite = [System.Drawing.Color]::FromArgb(255, 248, 250, 253)
    $beakTop = [System.Drawing.Color]::FromArgb(255, 255, 178, 44)
    $beakBot = [System.Drawing.Color]::FromArgb(255, 234, 124, 24)
    $cheekColor = [System.Drawing.Color]::FromArgb(170, 252, 152, 168)

    $penThick = New-Object System.Drawing.Pen($outline, 6.5)
    $penThick.LineJoin = [System.Drawing.Drawing2D.LineJoin]::Round
    $penThick.StartCap = [System.Drawing.Drawing2D.LineCap]::Round
    $penThick.EndCap = [System.Drawing.Drawing2D.LineCap]::Round

    $penMed = New-Object System.Drawing.Pen($outline, 4.5)
    $penMed.LineJoin = [System.Drawing.Drawing2D.LineJoin]::Round

    # Soft ground shadow
    $shadowBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(42, 15, 23, 42))
    $g.FillEllipse($shadowBrush, 32, 224, 192, 22)
    $shadowBrush.Dispose()

    # Back flap of box (tilted up slightly behind penguin)
    $backFlapPts = @(
        (New-Object System.Drawing.PointF(54, 124)),
        (New-Object System.Drawing.PointF(72, 92)),
        (New-Object System.Drawing.PointF(184, 92)),
        (New-Object System.Drawing.PointF(202, 124))
    )
    $bInterior = New-Object System.Drawing.SolidBrush($boxInterior)
    $g.FillPolygon($bInterior, $backFlapPts)
    $g.DrawPolygon($penMed, $backFlapPts)

    # Box inside cavity
    $bInnerShadow = New-Object System.Drawing.SolidBrush($boxInteriorShadow)
    $g.FillRectangle($bInnerShadow, 48, 122, 160, 44)
    $bInnerShadow.Dispose()
    $bInterior.Dispose()

    # --- CUTE LITTLE PENGUIN PEEKING OUT ---
    # Penguin torso + head silhouette
    $pengBodyBrush = New-Object System.Drawing.Drawing2D.LinearGradientBrush(
        (New-Object System.Drawing.PointF(128, 30)),
        (New-Object System.Drawing.PointF(128, 165)),
        $penguinHeadHi, $penguinDark
    )
    $g.FillEllipse($pengBodyBrush, 68, 32, 120, 134)
    $g.DrawEllipse($penThick, 68, 32, 120, 134)
    $pengBodyBrush.Dispose()

    # Cute little tuft on head
    $tuftPath = New-Object System.Drawing.Drawing2D.GraphicsPath
    $tuftPath.AddBezier(118, 36, 114, 18, 132, 16, 130, 33)
    $tuftPath.AddBezier(130, 33, 138, 20, 149, 25, 139, 36)
    $tuftPath.CloseFigure()
    $bDark = New-Object System.Drawing.SolidBrush($penguinDark)
    $g.FillPath($bDark, $tuftPath)
    $g.DrawPath($penMed, $tuftPath)
    $tuftPath.Dispose()

    # White heart-shaped face + belly patch
    $bWhite = New-Object System.Drawing.SolidBrush($penguinWhite)
    $g.FillEllipse($bWhite, 82, 62, 52, 64)
    $g.FillEllipse($bWhite, 122, 62, 52, 64)
    $g.FillEllipse($bWhite, 84, 86, 88, 76)
    $bWhite.Dispose()

    # Rosy cheeks
    $bCheek = New-Object System.Drawing.SolidBrush($cheekColor)
    $g.FillEllipse($bCheek, 86, 100, 22, 13)
    $g.FillEllipse($bCheek, 148, 100, 22, 13)
    $bCheek.Dispose()

    # Glossy eyes
    $bEye = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 22, 30, 44))
    $bSparkle = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::White)
    # Left eye
    $g.FillEllipse($bEye, 94, 78, 18, 21)
    $g.FillEllipse($bSparkle, 98, 82, 6.5, 6.5)
    $g.FillEllipse($bSparkle, 105, 91, 3.2, 3.2)
    # Right eye
    $g.FillEllipse($bEye, 144, 78, 18, 21)
    $g.FillEllipse($bSparkle, 148, 82, 6.5, 6.5)
    $g.FillEllipse($bSparkle, 155, 91, 3.2, 3.2)
    $bEye.Dispose()
    $bSparkle.Dispose()

    # Cute orange beak
    $beakPath = New-Object System.Drawing.Drawing2D.GraphicsPath
    $beakPath.AddBezier(113, 98, 128, 91, 143, 98, 143, 102)
    $beakPath.AddBezier(143, 102, 141, 113, 133, 118, 128, 118)
    $beakPath.AddBezier(128, 118, 123, 118, 115, 113, 113, 102)
    $beakPath.CloseFigure()
    $beakBrush = New-Object System.Drawing.Drawing2D.LinearGradientBrush(
        (New-Object System.Drawing.PointF(128, 92)),
        (New-Object System.Drawing.PointF(128, 119)),
        $beakTop, $beakBot
    )
    $g.FillPath($beakBrush, $beakPath)
    $g.DrawPath($penMed, $beakPath)
    $beakBrush.Dispose()
    $beakPath.Dispose()

    # --- CARDBOARD BOX FRONT & OPEN FLAPS ---
    # Left angled side flap
    $leftFlapPts = @(
        (New-Object System.Drawing.PointF(46, 132)),
        (New-Object System.Drawing.PointF(14, 152)),
        (New-Object System.Drawing.PointF(30, 178)),
        (New-Object System.Drawing.PointF(52, 162))
    )
    $bFlapL = New-Object System.Drawing.SolidBrush($boxFlapLight)
    $g.FillPolygon($bFlapL, $leftFlapPts)
    $g.DrawPolygon($penThick, $leftFlapPts)
    $bFlapL.Dispose()

    # Right angled side flap
    $rightFlapPts = @(
        (New-Object System.Drawing.PointF(210, 132)),
        (New-Object System.Drawing.PointF(242, 152)),
        (New-Object System.Drawing.PointF(226, 178)),
        (New-Object System.Drawing.PointF(204, 162))
    )
    $bFlapR = New-Object System.Drawing.SolidBrush($boxFlapMid)
    $g.FillPolygon($bFlapR, $rightFlapPts)
    $g.DrawPolygon($penThick, $rightFlapPts)
    $bFlapR.Dispose()

    # Main box front body
    $boxFrontPath = New-RoundedRectPath 44 132 168 102 14
    $boxFrontBrush = New-Object System.Drawing.Drawing2D.LinearGradientBrush(
        (New-Object System.Drawing.PointF(128, 132)),
        (New-Object System.Drawing.PointF(128, 234)),
        $boxFrontTop, $boxFrontBot
    )
    $g.FillPath($boxFrontBrush, $boxFrontPath)

    # Top inner rim highlight of front box
    $rimBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(95, 255, 244, 224))
    $g.FillRectangle($rimBrush, 50, 135, 156, 8)
    $rimBrush.Dispose()

    # Vertical packing tape strip in center
    $tapeBrush = New-Object System.Drawing.SolidBrush($tapeColor)
    $g.FillRectangle($tapeBrush, 114, 134, 28, 46)
    $tapeBrush.Dispose()

    # Subtle shipping label on bottom-right of cardboard box
    $labelPath = New-RoundedRectPath 152 192 44 26 5
    $labelBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(225, 250, 245, 235))
    $g.FillPath($labelBrush, $labelPath)
    $labelPen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(140, 120, 82, 48), 2.5)
    $g.DrawPath($labelPen, $labelPath)
    $barPen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(160, 110, 74, 42), 3.0)
    $g.DrawLine($barPen, 160, 201, 186, 201)
    $g.DrawLine($barPen, 160, 209, 178, 209)
    $labelBrush.Dispose()
    $labelPen.Dispose()
    $barPen.Dispose()
    $labelPath.Dispose()

    # Box front outline
    $g.DrawPath($penThick, $boxFrontPath)
    $boxFrontBrush.Dispose()
    $boxFrontPath.Dispose()

    # Cute little penguin flippers resting OVER the front rim of the box!
    $leftFlipper = New-Object System.Drawing.Drawing2D.GraphicsPath
    $leftFlipper.AddEllipse(64, 122, 34, 24)
    $g.FillPath($bDark, $leftFlipper)
    $g.DrawPath($penThick, $leftFlipper)
    $leftFlipper.Dispose()

    $rightFlipper = New-Object System.Drawing.Drawing2D.GraphicsPath
    $rightFlipper.AddEllipse(158, 122, 34, 24)
    $g.FillPath($bDark, $rightFlipper)
    $g.DrawPath($penThick, $rightFlipper)
    $rightFlipper.Dispose()

    $bDark.Dispose()
    $penThick.Dispose()
    $penMed.Dispose()
    $g.Dispose()
    return $bmp
}

function Save-MultiSizeIco {
    param([string]$path, [int[]]$sizes)
    $dir = [System.IO.Path]::GetDirectoryName($path)
    if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }

    $pngBytesList = New-Object System.Collections.Generic.List[byte[]]
    foreach ($sz in $sizes) {
        $bmp = Render-PenguinBoxBitmap $sz
        $ms = New-Object System.IO.MemoryStream
        $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
        $pngBytesList.Add($ms.ToArray())
        $ms.Dispose()
        $bmp.Dispose()
    }

    $fs = [System.IO.File]::Create($path)
    $bw = New-Object System.IO.BinaryWriter($fs)
    # ICONDIR header
    $bw.Write([uint16]0)
    $bw.Write([uint16]1) # ICO type
    $bw.Write([uint16]$sizes.Count)

    $offset = 6 + (16 * $sizes.Count)
    for ($i = 0; $i -lt $sizes.Count; $i++) {
        $sz = $sizes[$i]
        $data = $pngBytesList[$i]
        $dim = if ($sz -ge 256) { [byte]0 } else { [byte]$sz }
        $bw.Write($dim)
        $bw.Write($dim)
        $bw.Write([byte]0) # color palette
        $bw.Write([byte]0) # reserved
        $bw.Write([uint16]1) # planes
        $bw.Write([uint16]32) # bpp
        $bw.Write([uint32]$data.Length)
        $bw.Write([uint32]$offset)
        $offset += $data.Length
    }
    foreach ($data in $pngBytesList) {
        $bw.Write($data)
    }
    $bw.Flush()
    $bw.Dispose()
    $fs.Dispose()
}

$root = Split-Path -Parent $PSScriptRoot
$icoFull = Join-Path $root $OutIco
$logoPngFull = Join-Path $root $OutLogoPng
$pngFull = Join-Path $root $PreviewPng

# Store largest ICO frames first and also emit a crisp 512x512 PNG for WPF Image UI logo
Save-MultiSizeIco -path $icoFull -sizes @(256, 128, 64, 48, 32, 24, 16)

$logoHiRes = Render-PenguinBoxBitmap 512
$logoHiRes.Save($logoPngFull, [System.Drawing.Imaging.ImageFormat]::Png)
$logoHiRes.Dispose()

$preview = Render-PenguinBoxBitmap 256
$preview.Save($pngFull, [System.Drawing.Imaging.ImageFormat]::Png)
$preview.Dispose()

Write-Output "Generated ICO: $icoFull ($((Get-Item $icoFull).Length) bytes)"
Write-Output "Generated HiRes Logo PNG: $logoPngFull ($((Get-Item $logoPngFull).Length) bytes)"
Write-Output "Generated PNG: $pngFull"
