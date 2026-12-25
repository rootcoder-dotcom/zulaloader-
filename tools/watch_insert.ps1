# canli izleme: 45sn boyunca INSERT satirlari + fg degisimi
$end = (Get-Date).AddSeconds(45)
while ((Get-Date) -lt $end) {
    $lines = Select-String -Path 'C:\zula\overlay.log' -Pattern '\[hk\] INSERT' -ErrorAction SilentlyContinue
    $last = $lines | Select-Object -Last 1
    if ($last) { Write-Output ($last.Line) }
    Start-Sleep -Seconds 5
}
Write-Output '--- izleme bitti ---'
Select-String -Path 'C:\zula\overlay.log' -Pattern '\[hk\] INSERT' |
    Select-Object -Last 8 | ForEach-Object { $_.Line }
