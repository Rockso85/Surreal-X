param(
    [string]$ProcessName = "SurrealEngine",
    [string]$Out = "grab.png"
)

Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class Win32Grab {
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
}
"@

try { [Win32Grab]::SetProcessDPIAware() | Out-Null } catch {}

$proc = Get-Process -Name $ProcessName -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } | Select-Object -First 1
if (-not $proc) { Write-Output "no window for process $ProcessName"; exit 1 }

$h = $proc.MainWindowHandle
$visible = [Win32Grab]::IsWindowVisible($h)
$iconic = [Win32Grab]::IsIconic($h)
$fg = ([Win32Grab]::GetForegroundWindow() -eq $h)

$r = New-Object Win32Grab+RECT
[void][Win32Grab]::GetWindowRect($h, [ref]$r)
$w = $r.Right - $r.Left
$ht = $r.Bottom - $r.Top
Write-Output ("window: '{0}'  rect {1},{2} {3}x{4}  visible={5} minimized={6} foreground={7}" -f $proc.MainWindowTitle, $r.Left, $r.Top, $w, $ht, $visible, $iconic, $fg)

if ($w -le 0 -or $ht -le 0) { Write-Output "empty rect"; exit 1 }

$bmp = New-Object System.Drawing.Bitmap $w, $ht
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($r.Left, $r.Top, 0, 0, (New-Object System.Drawing.Size $w, $ht))
$g.Dispose()
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)

# luminance + flatness check, same metric used in the Last Rites work
$sum = 0.0; $min = 255; $max = 0; $samples = 0
for ($y = 0; $y -lt $ht; $y += 4) {
    for ($x = 0; $x -lt $w; $x += 4) {
        $c = $bmp.GetPixel($x, $y)
        $l = 0.299 * $c.R + 0.587 * $c.G + 0.114 * $c.B
        $sum += $l; if ($l -lt $min) { $min = $l }; if ($l -gt $max) { $max = $l }; $samples++
    }
}
$bmp.Dispose()
Write-Output ("wrote {0}  ({1}x{2})" -f $Out, $w, $ht)
Write-Output ("luminance: mean={0:N1} min={1:N1} max={2:N1} samples={3}" -f ($sum / $samples), $min, $max, $samples)
if (($max - $min) -lt 4) { Write-Output "FLAT image - window likely occluded or not composited" }
