# Capture the client area of a running process's main window to a PNG.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\window_capture.ps1 -ProcessName dosbox -Out logs\exp2.png
#
# This only reads the window we launched; it does not send input or change focus.
# DOSBox with output=openglnb renders through OpenGL, which PrintWindow often
# cannot read (result is an all-black image). If the brightness report says the
# image is flat, re-run the game with output=surface, which is GDI and captures
# reliably.

param(
    [string]$ProcessName = "dosbox",
    [string]$Out = "logs\window.png"
)

Add-Type -AssemblyName System.Drawing

Add-Type @"
using System;
using System.Runtime.InteropServices;

public struct RECT { public int Left, Top, Right, Bottom; }

public class Cap {
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr hWnd, out RECT r);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
}
"@

$proc = @(Get-Process $ProcessName -ErrorAction SilentlyContinue) | Select-Object -First 1
if (-not $proc -or $proc.MainWindowHandle -eq 0) {
    "no window for process '$ProcessName'"
    exit 1
}

$handle = $proc.MainWindowHandle
$rect = New-Object RECT
[void][Cap]::GetClientRect($handle, [ref]$rect)
$width = $rect.Right - $rect.Left
$height = $rect.Bottom - $rect.Top
if ($width -le 0 -or $height -le 0) {
    "client area is empty ($width x $height)"
    exit 1
}

$bitmap = New-Object System.Drawing.Bitmap $width, $height
$graphics = [System.Drawing.Graphics]::FromImage($bitmap)
$hdc = $graphics.GetHdc()
# 2 = PW_RENDERFULLCONTENT, needed for composited/accelerated windows
[void][Cap]::PrintWindow($handle, $hdc, 2)
$graphics.ReleaseHdc($hdc)
$graphics.Dispose()

$full = Join-Path (Get-Location) $Out
$dir = Split-Path $full -Parent
if (-not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir | Out-Null }
$bitmap.Save($full, [System.Drawing.Imaging.ImageFormat]::Png)

# Report whether the capture is flat (a sign the surface could not be read).
$min = 255; $max = 0; $sum = 0.0; $count = 0
for ($y = 0; $y -lt $height; $y += 8) {
    for ($x = 0; $x -lt $width; $x += 8) {
        $c = $bitmap.GetPixel($x, $y)
        $lum = 0.299 * $c.R + 0.587 * $c.G + 0.114 * $c.B
        if ($lum -lt $min) { $min = $lum }
        if ($lum -gt $max) { $max = $lum }
        $sum += $lum
        $count++
    }
}
$mean = if ($count -gt 0) { [math]::Round($sum / $count, 1) } else { 0 }
$bitmap.Dispose()

"wrote {0}  ({1}x{2})" -f $full, $width, $height
"luminance: mean={0} min={1} max={2}" -f $mean, [math]::Round($min, 1), [math]::Round($max, 1)
if (($max - $min) -lt 4) {
    "FLAT image - the surface could not be read; try output=surface"
}
