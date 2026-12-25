$ErrorActionPreference='SilentlyContinue'
"simdi=" + (Get-Date).ToString('HH:mm:ss')
$z = Get-Process zula
if ($z) {
  "zula pid=$($z.Id) responding=$($z.Responding) start=$($z.StartTime.ToString('HH:mm:ss')) hwnd=$($z.MainWindowHandle) title='$($z.MainWindowTitle)'"
} else { 'zula KAPALI' }
$o = Get-Process ZulaHelper
if ($o) { "overlay pid=$($o.Id) responding=$($o.Responding) start=$($o.StartTime.ToString('HH:mm:ss'))" } else { 'overlay KAPALI' }
'--- overlay.log son 12 ---'
Get-Content 'C:\zula\overlay.log' -Tail 12
'--- acklog son 8 ---'
Get-Content 'C:\Zula\acklog.txt' -Tail 8
'--- zula pencereleri ---'
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class E {
  public delegate bool CB(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(CB cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);
  [DllImport("user32.dll")] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
}
"@
$pidTarget = if ($z) { $z.Id } else { 0 }
$cb = [E+CB]{ param($h,$l)
  $p = 0; [E]::GetWindowThreadProcessId($h, [ref]$p) | Out-Null
  if ($p -eq $pidTarget) {
    $c = New-Object System.Text.StringBuilder 128
    $t = New-Object System.Text.StringBuilder 256
    [E]::GetClassName($h,$c,128) | Out-Null
    [E]::GetWindowText($h,$t,256) | Out-Null
    Write-Output ("hwnd=$h vis=$([E]::IsWindowVisible($h)) cls=$c title=$t")
  }
  return $true
}
[E]::EnumWindows($cb, [IntPtr]::Zero) | Out-Null
