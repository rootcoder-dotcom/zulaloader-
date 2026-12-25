# acklog: son kesintisiz DEVICENOTRESET fail dizisinin baslangici ve cevresi
$lines = Get-Content 'C:\Zula\acklog.txt'
$lastActive = -1; $lastInactive = -1
for ($i = 0; $i -lt $lines.Count; $i++) {
  if ($lines[$i] -match 'Active window zula$') { $lastActive = $i }
  if ($lines[$i] -match 'Active window zula degil') { $lastInactive = $i }
}
Write-Output ('son Active window zula satiri=' + ($lastActive+1))
Write-Output ('son Active window zula degil satiri=' + ($lastInactive+1))

# kesintisiz fail dizisi baslangici: ilk 'Reset3DEnvironment Fail' in son 400 satirda ilk gorundugu yer
$start = [Math]::Max(0, $lines.Count - 400)
$first = -1
for ($i = $start; $i -lt $lines.Count; $i++) {
  if ($lines[$i] -match 'Reset3DEnvironment Fail') { $first = $i; break }
}
Write-Output ('son 400 satirda ilk fail=' + ($first+1))
$from = [Math]::Max(0, $first - 60); $to = [Math]::Min($lines.Count - 1, $first + 20)
Write-Output ('--- cevre ' + ($from+1) + '..' + ($to+1) + ' ---')
for ($i = $from; $i -le $to; $i++) { Write-Output (($i+1).ToString() + ': ' + $lines[$i]) }
