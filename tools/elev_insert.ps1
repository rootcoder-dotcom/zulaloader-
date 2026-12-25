# Yonetici yetkisiz PowerShell'den INSERT enjeksiyonu UIPI'ye takiliyor.
# Bu betik -Verb RunAs ile elevasyonlu calistirilir; oyun foreground iken
# INSERT basin+birak yapar ve GetAsyncKeyState geri okumasini yazar.
$ErrorActionPreference = 'Continue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class EK {
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
  [DllImport("user32.dll")] public static extern short GetAsyncKeyState(int vk);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
}
"@
$w = [Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
'elevated=' + $w.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
$z = Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $z) { 'HATA: zula yok'; exit 1 }
[EK]::SetForegroundWindow($z.MainWindowHandle) | Out-Null
Start-Sleep -Milliseconds 700
'fg-match=' + ([EK]::GetForegroundWindow() -eq $z.MainWindowHandle)
[EK]::keybd_event(0x2D, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 120
'down=0x' + ('{0:X4}' -f ([int][EK]::GetAsyncKeyState(0x2D) -band 0xFFFF))
[EK]::keybd_event(0x2D, 0, 2, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 300
'after=0x' + ('{0:X4}' -f ([int][EK]::GetAsyncKeyState(0x2D) -band 0xFFFF))
