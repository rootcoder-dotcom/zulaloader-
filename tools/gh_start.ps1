# gh_start.ps1 - FAZ G/H olcum baslatma (oyun ZATEN acik olmali)
#   powershell -File tools\gh_start.ps1
# 1) acknex_mainwin penceresini bulur, 2) overlay.log/shinput.log temizler,
# 3) ZulaHelper.exe --pid <pid> YONETICI olarak baslatir (UAC onayi),
# 4) ilk loglari basar. Proxy BE tarafindan engellendigi icin FAZ H
#    kaniti stub_inject ile alinir (bkz. gh_stub.ps1).
$ErrorActionPreference = 'Continue'
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class GHStart {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
}
"@
$script:found = [IntPtr]::Zero
$script:fpid = 0
$cb = [GHStart+EnumProc]{ param($h, $l)
  $sb = New-Object System.Text.StringBuilder 128
  [GHStart]::GetClassNameW($h, $sb, 128) | Out-Null
  if ($sb.ToString() -eq 'acknex_mainwin') {
    $wpid = 0
    [GHStart]::GetWindowThreadProcessId($h, [ref]$wpid) | Out-Null
    $p = Get-Process -Id $wpid -ErrorAction SilentlyContinue
    if ($p -and $p.ProcessName -like 'zula*') { $script:found = $h; $script:fpid = $wpid; return $false }
  }
  return $true
}
$null = [GHStart]::EnumWindows($cb, [IntPtr]::Zero)
if ($script:found -eq [IntPtr]::Zero) { 'YOK: acknex_mainwin penceresi yok (oyun acik mi?)'; exit 2 }
"oyun hwnd=$($script:found) pid=$($script:fpid)"

Get-Process ZulaHelper -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400
Remove-Item C:\zula\overlay.log -Force -ErrorAction SilentlyContinue
Remove-Item C:\zula\shinput.log -Force -ErrorAction SilentlyContinue

Start-Process -FilePath 'C:\zula\ZulaHelper.exe' -ArgumentList '--pid',"$($script:fpid)" -WorkingDirectory 'C:\zula' -Verb RunAs
Start-Sleep -Seconds 4
$o = Get-Process ZulaHelper -ErrorAction SilentlyContinue
if ($o) { "ZulaHelper pid=$($o.Id) yasiyor" } else { 'ZulaHelper YOK (UAC reddedilmis olabilir)' }
'--- overlay.log ilk 20 ---'
Get-Content C:\zula\overlay.log -ErrorAction SilentlyContinue | Select-Object -First 20
