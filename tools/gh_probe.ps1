$ErrorActionPreference='Continue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class Probe {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll", EntryPoint="GetWindowLongPtrW")] public static extern IntPtr GetWindowLongPtrW(IntPtr h, int i);
}
"@
$g = (Get-Process zula).MainWindowHandle
$wr = New-Object Probe+RECT; $cr = New-Object Probe+RECT; $org = New-Object Probe+POINT
$null = [Probe]::GetWindowRect($g, [ref]$wr)
$null = [Probe]::GetClientRect($g, [ref]$cr)
$org.X = $cr.Left; $org.Y = $cr.Top
$null = [Probe]::ClientToScreen($g, [ref]$org)
$st = [Probe]::GetWindowLongPtrW($g, -16).ToInt64()
$ex = [Probe]::GetWindowLongPtrW($g, -20).ToInt64()
"hwnd=$g fg=$([Probe]::GetForegroundWindow())"
"style=0x{0:X} caption={1} thick={2} popup={3}" -f $st, (($st -band 0xC00000) -ne 0), (($st -band 0x40000) -ne 0), (($st -band 0x80000000) -ne 0)
"ex=0x{0:X}" -f $ex
"window=$($wr.Left),$($wr.Top),$($wr.Right),$($wr.Bottom) client=$($cr.Right)x$($cr.Bottom) clientOrg=$($org.X),$($org.Y)"
