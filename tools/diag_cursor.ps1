# imlec/kilit durumu
'--- surecler ---'
Get-Process zula,ZulaHelper,Taskmgr -ErrorAction SilentlyContinue |
  Select-Object ProcessName,Id,Responding,StartTime | Format-Table -AutoSize | Out-String

'--- overlay.log son 40 ---'
Get-Content 'C:\zula\overlay.log' -Tail 40 -ErrorAction SilentlyContinue
'--- watch.log son 10 ---'
Get-Content 'C:\zula\watch.log' -Tail 10 -ErrorAction SilentlyContinue

'--- yeni acklog (3D reset var mi) ---'
$l = Get-Content 'C:\Zula\acklog.txt' -ErrorAction SilentlyContinue
if ($l) {
  Write-Output ('satir=' + $l.Count)
  Write-Output ('3DHWreset=' + @($l | Select-String '3D Hardware reset' -SimpleMatch).Count)
  Write-Output ('DEVICENOTRESET=' + @($l | Select-String 'DEVICENOTRESET Begin' -SimpleMatch).Count)
  $l | Select-String -Pattern '3D Hardware reset|DEVICENOTRESET|Reset3DEnvironment|Active window' | Select-Object -Last 6 | ForEach-Object { Write-Output ($_.LineNumber.ToString() + ': ' + $_.Line) }
}

'--- AppHang (son 10 dk) ---'
$since = (Get-Date).AddMinutes(-10)
$app = Get-WinEvent -FilterHashtable @{ LogName='Application'; StartTime=$since } -ErrorAction SilentlyContinue |
       Where-Object { $_.Id -in 1000,1001,1002,1026 }
if ($app) { foreach ($a in $app | Select-Object -First 4) { Write-Output ($a.TimeCreated.ToString('HH:mm:ss') + ' id=' + $a.Id) } } else { 'AppHang YOK' }

'--- imlec gorunurluk ---'
Add-Type @"
using System; using System.Runtime.InteropServices;
public class CurInfo {
  [StructLayout(LayoutKind.Sequential)] public struct CURSORINFO { public int cbSize; public int flags; public IntPtr hCursor; public int ptScreenX; public int ptScreenY; }
  [DllImport("user32.dll")] public static extern bool GetCursorInfo(ref CURSORINFO ci);
}
"@
$ci = New-Object CurInfo+CURSORINFO
$ci.cbSize = [System.Runtime.InteropServices.Marshal]::SizeOf($ci)
if ([CurInfo]::GetCursorInfo([ref]$ci)) {
  Write-Output ('flags=' + $ci.flags + ' (1=SHOWING) hCursor=' + $ci.hCursor + ' pos=' + $ci.ptScreenX + ',' + $ci.ptScreenY)
}
