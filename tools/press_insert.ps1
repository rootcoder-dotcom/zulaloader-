$ErrorActionPreference='Continue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class IK {
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
}
"@
$z = Get-Process zula | Select-Object -First 1
[IK]::SetForegroundWindow($z.MainWindowHandle) | Out-Null
Start-Sleep -Milliseconds 600
'fg match=' + ([IK]::GetForegroundWindow() -eq $z.MainWindowHandle)
# INSERT bas + birak
[IK]::keybd_event(0x2D, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 80
[IK]::keybd_event(0x2D, 0, 2, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 500
'--- overlay son 8 ---'
Get-Content 'C:\zula\overlay.log' -Tail 8
