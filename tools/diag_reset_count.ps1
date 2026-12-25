# 3D Hardware reset failure olaylarinin dagilimi
$lines = Get-Content 'C:\Zula\acklog.txt'
$hits = @()
for ($i = 0; $i -lt $lines.Count; $i++) {
  if ($lines[$i] -match 'Error E-2113929204') { $hits += ($i+1) }
}
Write-Output ('Error E-2113929204 sayisi=' + $hits.Count)
Write-Output ('satir numaralari: ' + ($hits -join ', '))
Write-Output ('toplam satir=' + $lines.Count)
