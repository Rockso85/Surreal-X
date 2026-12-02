param(
    [string]$TitleLike = "Surreal Engine",
    [string]$Out = "grab.png"
)

Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class WinEnum {
    public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc cb, IntPtr lParam);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr hWnd, StringBuilder text, int count);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT r);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@

try { [WinEnum]::SetProcessDPIAware() | Out-Null } catch {}

$found = New-Object System.Collections.ArrayList
$cb = {
    param($hWnd, $lParam)
    if (-not [WinEnum]::IsWindowVisible($hWnd)) { return $true }
    $sb = New-Object System.Text.StringBuilder 512
    [void][WinEnum]::GetWindowTextW($hWnd, $sb, 512)
    $t = $sb.ToString()
    if ($t -and $t -like "*$TitleLike*") {
        $r = New-Object WinEnum+RECT
        [void][WinEnum]::GetWindowRect($hWnd, [ref]$r)
        $w = $r.Right - $r.Left; $h = $r.Bottom - $r.Top
        if ($w -gt 200 -and $h -gt 200) {
            [void]$found.Add([pscustomobject]@{ Handle=$hWnd; Title=$t; L=$r.Left; T=$r.Top; W=$w; H=$h })
        }
    }
    return $true
}
[void][WinEnum]::EnumWindows($cb, [IntPtr]::Zero)

if ($found.Count -eq 0) { Write-Output "no visible window matching '$TitleLike'"; exit 1 }

$win = $found[0]
Write-Output ("window: '{0}' {1}x{2} at {3},{4}" -f $win.Title, $win.W, $win.H, $win.L, $win.T)

$bmp = New-Object System.Drawing.Bitmap $win.W, $win.H
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($win.L, $win.T, 0, 0, (New-Object System.Drawing.Size $win.W, $win.H))
$g.Dispose()
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)

$sum = 0.0; $min = 255; $max = 0; $n = 0
for ($y = 0; $y -lt $win.H; $y += 4) {
    for ($x = 0; $x -lt $win.W; $x += 4) {
        $c = $bmp.GetPixel($x, $y)
        $l = 0.299 * $c.R + 0.587 * $c.G + 0.114 * $c.B
        $sum += $l; if ($l -lt $min) { $min = $l }; if ($l -gt $max) { $max = $l }; $n++
    }
}
$bmp.Dispose()
Write-Output ("wrote {0}" -f $Out)
Write-Output ("luminance: mean={0:N1} min={1:N1} max={2:N1}" -f ($sum / $n), $min, $max)
if (($max - $min) -lt 4) { Write-Output "FLAT image" }
