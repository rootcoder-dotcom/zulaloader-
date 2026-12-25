$l = Get-Content 'C:\zula\overlay.log'
Write-Output ('satir=' + $l.Count)
Write-Output ('INSERT satiri=' + @($l | Select-String '\[hk\] INSERT' -SimpleMatch).Count)
Write-Output ('menu acilis=' + @($l | Select-String '\[menu\] acilis' -SimpleMatch).Count)
Write-Output ('transparent KALDIRILDI=' + @($l | Select-String 'TRANSPARENT KALDIRILDI' -SimpleMatch).Count)
Write-Output '--- tum menu/[ex] satirlari ---'
$l | Select-String -Pattern '\[menu\]|\[ex\]|\[vis\]|\[inp\]'
