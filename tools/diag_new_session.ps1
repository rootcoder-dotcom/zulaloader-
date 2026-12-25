$l = Get-Content 'C:\Zula\acklog.txt'
Write-Output ('satir=' + $l.Count)
Write-Output ('DEVICENOTRESET=' + @($l | Select-String 'DEVICENOTRESET Begin' -SimpleMatch).Count)
Write-Output ('ResetFails=' + @($l | Select-String 'Reset3DEnvironment Fail' -SimpleMatch).Count)
Write-Output ('3DHWreset=' + @($l | Select-String '3D Hardware reset' -SimpleMatch).Count)
$last = $l | Select-String -Pattern 'DEVICENOTRESET Begin|Reset3DEnvironment Fail|3D Hardware reset|Active window' | Select-Object -Last 8
foreach ($x in $last) { Write-Output (($x.LineNumber).ToString() + ': ' + $x.Line) }
