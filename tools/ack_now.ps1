$ErrorActionPreference='SilentlyContinue'
$f='C:\Zula\acklog.txt'
$l=Get-Content $f
"toplam=$($l.Count)  yazim=$((Get-Item $f).LastWriteTime.ToString('HH:mm:ss'))"
"DEVNOT=$(@($l | Select-String 'DEVICENOTRESET' -SimpleMatch).Count)  HW=$(@($l | Select-String '3D Hardware reset' -SimpleMatch).Count)  ABORT=$(@($l | Select-String 'Program aborted' -SimpleMatch).Count)"
'--- son 25 ---'
$from=[Math]::Max(0,$l.Count-25)
for ($i=$from; $i -lt $l.Count; $i++) { Write-Output (($i+1).ToString()+': '+$l[$i]) }
