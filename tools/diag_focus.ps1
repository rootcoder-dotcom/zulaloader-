# acklog: focus kaybi + 3D reset iliskisi
$p = 'C:\Zula\acklog.txt'
$lines = Get-Content $p
$out = 'C:\zula\acklog_focus.txt'
$sel = @()
for ($i = 0; $i -lt $lines.Count; $i++) {
  if ($lines[$i] -match 'Active window|WM_ACTIVATEAPP|DEVICENOTRESET|Reset3DEnvironment|DirectX:|Continue|Paused') {
    $sel += (($i+1).ToString() + ': ' + $lines[$i])
  }
}
$sel | Set-Content $out -Encoding UTF8
Write-Output ('yazildi: ' + $out + ' satir=' + $sel.Count)
Write-Output '--- ilk 40 ---'
$sel | Select-Object -First 40
Write-Output '--- son 40 ---'
$sel | Select-Object -Last 40
