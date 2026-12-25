# FAZ A/B: 20x ac/kapa (10 cift) + 30 sn kararlilik. Kanitlari sayar.
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class ZCyc {
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
  public static extern IntPtr OpenFileMappingW(uint acc, bool inh, string name);
  [DllImport("kernel32.dll", SetLastError=true)]
  public static extern IntPtr MapViewOfFile(IntPtr h, uint acc, uint hi, uint lo, UIntPtr n);
  [DllImport("kernel32.dll")] public static extern bool UnmapViewOfFile(IntPtr p);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
}
"@
$h = [ZCyc]::OpenFileMappingW(0x0002, $false, 'Local\zula_ctl')
if ($h -eq [IntPtr]::Zero) { throw ('OpenFileMappingW err=' + [Runtime.InteropServices.Marshal]::GetLastWin32Error()) }
$p = [ZCyc]::MapViewOfFile($h, 0x0002, 0, 0, [UIntPtr]::Zero)
if ($p -eq [IntPtr]::Zero) { throw ('MapViewOfFile err=' + [Runtime.InteropServices.Marshal]::GetLastWin32Error()) }
$flagsAddr = [IntPtr]::Add($p, 8)
$log = 'C:\zula\overlay.log'
function Count($pat) { @(Select-String -Path $log -Pattern $pat -ErrorAction SilentlyContinue).Count }
$bHk = Count '\[hk\] halka ->'; $bOpen = Count '\[menu\] ACILIS'; $bClose = Count '\[menu\] KAPANIS'
$bCo = Count '\[cur\] acilis'; $bCc = Count '\[cur\] kapanis'
"baslangic: halka=$bHk ACILIS=$bOpen KAPANIS=$bClose curA=$bCo curK=$bCc"
try {
  for ($i = 1; $i -le 20; $i++) {
    $f = [Runtime.InteropServices.Marshal]::ReadInt32($flagsAddr)
    [Runtime.InteropServices.Marshal]::WriteInt32($flagsAddr, $f -bor 0x400)
    Start-Sleep -Milliseconds 650
    if ($i % 4 -eq 0) { "  $i/20 tamam" }
  }
}
finally {
  [ZCyc]::UnmapViewOfFile($p) | Out-Null
  [ZCyc]::CloseHandle($h) | Out-Null
}
Start-Sleep -Seconds 2
"--- 20 dongu sonrasi ---"
"halka=$(Count '\[hk\] halka ->') ACILIS=$(Count '\[menu\] ACILIS') KAPANIS=$(Count '\[menu\] KAPANIS') curA=$(Count '\[cur\] acilis') curK=$(Count '\[cur\] kapanis')"
"--- 30 sn kararlilik ---"
Start-Sleep -Seconds 30
$p2 = Get-Process ZulaHelper -ErrorAction SilentlyContinue
if ($p2) { "ZulaHelper pid=$($p2.Id) responding=$($p2.Responding)" } else { 'ZulaHelper YOK' }
"son halka=$(Select-String -Path $log -Pattern '\[hk\] halka ->' | Select-Object -Last 1 | ForEach-Object { $_.Line })"
"hata satiri=$(Count '\[hata\]') cikis satiri=$(Count '\[cikis\]')"
