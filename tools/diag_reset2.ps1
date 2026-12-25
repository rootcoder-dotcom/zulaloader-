# yeni 3D hardware reset tanisi
$now = Get-Date
'--- surecler ---'
Get-Process zula,ZulaHelper -ErrorAction SilentlyContinue |
  Select-Object ProcessName,Id,Responding,StartTime | Format-Table -AutoSize | Out-String
if (-not (Get-Process zula -ErrorAction SilentlyContinue)) { 'zula KAPALI' }

'--- overlay.log son 45 ---'
Get-Content 'C:\zula\overlay.log' -Tail 45 -ErrorAction SilentlyContinue
'--- watch.log son 8 ---'
Get-Content 'C:\zula\watch.log' -Tail 8 -ErrorAction SilentlyContinue

'--- acklog: 3D reset / reset blogu ---'
$l = Get-Content 'C:\Zula\acklog.txt' -ErrorAction SilentlyContinue
if ($l) {
  Write-Output ('satir=' + $l.Count)
  Write-Output ('3DHWreset=' + @($l | Select-String '3D Hardware reset' -SimpleMatch).Count)
  Write-Output ('DEVICENOTRESET=' + @($l | Select-String 'DEVICENOTRESET Begin' -SimpleMatch).Count)
  $hits = $l | Select-String -Pattern 'DEVICENOTRESET|Reset3DEnvironment|3D Hardware reset|Active window'
  $last = $hits | Select-Object -Last 12
  foreach ($x in $last) { Write-Output ($x.LineNumber.ToString() + ': ' + $x.Line) }
  # son 3D Hardware reset cevresi
  $h = $l | Select-String -Pattern '3D Hardware reset' | Select-Object -Last 1
  if ($h) {
    $n = $h.LineNumber - 1
    $from = [Math]::Max(0, $n - 25); $to = [Math]::Min($l.Count - 1, $n + 10)
    Write-Output ('--- 3D Hardware reset cevresi (' + ($from+1) + '..' + ($to+1) + ') ---')
    for ($i = $from; $i -le $to; $i++) { Write-Output (($i+1).ToString() + ': ' + $l[$i]) }
  }
}

'--- Display/TDR + app hang (son 20 dk) ---'
$since = $now.AddMinutes(-20)
$ev = Get-WinEvent -FilterHashtable @{ LogName='System'; StartTime=$since } -ErrorAction SilentlyContinue |
      Where-Object { $_.ProviderName -match 'Display|amd|nvlddmkm' -or $_.Id -in 4101,4103,41 }
if ($ev) { foreach ($e in $ev | Select-Object -First 8) { Write-Output ($e.TimeCreated.ToString('HH:mm:ss') + ' ' + $e.ProviderName + ' id=' + $e.Id) } } else { 'TDR/display event YOK' }
$app = Get-WinEvent -FilterHashtable @{ LogName='Application'; StartTime=$since } -ErrorAction SilentlyContinue |
       Where-Object { $_.Id -in 1000,1001,1002,1026 }
if ($app) { foreach ($a in $app | Select-Object -First 5) { Write-Output ($a.TimeCreated.ToString('HH:mm:ss') + ' id=' + $a.Id + ' ' + (($a.Message -replace "`r`n",' ').Substring(0,[Math]::Min(90,$a.Message.Length)))) } } else { 'AppHang/Error YOK' }
