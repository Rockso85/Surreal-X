param(
    [string]$Out = "screen.png"
)

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms

try { [System.Windows.Forms.Screen]::PrimaryScreen | Out-Null } catch {}

$bounds = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$bmp = New-Object System.Drawing.Bitmap $bounds.Width, $bounds.Height
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($bounds.X, $bounds.Y, 0, 0, $bounds.Size)
$g.Dispose()
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)

$sum = 0.0; $min = 255; $max = 0; $n = 0
for ($y = 0; $y -lt $bmp.Height; $y += 8) {
    for ($x = 0; $x -lt $bmp.Width; $x += 8) {
        $c = $bmp.GetPixel($x, $y)
        $l = 0.299 * $c.R + 0.587 * $c.G + 0.114 * $c.B
        $sum += $l; if ($l -lt $min) { $min = $l }; if ($l -gt $max) { $max = $l }; $n++
    }
}
Write-Output ("captured {0}x{1} -> {2}" -f $bounds.Width, $bounds.Height, $Out)
Write-Output ("luminance: mean={0:N1} min={1:N1} max={2:N1}" -f ($sum / $n), $min, $max)
$bmp.Dispose()
