$ErrorActionPreference='Continue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class IK2 {
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
}
"@
$z = Get-Process zula | Select-Object -First 1
[IK2]::SetForegroundWindow($z.MainWindowHandle) | Out-Null
Start-Sleep -Milliseconds 500
[IK2]::keybd_event(0x2D, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 80
[IK2]::keybd_event(0x2D, 0, 2, [UIntPtr]::Zero)
'INSERT gonderildi, 13 sn fps olcumu bekleniyor...'
Start-Sleep -Seconds 13
'--- fps/perf son 6 ---'
Get-Content 'C:\zula\overlay.log' | Select-String -Pattern '\[fps\]|\[perf\]' | Select-Object -Last 6 | ForEach-Object { $_.Line }
'--- son 6 satir ---'
Get-Content 'C:\zula\overlay.log' -Tail 6
'--- zula durum ---'
$z2 = Get-Process zula -ErrorAction SilentlyContinue
if ($z2) { 'zula yasiyor pid=' + $z2.Id + ' responding=' + $z2.Responding } else { 'zula KAPALI' }
