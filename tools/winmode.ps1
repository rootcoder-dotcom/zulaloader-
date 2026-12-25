$ErrorActionPreference = 'SilentlyContinue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class W {
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern int GetWindowLong(IntPtr h, int i);
  [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern IntPtr GetMonitorInfo(IntPtr h);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
}
"@
$p = Get-Process zula
$h = $p.MainWindowHandle
$r = New-Object W+RECT; [W]::GetWindowRect($h, [ref]$r) | Out-Null
$c = New-Object W+RECT; [W]::GetClientRect($h, [ref]$c) | Out-Null
$style = [W]::GetWindowLong($h, -16)
$ex = [W]::GetWindowLong($h, -20)
$fg = [W]::GetForegroundWindow()
$fpid = 0; [W]::GetWindowThreadProcessId($fg, [ref]$fpid) | Out-Null
"zula pid=$($p.Id) hwnd=$h responding=$($p.Responding)"
"rect=$($r.L),$($r.T)-$($r.R),$($r.B) size=$($r.R-$r.L)x$($r.B-$r.T)"
"client=$($c.R)x$($c.B)"
("style=0x{0:X8} ex=0x{1:X8} zoomed={2}" -f $style, $ex, [W]::IsZoomed($h))
"fg=$fg fgpid=$fpid"
'--- config graphics ---'
Get-Content 'C:\Zula\Game\config.ini' | Select-Object -First 20
'--- acklog son satirlar ---'
Get-Content 'C:\Zula\acklog.txt' -Tail 15
