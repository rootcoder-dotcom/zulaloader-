# overlay.exe --auto testi (oyun ACIK -> launcher atlanmali, konsol gizli)
$root = "C:\Users\Baran\Desktop\zula"
Remove-Item "C:\zula\overlay.log" -ErrorAction SilentlyContinue

Get-Process overlay -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 1

$gp = (Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1).Id
if (-not $gp) { Write-Output "ZULA YOK (--auto testi icin oyun acik olmali)"; exit 1 }
Write-Output "zula pid=$gp (mevcut)"

Start-Process -FilePath "$root\build\overlay.exe" -ArgumentList "--auto"
Start-Sleep -Seconds 6

Write-Output "===== overlay.log ====="
Get-Content "C:\zula\overlay.log" -ErrorAction SilentlyContinue

$ov = (Get-Process overlay -ErrorAction SilentlyContinue | Select-Object -First 1)
if (-not $ov) { Write-Output "OVERLAY YOK - --auto BASARISIZ"; exit 1 }
Write-Output "overlay pid=$($ov.Id) responding=$($ov.Responding)"

# gorunur pencere siniflari (konsol GIZLI olmali)
Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class WA {
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern int GetClassNameA(IntPtr h, StringBuilder s, int n);
    public static List<string> Wins(uint pid) {
        var r = new List<string>();
        EnumWindows(delegate(IntPtr h, IntPtr l) {
            uint p = 0; GetWindowThreadProcessId(h, out p);
            if (p == pid && IsWindowVisible(h)) {
                var sb = new StringBuilder(256); GetClassNameA(h, sb, 256);
                r.Add(sb.ToString());
            }
            return true;
        }, IntPtr.Zero);
        return r;
    }
}
"@
$wins = [WA]::Wins([uint32]$ov.Id)
Write-Output "gorunur pencereler: $(if($wins.Count){$wins -join ', '}else{'YOK'})"
Write-Output "konsol (ConsoleWindowClass) var mi: $([bool]($wins -contains 'ConsoleWindowClass'))"

# INSERT -> menu
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class KA {
    [DllImport("user32.dll")] public static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
}
"@
[KA]::keybd_event(0x2D, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 150
[KA]::keybd_event(0x2D, 0, 2, [UIntPtr]::Zero)
Start-Sleep -Seconds 2

Write-Output "===== overlay.log (INSERT sonrasi) ====="
Get-Content "C:\zula\overlay.log" -ErrorAction SilentlyContinue
