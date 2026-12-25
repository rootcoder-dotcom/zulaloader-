# ZulaHelper oldu + "3D hardware reset" tanisi
$since = (Get-Date).AddMinutes(-25)
'--- surecler ---'
Get-Process zula,ZulaHelper -ErrorAction SilentlyContinue |
  Select-Object ProcessName,Id,Responding,StartTime | Format-Table -AutoSize | Out-String
if (-not (Get-Process ZulaHelper -ErrorAction SilentlyContinue)) { 'ZulaHelper CALISMIYOR (oldu)' }

'--- overlay.log son 25 ---'
Get-Content 'C:\zula\overlay.log' -Tail 25 -ErrorAction SilentlyContinue
'--- watch.log son 12 ---'
Get-Content 'C:\zula\watch.log' -Tail 12 -ErrorAction SilentlyContinue

'--- Application Error/Hang (son 25 dk) ---'
$app = Get-WinEvent -FilterHashtable @{ LogName='Application'; StartTime=$since } -ErrorAction SilentlyContinue |
       Where-Object { $_.Id -in 1000,1001,1002,1026 }
if ($app) { foreach ($a in $app | Select-Object -First 6) {
    Write-Output ($a.TimeCreated.ToString('HH:mm:ss') + ' id=' + $a.Id + ' :: ' + (($a.Message -replace "`r`n",' '))) }
} else { 'app error/hang YOK' }

'--- "3D hardware reset" metin arama (Zula klasoru) ---'
$roots = @('C:\Program Files (x86)\Zula','C:\Program Files\Zula','C:\Zula','D:\Zula','C:\Games\Zula')
foreach ($r in $roots) {
  if (Test-Path $r) { Write-Output ('ROOT: ' + $r) }
}
$hits = Get-ChildItem 'C:\Program Files (x86)','C:\Program Files','C:\Games','D:\' -Directory -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -match 'zula|loca|steam' } | Select-Object -First 10
$hits | Select-Object FullName | Format-Table -AutoSize | Out-String

'--- zula surec yolu ---'
$z = Get-Process zula -ErrorAction SilentlyContinue
if ($z) { Write-Output ('zula path: ' + $z.Path) }
