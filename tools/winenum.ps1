Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class E {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
}
"@
$target = (Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1).Id
if (-not $target) { 'zula yok'; exit }
$fg = [E]::GetForegroundWindow()
"zula pid=$target foreground=$fg"
$cb = [E+EnumProc]{
  param($h, $l)
  $pid2 = 0
  [E]::GetWindowThreadProcessId($h, [ref]$pid2) | Out-Null
  if ($pid2 -eq $target) {
    $c = New-Object System.Text.StringBuilder 256
    $t = New-Object System.Text.StringBuilder 256
    [E]::GetClassNameW($h, $c, 256) | Out-Null
    [E]::GetWindowTextW($h, $t, 256) | Out-Null
    $vis = [E]::IsWindowVisible($h)
    "hwnd=$h vis=$vis fg=$($h -eq $fg) cls='$($c.ToString())' title='$($t.ToString())'"
  }
  return $true
}
[E]::EnumWindows($cb, [IntPtr]::Zero) | Out-Null
