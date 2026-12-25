# overlay pencere cevap testi: SendMessageTimeout(WM_NULL) sureleri
Add-Type @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public class R {
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll", SetLastError=true)]
    public static extern IntPtr SendMessageTimeoutW(IntPtr h, uint msg, IntPtr wp, IntPtr lp,
        uint flags, uint timeout, out IntPtr res);
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    public static string[] Wins(uint want) {
        var list = new System.Collections.Generic.List<string>();
        EnumWindows((h, l) => {
            uint pid; GetWindowThreadProcessId(h, out pid);
            if (pid != want) return true;
            var c = new StringBuilder(128); GetClassNameW(h, c, 128);
            IntPtr r; var sw = System.Diagnostics.Stopwatch.StartNew();
            IntPtr ok = SendMessageTimeoutW(h, 0x0000, IntPtr.Zero, IntPtr.Zero,
                0x0002, 2500, out r);   /* SMTO_ABORTIFHUNG */
            sw.Stop();
            list.Add("hwnd=" + h + " cls=" + c + " visible=" + IsWindowVisible(h) +
                     " WM_NULL_ok=" + (ok != IntPtr.Zero) + " sure=" + sw.ElapsedMilliseconds + "ms");
            return true;
        }, IntPtr.Zero);
        return list.ToArray();
    }
}
'@
$p = Get-Process ZulaHelper -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $p) { 'ZulaHelper YOK'; exit 1 }
Write-Output ('pid=' + $p.Id + ' Responding=' + $p.Responding)
[R]::Wins([uint32]$p.Id) | ForEach-Object { $_ }
Write-Output '--- watch.log son 8 ---'
Get-Content 'C:\zula\watch.log' -Tail 8
Write-Output '--- overlay.log son 6 ---'
Get-Content 'C:\zula\overlay.log' -Tail 6
