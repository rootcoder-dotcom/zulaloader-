# C:\Zula son dosyalar + 3D/hardware reset metin aramasi
$since = (Get-Date).AddHours(-3)
'--- C:\Zula son yazilan 30 dosya ---'
Get-ChildItem 'C:\Zula' -Recurse -File -ErrorAction SilentlyContinue |
  Where-Object { $_.LastWriteTime -gt $since } |
  Sort-Object LastWriteTime -Descending |
  Select-Object -First 30 LastWriteTime,Length,FullName |
  Format-Table -AutoSize | Out-String -Width 250

'--- crash dump / log klasorleri ---'
Get-ChildItem 'C:\Zula' -Directory -ErrorAction SilentlyContinue | Select-Object Name | Format-Table -AutoSize | Out-String

'--- "3D" / "hardware" / "reset" gecen log satirlari (son 3 saat) ---'
$logs = Get-ChildItem 'C:\Zula' -Recurse -File -Include *.log,*.txt,*.ini,*.cfg,*.xml -ErrorAction SilentlyContinue |
        Where-Object { $_.LastWriteTime -gt $since -and $_.Length -lt 20MB }
foreach ($f in $logs) {
  $hits = Select-String -Path $f.FullName -Pattern '3D hardware|hardware reset|device removed|DXGI_ERROR|0x887A|reset' -ErrorAction SilentlyContinue
  if ($hits) {
    Write-Output ('FILE: ' + $f.FullName)
    foreach ($h in ($hits | Select-Object -Last 8)) { Write-Output ('  ' + $h.Line) }
  }
}
