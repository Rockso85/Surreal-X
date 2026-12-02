param(
    [string]$TitleLike = "Surreal Engine",
    [int]$Vk = 0x1B
)

# Posts WM_KEYDOWN/WM_KEYUP straight to a window we launched. This is test
# plumbing for the menu, not desktop input automation: nothing is injected into
# the user's session, and no window is activated.
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class WinPost {
    public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc cb, IntPtr lParam);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr hWnd, StringBuilder text, int count);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);

    private static string like;
    private static IntPtr found;

    private static bool Callback(IntPtr hWnd, IntPtr lParam) {
        if (!IsWindowVisible(hWnd)) return true;
        var sb = new StringBuilder(512);
        GetWindowTextW(hWnd, sb, 512);
        string t = sb.ToString();
        if (t.Length > 0 && t.IndexOf(like, StringComparison.OrdinalIgnoreCase) >= 0) { found = hWnd; return false; }
        return true;
    }

    public static string Send(string titleLike, int vk) {
        like = titleLike; found = IntPtr.Zero;
        EnumWindows(Callback, IntPtr.Zero);
        if (found == IntPtr.Zero) return "ERROR: no window matching '" + titleLike + "'";
        PostMessageW(found, 0x0100, (IntPtr)vk, (IntPtr)0x00000001); // WM_KEYDOWN
        PostMessageW(found, 0x0101, (IntPtr)vk, (IntPtr)0xC0000001); // WM_KEYUP
        return "posted WM_KEYDOWN vk=" + vk + " to " + found;
    }
}
"@

Write-Output ([WinPost]::Send($TitleLike, $Vk))
