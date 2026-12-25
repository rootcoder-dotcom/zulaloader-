# ZF_REQ_MENU (1u<<10) bitini Local\zula_ctl ortak bellegine yazar.
# Overlay hotkey thread 10 ms'de bir okur ve g_open'u tersler.
# Kullanim: powershell -File tools\ctl_menu.ps1
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class ZCtl {
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
  public static extern IntPtr OpenFileMappingW(uint acc, bool inh, string name);
  [DllImport("kernel32.dll", SetLastError=true)]
  public static extern IntPtr MapViewOfFile(IntPtr h, uint acc, uint hi, uint lo, UIntPtr n);
  [DllImport("kernel32.dll")] public static extern bool UnmapViewOfFile(IntPtr p);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
}
"@
$MAP_WRITE = 0x0002
$VIEW_WRITE = 0x0002
$h = [ZCtl]::OpenFileMappingW($MAP_WRITE, $false, 'Local\zula_ctl')
if ($h -eq [IntPtr]::Zero) { throw ('OpenFileMappingW err=' + [Runtime.InteropServices.Marshal]::GetLastWin32Error()) }
$p = [ZCtl]::MapViewOfFile($h, $VIEW_WRITE, 0, 0, [UIntPtr]::Zero)
if ($p -eq [IntPtr]::Zero) { throw ('MapViewOfFile err=' + [Runtime.InteropServices.Marshal]::GetLastWin32Error()) }
try {
  # struct Zctl: magic@0 ver@4 flags@8 pid@12 ...
  $flagsAddr = [IntPtr]::Add($p, 8)
  $before = [Runtime.InteropServices.Marshal]::ReadInt32($flagsAddr)
  'flags before=0x' + ('{0:X8}' -f $before)
  [Runtime.InteropServices.Marshal]::WriteInt32($flagsAddr, $before -bor 0x400)  # ZF_REQ_MENU
  Start-Sleep -Milliseconds 250
  'flags after=0x' + ('{0:X8}' -f [Runtime.InteropServices.Marshal]::ReadInt32($flagsAddr))
}
finally {
  [ZCtl]::UnmapViewOfFile($p) | Out-Null
  [ZCtl]::CloseHandle($h) | Out-Null
}
