# tanI 12: fg penceresi kim + oyun odaktayken INSERT log'a duser mi?
Add-Type @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public class W {
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
    [DllImport("user32.dll")] public static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    public static string[] Dump() {
        var res = new System.Collections.Generic.List<string>();
        EnumWindows((h, l) => {
            uint pid; GetWindowThreadProcessId(h, out pid);
            var t = new StringBuilder(256); GetWindowTextW(h, t, 256);
            var c = new StringBuilder(256); GetClassNameW(h, c, 256);
            if (IsWindowVisible(h) && t.Length > 0)
                res.Add("hwnd=" + h + " pid=" + pid + " cls=" + c + " baslik=" + t);
            return true;
        }, IntPtr.Zero);
        return res.ToArray();
    }
    public static string Fg() { return "fg=" + GetForegroundWindow(); }
}
'@
'--- fg su an ---'
[W]::Fg()
'--- gorunur pencereler ---'
[W]::Dump() | ForEach-Object { $_ }
'--- log son 10 ---'
Get-Content 'C:\zula\overlay.log' -Tail 10
'--- logda son INSERT satiri ---'
Select-String -Path 'C:\zula\overlay.log' -Pattern '\[hk\] INSERT' | Select-Object -Last 5 | ForEach-Object { $_.Line }
