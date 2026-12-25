$ErrorActionPreference='SilentlyContinue'
$l=Get-Content 'C:\Zula\acklog.txt'
'--- 695..722 ---'
for ($i=694; $i -lt [Math]::Min($l.Count,722); $i++) { Write-Output (($i+1).ToString()+': '+$l[$i]) }
