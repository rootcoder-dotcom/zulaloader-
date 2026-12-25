# hang izleyici: surec olene kadar bekle, sonra watch.log + overlay.log sonu
$t0 = Get-Date
$dead = $false
while (((Get-Date) - $t0).TotalSeconds -lt 180) {
    $p = Get-Process ZulaHelper -ErrorAction SilentlyContinue
    if (-not $p) { $dead = $true; break }
    $resp = $p.Responding
    if (-not $resp) {
        Write-Output ('YANIT YOK tespit: ' + (Get-Date).ToString('HH:mm:ss') + ' pid=' + $p.Id)
    }
    Start-Sleep -Seconds 1
}
if ($dead) { Write-Output ('SUrEC OLDU: ' + (Get-Date).ToString('HH:mm:ss')) }
else       { Write-Output ('180sn doldu, surec hala: ' + ((Get-Process ZulaHelper -ErrorAction SilentlyContinue).Id)) }

Write-Output '--- watch.log ---'
if (Test-Path 'C:\zula\watch.log') { Get-Content 'C:\zula\watch.log' } else { 'watch.log YOK' }
Write-Output '--- overlay.log son 12 ---'
Get-Content 'C:\zula\overlay.log' -Tail 12
Write-Output '--- WER AppHang son kayit ---'
Get-WinEvent -FilterHashtable @{ LogName='Application'; Id=1001; StartTime=(Get-Date).AddMinutes(-5) } -ErrorAction SilentlyContinue |
  Select-Object -First 1 | ForEach-Object { $_.TimeCreated.ToString('HH:mm:ss') + ' ' + (($_.Message -split "`r`n")[0]) }
