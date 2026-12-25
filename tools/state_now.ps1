$ErrorActionPreference = 'SilentlyContinue'
'--- surecler ---'
Get-Process zula,ZulaHelper |
  Select-Object ProcessName,Id,Responding,StartTime,MainWindowHandle |
  Format-Table -AutoSize | Out-String

'--- overlay.log son 25 ---'
Get-Content 'C:\zula\overlay.log' -Tail 25

'--- acklog reset satirlari ---'
$l = Get-Content 'C:\Zula\acklog.txt'
if ($l) {
  $h = $l | Select-String -Pattern 'DEVICENOTRESET|Reset3DEnvironment|3D Hardware reset|Program aborted'
  foreach ($x in ($h | Select-Object -Last 12)) {
    Write-Output ($x.LineNumber.ToString() + ': ' + $x.Line)
  }
} else { 'acklog YOK' }

'--- config ---'
Get-Content 'C:\Zula\Game\config.ini' | Select-String -Pattern 'fullscreen|reswidth|resheight|vsync|fpslock' -SimpleMatch
