# FAZ A/B durum kaniti: overlay + oyun penceresi exstyle/topmost/visible/z-order + imlec
$ErrorActionPreference = 'Continue'
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class AB2 {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, uint c);
  [DllImport("user32.dll", EntryPoint="GetWindowLongPtrW")] public static extern IntPtr GLP(IntPtr h, int i);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [StructLayout(LayoutKind.Sequential)] public struct CURSORINFO { public int cbSize; public int flags; public IntPtr hCursor; public int x; public int y; }
  [DllImport("user32.dll")] public static extern bool GetCursorInfo(ref CURSORINFO ci);
}
"@
$z = (Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1).Id
$o = (Get-Process ZulaHelper -ErrorAction SilentlyContinue | Select-Object -First 1).Id
"fg=$([AB2]::GetForegroundWindow()) zulaPid=$z helperPid=$o"
$rows = New-Object System.Collections.ArrayList
$cb = [AB2+EnumProc] {
  param($h, $l)
  $p = 0
  [AB2]::GetWindowThreadProcessId($h, [ref]$p) | Out-Null
  if ($p -eq $z -or $p -eq $o) {
    $c = New-Object System.Text.StringBuilder 128
    [AB2]::GetClassNameW($h, $c, 128) | Out-Null
    $ex = [long][AB2]::GLP($h, -20)
    $st = [long][AB2]::GLP($h, -16)
    $tr = (($ex -band 0x20) -ne 0)
    $tm = (($ex -band 0x8) -ne 0)
    $prev = [AB2]::GetWindow($h, 3)
    $role = if ($p -eq $o) { 'OVERLAY' } else { 'OYUN' }
    $line = '{0} hwnd={1} cls={2} vis={3} ex=0x{4:X} TRANSP={5} TOPMOST={6} style=0x{7:X} prev={8}' -f `
      $role, $h, $c.ToString(), [AB2]::IsWindowVisible($h), $ex, $tr, $tm, $st, $prev
    $null = $rows.Add($line)
  }
  return $true
}
$null = [AB2]::EnumWindows($cb, [IntPtr]::Zero)
$rows | ForEach-Object { $_ }
$ci = New-Object AB2+CURSORINFO
$ci.cbSize = [Runtime.InteropServices.Marshal]::SizeOf($ci)
if ([AB2]::GetCursorInfo([ref]$ci)) {
  'cursor(public) flags={0} show={1} h={2} pos={3},{4}' -f $ci.flags, (($ci.flags -band 1) -ne 0), $ci.hCursor, $ci.x, $ci.y
}
