# kabul 16: surec listesinde konsol/loader yok + overlay hayatta
$ps = Get-Process | Where-Object {
    $_.ProcessName -match '^(loader|conhost|OpenConsole|WindowsTerminal)$' -or
    $_.ProcessName -eq 'ZulaHelper'
} | Select-Object ProcessName, Id, StartTime
if ($ps) { $ps | Format-Table -AutoSize | Out-String } else { 'HICBIR YOK' }
$loaders = @($ps | Where-Object ProcessName -eq 'loader')
$cons    = @($ps | Where-Object ProcessName -match '^(loader|conhost|OpenConsole|WindowsTerminal)$')
if ($loaders.Count -eq 0 -and $cons.Count -eq 0) { 'KABUL16-SUREC: loader/conhost YOK' }
else { 'KABUL16-SUREC: VAR -> GECMEDİ' }
'--- log sonu ---'
Get-Content 'C:\zula\overlay.log' -Tail 6
