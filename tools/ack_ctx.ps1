$ErrorActionPreference='SilentlyContinue'
$l = Get-Content 'C:\Zula\acklog.txt'
"toplam=$($l.Count)  yazim=$((Get-Item 'C:\Zula\acklog.txt').LastWriteTime)"
"3DHW=$( @($l | Select-String '3D Hardware reset' -SimpleMatch).Count )  DEVNOT=$( @($l | Select-String 'DEVICENOTRESET' -SimpleMatch).Count )  ABORT=$( @($l | Select-String 'Program aborted' -SimpleMatch).Count )"
'--- 1435..1465 ---'
for ($i=1434; $i -lt [Math]::Min($l.Count,1465); $i++) { Write-Output (($i+1).ToString()+': '+$l[$i]) }
'--- son 30 satir ---'
$from=[Math]::Max(0,$l.Count-30)
for ($i=$from; $i -lt $l.Count; $i++) { Write-Output (($i+1).ToString()+': '+$l[$i]) }
