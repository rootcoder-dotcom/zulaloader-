$ErrorActionPreference='SilentlyContinue'
'--- launcher/zula ---'
Get-Process zula_launcher,zula,zula_starter,ZulaPatcher -ErrorAction SilentlyContinue | Select-Object ProcessName,Id,MainWindowTitle | Format-Table -AutoSize | Out-String
'--- tum gorunur pencereler ---'
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class EW {
  public delegate bool CB(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(CB cb, IntPtr l);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern int GetWindowTextA(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);
}
"@
$cb = [EW+CB]{ param($h,$l)
  if ([EW]::IsWindowVisible($h)) {
    $t = New-Object System.Text.StringBuilder 256
    [EW]::GetWindowTextA($h,$t,256) | Out-Null
    if ($t.Length -gt 0) {
      $p=0; [EW]::GetWindowThreadProcessId($h,[ref]$p) | Out-Null
      Write-Output ("pid=$p hwnd=$h title=$t")
    }
  }
  return $true
}
[EW]::EnumWindows($cb,[IntPtr]::Zero) | Out-Null
