Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class WinDump {
    public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc cb, IntPtr lParam);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr hWnd, StringBuilder text, int count);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT r);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@

# Output from a delegate scriptblock is discarded in PS 5.1, so accumulate first.
$rows = New-Object System.Collections.ArrayList

$cb = {
    param($hWnd, $lParam)
    if (-not [WinDump]::IsWindowVisible($hWnd)) { return $true }
    $sb = New-Object System.Text.StringBuilder 512
    [void][WinDump]::GetWindowTextW($hWnd, $sb, 512)
    $t = $sb.ToString()
    if ($t) {
        $r = New-Object WinDump+RECT
        [void][WinDump]::GetWindowRect($hWnd, [ref]$r)
        $w = $r.Right - $r.Left; $h = $r.Bottom - $r.Top
        if ($w -gt 300 -and $h -gt 300) {
            [void]$rows.Add(("{0,-45} {1}x{2} @{3},{4}" -f $t, $w, $h, $r.Left, $r.Top))
        }
    }
    return $true
}
[void][WinDump]::EnumWindows($cb, [IntPtr]::Zero)
if ($rows.Count -eq 0) { Write-Output "(no visible titled windows above 300x300)" }
else { $rows | ForEach-Object { Write-Output $_ } }
