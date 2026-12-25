$ErrorActionPreference='SilentlyContinue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class AT {
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);
}
"@
function AltTab {
  [AT]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero)
  Start-Sleep -Milliseconds 60
  [AT]::keybd_event(0x09, 0, 0, [UIntPtr]::Zero)
  Start-Sleep -Milliseconds 60
  [AT]::keybd_event(0x09, 0, 2, [UIntPtr]::Zero)
  Start-Sleep -Milliseconds 60
  [AT]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero)
}
$z = Get-Process zula | Select-Object -First 1
if (-not $z) { 'zula yok'; exit 1 }
$h = $z.MainWindowHandle
[AT]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 700
$fg = [AT]::GetForegroundWindow()
"baslangic fg=$fg game=$h match=$($fg -eq $h)"
"alt-tab -> disari"
AltTab
Start-Sleep -Milliseconds 1500
$fg2 = [AT]::GetForegroundWindow()
$p2 = 0; [AT]::GetWindowThreadProcessId($fg2, [ref]$p2) | Out-Null
"disarida fg=$fg2 fgpid=$p2"
"alt-tab -> oyuna"
AltTab
Start-Sleep -Milliseconds 1800
$fg3 = [AT]::GetForegroundWindow()
$p3 = 0; [AT]::GetWindowThreadProcessId($fg3, [ref]$p3) | Out-Null
"donus fg=$fg3 fgpid=$p3 match=$($fg3 -eq $h)"
$z2 = Get-Process zula -ErrorAction SilentlyContinue
if ($z2) { "zula yasiyor pid=$($z2.Id) responding=$($z2.Responding)" } else { 'zula KAPALI (reset/abort)' }
