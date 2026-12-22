# Dibuja el logo de larpDs+ (una consola abierta de dos pantallas, en tonos sobrios) y genera:
#   res\MaxDs.ico  (16 a 256 px, para el .exe)
#   res\MaxDs.png  (512 px, para la ventana y "Acerca de")
#
# Uso: .\scripts\generar_icono.ps1
param([string] $Salida = (Join-Path $PSScriptRoot "..\res"))
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing

function New-RoundRect([float]$x, [float]$y, [float]$w, [float]$h, [float]$r) {
    $p = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = 2 * $r
    $p.AddArc($x, $y, $d, $d, 180, 90)
    $p.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
    $p.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90)
    $p.AddArc($x, $y + $h - $d, $d, $d, 90, 90)
    $p.CloseFigure()
    return $p
}

function Color([string]$hex, [int]$alpha = 255) {
    $c = [System.Drawing.ColorTranslator]::FromHtml($hex)
    return [System.Drawing.Color]::FromArgb($alpha, $c.R, $c.G, $c.B)
}

# Todo se dibuja en una cuadrícula de 256 y se escala; en tamaños pequeños se quitan detalles.
function Draw-Logo([int]$size) {
    $bmp = New-Object System.Drawing.Bitmap $size, $size, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)
    $s = $size / 256.0
    $g.ScaleTransform($s, $s)
    $small = $size -le 24
    $edge = [Math]::Max(1.0, 1.2 / $s) * 1.0   # borde de al menos 1 px real

    # Colores: grafito, borde claro, pantallas casi negras con un leve violeta
    $body     = Color '#3B404C'
    $bodyLow  = Color '#2E323C'
    $rim      = Color '#7D8597'
    $screen   = Color '#15171D'
    $glowTop  = Color '#7C5CFF' 70
    $glowBot  = Color '#7C5CFF' 40
    $detail   = Color '#9AA2B4'

    # Mitad de arriba (con la pantalla ancha 5:3)
    $top = New-RoundRect 34 12 188 112 20
    $brush = New-Object System.Drawing.Drawing2D.LinearGradientBrush (New-Object System.Drawing.PointF 0, 12), (New-Object System.Drawing.PointF 0, 124), $body, $bodyLow
    $g.FillPath($brush, $top)
    $g.DrawPath((New-Object System.Drawing.Pen $rim, $edge), $top)
    $ts = New-RoundRect 54 26 148 86 6
    $g.FillPath((New-Object System.Drawing.SolidBrush $screen), $ts)
    if (-not $small) {
        $gb = New-Object System.Drawing.Drawing2D.LinearGradientBrush (New-Object System.Drawing.PointF 0, 26), (New-Object System.Drawing.PointF 0, 112), $glowTop, (Color '#7C5CFF' 0)
        $g.FillPath($gb, $ts)
    }

    # Bisagra
    $hinge = New-RoundRect 44 124 168 12 5
    $g.FillPath((New-Object System.Drawing.SolidBrush (Color '#23262E')), $hinge)

    # Mitad de abajo (pantalla 4:3, cruceta y botones en forma de +)
    $bot = New-RoundRect 34 136 188 108 20
    $brush2 = New-Object System.Drawing.Drawing2D.LinearGradientBrush (New-Object System.Drawing.PointF 0, 136), (New-Object System.Drawing.PointF 0, 244), $bodyLow, $body
    $g.FillPath($brush2, $bot)
    $g.DrawPath((New-Object System.Drawing.Pen $rim, $edge), $bot)
    $bs = New-RoundRect 84 150 88 66 5
    $g.FillPath((New-Object System.Drawing.SolidBrush $screen), $bs)
    if (-not $small) {
        $gb2 = New-Object System.Drawing.Drawing2D.LinearGradientBrush (New-Object System.Drawing.PointF 0, 150), (New-Object System.Drawing.PointF 0, 216), $glowBot, (Color '#7C5CFF' 0)
        $g.FillPath($gb2, $bs)

        $d = New-Object System.Drawing.SolidBrush $detail
        # Cruceta
        $g.FillPath($d, (New-RoundRect 52 172 10 30 2))
        $g.FillPath($d, (New-RoundRect 42 182 30 10 2))
        # Cuatro botones en cruz: el "+" de larpDs+
        foreach ($o in @(@(0, -11), @(0, 11), @(-11, 0), @(11, 0))) {
            $g.FillEllipse($d, 197 + $o[0] - 5, 187 + $o[1] - 5, 10, 10)
        }
    }
    $g.Dispose()
    return $bmp
}

New-Item -ItemType Directory -Force $Salida | Out-Null

# PNG grande
$big = Draw-Logo 512
$big.Save((Join-Path $Salida "MaxDs.png"), [System.Drawing.Imaging.ImageFormat]::Png)
$big.Dispose()

# ICO: 256 px en PNG; los demás en mapa de bits clásico (lo entiende cualquier parte de Windows)
function Get-Dib([System.Drawing.Bitmap]$b) {
    $sz = $b.Width
    $ms = New-Object System.IO.MemoryStream
    $bw = New-Object System.IO.BinaryWriter $ms
    $bw.Write([UInt32]40); $bw.Write([Int32]$sz); $bw.Write([Int32]($sz * 2))
    $bw.Write([UInt16]1); $bw.Write([UInt16]32); $bw.Write([UInt32]0)
    $maskRow = [int]([Math]::Ceiling($sz / 32.0) * 4)
    $bw.Write([UInt32]($sz * $sz * 4 + $maskRow * $sz))
    $bw.Write([Int32]0); $bw.Write([Int32]0); $bw.Write([UInt32]0); $bw.Write([UInt32]0)
    for ($y = $sz - 1; $y -ge 0; $y--) {          # de abajo arriba
        for ($x = 0; $x -lt $sz; $x++) {
            $p = $b.GetPixel($x, $y)
            $bw.Write([byte]$p.B); $bw.Write([byte]$p.G); $bw.Write([byte]$p.R); $bw.Write([byte]$p.A)
        }
    }
    $bw.Write((New-Object byte[] ($maskRow * $sz)))  # máscara vacía: manda el canal alfa
    $bw.Flush()
    return , $ms.ToArray()
}
$sizes = 16, 20, 24, 32, 40, 48, 64, 128, 256
$images = foreach ($sz in $sizes) {
    $b = Draw-Logo $sz
    if ($sz -ge 256) {
        $ms = New-Object System.IO.MemoryStream
        $b.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
        $bytes = $ms.ToArray()
    } else {
        $bytes = Get-Dib $b
    }
    $b.Dispose()
    , $bytes
}$out = New-Object System.IO.MemoryStream
$w = New-Object System.IO.BinaryWriter $out
$w.Write([UInt16]0); $w.Write([UInt16]1); $w.Write([UInt16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $sz = $sizes[$i]
    $w.Write([byte]($(if ($sz -ge 256) { 0 } else { $sz })))
    $w.Write([byte]($(if ($sz -ge 256) { 0 } else { $sz })))
    $w.Write([byte]0); $w.Write([byte]0)
    $w.Write([UInt16]1); $w.Write([UInt16]32)
    $w.Write([UInt32]$images[$i].Length); $w.Write([UInt32]$offset)
    $offset += $images[$i].Length
}
foreach ($img in $images) { $w.Write($img) }
$w.Flush()
[IO.File]::WriteAllBytes((Join-Path $Salida "MaxDs.ico"), $out.ToArray())
Write-Host "Logo generado en $Salida"
