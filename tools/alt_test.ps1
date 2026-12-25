$ErrorActionPreference='SilentlyContinue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class K {
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
}
"@
$z = Get-Process zula | Select-Object -First 1
$h = $z.MainWindowHandle
[K]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 500
$before = [K]::GetForegroundWindow()
"SALT-ALT TESTI: fg=$before game=$h match=$($before -eq $h)"
# Alt down (0x12), 300 ms, Alt up
[K]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 300
[K]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 700
$after = [K]::GetForegroundWindow()
"son fg=$after match=$($after -eq $h)"
'--- overlay.log son 20 ---'
Get-Content 'C:\zula\overlay.log' -Tail 20
'--- yeni reset var mi ---'
$l = Get-Content 'C:\Zula\acklog.txt'
"DEVNOT=$(@($l | Select-String 'DEVICENOTRESET' -SimpleMatch).Count) ABORT=$(@($l | Select-String 'Program aborted' -SimpleMatch).Count)"
