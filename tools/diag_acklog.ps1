# acklog analizi + crash dump zamanlari
$p = 'C:\Zula\acklog.txt'
$lines = Get-Content $p -ErrorAction SilentlyContinue
Write-Output ('acklog satir=' + $lines.Count)
$reset = $lines | Select-String -Pattern 'DEVICENOTRESET Begin' -SimpleMatch
Write-Output ('DEVICENOTRESET blok sayisi=' + @($reset).Count)
$fail = $lines | Select-String -Pattern 'Reset3DEnvironment Fail' -SimpleMatch
Write-Output ('Reset Fail sayisi=' + @($fail).Count)

'--- acklog ilk 25 satir ---'
$lines | Select-Object -First 25
'--- ilk DEVICENOTRESET cevresi ---'
$idx = $lines | Select-String -Pattern 'DEVICENOTRESET Begin' -SimpleMatch | Select-Object -First 1
if ($idx) {
  $n = $idx.LineNumber
  $from = [Math]::Max(0, $n - 12); $to = [Math]::Min($lines.Count - 1, $n + 6)
  for ($i = $from; $i -le $to; $i++) { Write-Output (($i+1).ToString() + ': ' + $lines[$i]) }
}

'--- CrashDumps / archive ---'
Get-ChildItem 'C:\Zula\CrashDumps','C:\Zula\archive' -Recurse -File -ErrorAction SilentlyContinue |
  Sort-Object LastWriteTime -Descending | Select-Object -First 12 LastWriteTime,Length,FullName |
  Format-Table -AutoSize | Out-String -Width 250

'--- C:\Zula\log klasoru ---'
Get-ChildItem 'C:\Zula\log' -File -ErrorAction SilentlyContinue |
  Sort-Object LastWriteTime -Descending | Select-Object -First 6 LastWriteTime,Length,Name |
  Format-Table -AutoSize | Out-String
