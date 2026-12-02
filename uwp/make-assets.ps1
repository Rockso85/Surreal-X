Add-Type -AssemblyName System.Drawing

$dir = Join-Path $PSScriptRoot "layout\Assets"
New-Item -ItemType Directory -Force -Path $dir | Out-Null

function New-Logo {
    param([string]$Path, [int]$W, [int]$H)
    $bmp = New-Object System.Drawing.Bitmap $W, $H
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.Clear([System.Drawing.Color]::FromArgb(255, 12, 18, 38))
    $brush = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 40, 120, 200))
    $pad = [int]([Math]::Min($W, $H) * 0.18)
    $g.FillEllipse($brush, $pad, $pad, $W - 2 * $pad, $H - 2 * $pad)
    $g.Dispose(); $brush.Dispose()
    $bmp.Save($Path, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Output "wrote $Path"
}

New-Logo (Join-Path $dir "StoreLogo.png") 50 50
New-Logo (Join-Path $dir "Square44x44Logo.png") 44 44
New-Logo (Join-Path $dir "Square150x150Logo.png") 150 150
New-Logo (Join-Path $dir "Wide310x150Logo.png") 310 150
