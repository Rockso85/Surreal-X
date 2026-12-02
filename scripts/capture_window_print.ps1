param(
    [string]$TitleLike = "Surreal Engine",
    [string]$Out = "window.png"
)

# Captures a window by title without activating it, so it works while another app
# has focus. Find, PrintWindow and Save all happen in C#: passing out-parameters
# back across the PowerShell boundary silently produced a 0x0 capture.
Add-Type -AssemblyName System.Drawing
# Windows PowerShell 5.1 does not reference System.Drawing for C# type definitions
# by default, so pass it explicitly (without it Add-Type fails and [WinPrint] is null).
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @"
using System;
using System.Text;
using System.Drawing;
using System.Runtime.InteropServices;

public class WinPrint
{
    public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc cb, IntPtr lParam);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr hWnd, StringBuilder text, int count);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT r);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();

    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }

    private static IntPtr found;

    private static bool Callback(IntPtr hWnd, IntPtr lParam)
    {
        if (!IsWindowVisible(hWnd)) return true;
        var sb = new StringBuilder(512);
        GetWindowTextW(hWnd, sb, 512);
        string t = sb.ToString();
        if (t.Length > 0 && t.IndexOf(titleLike, StringComparison.OrdinalIgnoreCase) >= 0)
        {
            RECT r;
            GetWindowRect(hWnd, out r);
            if (r.Right - r.Left > 200 && r.Bottom - r.Top > 200)
            {
                found = hWnd;
                return false;
            }
        }
        return true;
    }

    private static string titleLike;

    // Returns "WxH" on success, or a diagnostic string starting with "ERROR:".
    public static string Capture(string titleLikeArg, string path)
    {
        titleLike = titleLikeArg;
        found = IntPtr.Zero;
        try { SetProcessDPIAware(); } catch { }

        EnumWindows(Callback, IntPtr.Zero);
        if (found == IntPtr.Zero) return "ERROR: no visible window matching '" + titleLikeArg + "'";

        RECT r;
        GetWindowRect(found, out r);
        int w = r.Right - r.Left;
        int h = r.Bottom - r.Top;

        using (var bmp = new Bitmap(w, h))
        {
            using (var g = Graphics.FromImage(bmp))
            {
                IntPtr hdc = g.GetHdc();
                bool ok = PrintWindow(found, hdc, 0x2); // PW_RENDERFULLCONTENT
                g.ReleaseHdc(hdc);
                if (!ok) return "ERROR: PrintWindow returned false";
            }
            bmp.Save(path, System.Drawing.Imaging.ImageFormat.Png);
        }
        return w + "x" + h;
    }
}
"@ -Language CSharp

$result = [WinPrint]::Capture($TitleLike, $Out)
if ($result.StartsWith("ERROR:")) { Write-Output $result; exit 1 }
Write-Output ("captured {0} -> {1}" -f $result, $Out)

$bmp = New-Object System.Drawing.Bitmap $Out
$sum = 0.0; $min = 255; $max = 0; $n = 0
for ($y = 0; $y -lt $bmp.Height; $y += 4) {
    for ($x = 0; $x -lt $bmp.Width; $x += 4) {
        $c = $bmp.GetPixel($x, $y)
        $l = 0.299 * $c.R + 0.587 * $c.G + 0.114 * $c.B
        $sum += $l; if ($l -lt $min) { $min = $l }; if ($l -gt $max) { $max = $l }; $n++
    }
}
Write-Output ("luminance: mean={0:N1} min={1:N1} max={2:N1}" -f ($sum / $n), $min, $max)
if (($max - $min) -lt 4) { Write-Output "FLAT image (window not composited)" }
$bmp.Dispose()
