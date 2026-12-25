# elevation/integrity: oyun vs overlay vs mevcut shell + foreground sahibi
Add-Type @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public class E {
    [DllImport("kernel32.dll", SetLastError=true)] public static extern IntPtr OpenProcess(uint acc, bool inh, uint pid);
    [DllImport("kernel32.dll", SetLastError=true)] public static extern bool CloseHandle(IntPtr h);
    [DllImport("advapi32.dll", SetLastError=true)] public static extern bool OpenProcessToken(IntPtr p, uint acc, out IntPtr tok);
    [DllImport("advapi32.dll", SetLastError=true)] public static extern bool GetTokenInformation(IntPtr tok, int cls, IntPtr buf, int len, out int ret);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("advapi32.dll", SetLastError=true)] public static extern bool ConvertSidToStringSidW(IntPtr sid, out IntPtr str);
    public static string Info(uint pid) {
        IntPtr p = OpenProcess(0x1000, false, pid);   /* QUERY_LIMITED_INFORMATION */
        if (p == IntPtr.Zero) return "OpenProcess FAIL err=" + Marshal.GetLastWin32Error();
        IntPtr tok;
        if (!OpenProcessToken(p, 0x0008, out tok)) { var e = Marshal.GetLastWin32Error(); CloseHandle(p); return "OpenProcessToken FAIL err=" + e; }
        string elev = "?";
        IntPtr b = Marshal.AllocHGlobal(16);
        int ret;
        if (GetTokenInformation(tok, 20 /*TokenElevation*/, b, 16, out ret))
            elev = "elevated=" + (Marshal.ReadInt32(b) != 0);
        Marshal.FreeHGlobal(b);
        string il = "?";
        if (GetTokenInformation(tok, 25 /*TokenIntegrityLevel*/, IntPtr.Zero, 0, out ret) || Marshal.GetLastWin32Error() == 122) {
            IntPtr b2 = Marshal.AllocHGlobal(ret);
            if (GetTokenInformation(tok, 25, b2, ret, out ret)) {
                IntPtr sid = Marshal.ReadIntPtr(b2);
                IntPtr s;
                if (ConvertSidToStringSidW(sid, out s)) { il = Marshal.PtrToStringUni(s); Marshal.FreeHGlobal(s); }
            }
            Marshal.FreeHGlobal(b2);
        }
        CloseHandle(tok); CloseHandle(p);
        return elev + " integritySID=" + il;
    }
    public static string Fg() {
        IntPtr h = GetForegroundWindow(); uint pid; GetWindowThreadProcessId(h, out pid);
        return "fg_hwnd=" + h + " pid=" + pid;
    }
}
'@
Write-Output ('ME: pid=' + $PID + ' ' + [E]::Info([uint32]$PID))
foreach ($n in @('zula','ZulaHelper','OpenCode','opencode')) {
    $ps = Get-Process $n -ErrorAction SilentlyContinue
    foreach ($p in $ps) { Write-Output ($n + ': pid=' + $p.Id + ' ' + [E]::Info([uint32]$p.Id)) }
}
Write-Output ([E]::Fg())
