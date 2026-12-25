# anlik durum
'--- surecler ---'
Get-Process zula,ZulaHelper,loader -ErrorAction SilentlyContinue |
  Select-Object ProcessName,Id,Responding,StartTime | Format-Table -AutoSize | Out-String
'--- overlay.log son 18 ---'
Get-Content 'C:\zula\overlay.log' -Tail 18 -ErrorAction SilentlyContinue
'--- acklog ilk 8 ---'
Get-Content 'C:\Zula\acklog.txt' -TotalCount 8 -ErrorAction SilentlyContinue
'--- acklog son 8 ---'
Get-Content 'C:\Zula\acklog.txt' -Tail 8 -ErrorAction SilentlyContinue
'--- integrity ---'
$z = Get-Process zula -ErrorAction SilentlyContinue
$o = Get-Process ZulaHelper -ErrorAction SilentlyContinue
foreach ($p in @($z,$o)) {
  if ($p) {
    $h = $p.Handle
    try {
      $tok = [System.Diagnostics.Process]::GetProcessById($p.Id)
      Write-Output ($p.ProcessName + ' pid=' + $p.Id)
    } catch {}
  }
}
