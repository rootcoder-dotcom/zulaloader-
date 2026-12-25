# oyun penceresi modu: exclusive fullscreen mi, pencere mi? + overlay z-order
Add-Type @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public class G {
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern int GetWindowLongW(IntPtr h, int i);
    [DllImport("user32.dll")] public static extern int GetSystemMetrics(int i);
    [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
    [DllImport("user32.dll")] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, uint cmd);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    public static string Info(IntPtr h) {
        RECT wr, cr;
        GetWindowRect(h, out wr); GetClientRect(h, out cr);
        int st = GetWindowLongW(h, -16);
        int ex = GetWindowLongW(h, -20);
        var c = new StringBuilder(128); GetClassNameW(h, c, 128);
        var t = new StringBuilder(128); GetWindowTextW(h, t, 128);
        return string.Format(
          "hwnd={0} cls={1} baslik={2}\n  rect={3},{4}-{5},{6} client={7}x{8}\n  style=0x{9:X8} ex=0x{10:X8} zoomed={11}\n  POPUP={12} CAPTION={13} TOPMOST={14} LAYERED={15} NOREDIR={16}",
          h, c, t, wr.L, wr.T, wr.R, wr.B, cr.R, cr.B, st, ex, IsZoomed(h),
          (st & 0x80000000) != 0, (st & 0x00C00000) != 0,
          (ex & 0x00000008) != 0, (ex & 0x00080000) != 0, (ex & 0x00200000) != 0);
    }
}
'@
$screenW = [G]::GetSystemMetrics(0)
$screenH = [G]::GetSystemMetrics(1)
Write-Output ('ekran=' + $screenW + 'x' + $screenH)
Write-Output ('fg=' + [G]::GetForegroundWindow())
Write-Output '--- fg pencere ---'
[G]::Info([G]::GetForegroundWindow())
# zula.exe pencereleri
Add-Type @'
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class Z {
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    public static IntPtr[] ByPid(uint want) {
        var list = new List<IntPtr>();
        EnumWindows((h, l) => {
            uint pid; GetWindowThreadProcessId(h, out pid);
            if (pid == want) list.Add(h);
            return true;
        }, IntPtr.Zero);
        return list.ToArray();
    }
}
'@
$zula = Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1
if ($zula) {
    Write-Output ('--- zula pid=' + $zula.Id + ' pencereleri ---')
    foreach ($h in [Z]::ByPid([uint32]$zula.Id)) {
        Write-Output ('gorunur=' + [Z]::IsWindowVisible($h))
        [G]::Info($h)
    }
}
Write-Output '--- overlay (ZulaHelper) penceresi z-order ---'
$ov = Get-Process ZulaHelper -ErrorAction SilentlyContinue | Select-Object -First 1
if ($ov) {
    foreach ($h in [Z]::ByPid([uint32]$ov.Id)) {
        Write-Output ('gorunur=' + [Z]::IsWindowVisible($h))
        [G]::Info($h)
    }
}
