$ErrorActionPreference='SilentlyContinue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class FG {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
}
"@
$z = Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $z) { 'zula KAPALI'; exit 1 }
'zula pid=' + $z.Id + ' hwnd=' + $z.MainWindowHandle
[FG]::ShowWindow($z.MainWindowHandle, 9) | Out-Null
[FG]::SetForegroundWindow($z.MainWindowHandle) | Out-Null
Start-Sleep -Milliseconds 1200
'fg=' + [FG]::GetForegroundWindow() + ' match=' + ([FG]::GetForegroundWindow() -eq $z.MainWindowHandle)
'--- overlay son 12 ---'
Get-Content 'C:\zula\overlay.log' -Tail 12
