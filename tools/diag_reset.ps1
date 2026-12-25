# 3D hardware reset / TDR / reboot tanisi
$since = (Get-Date).AddMinutes(-15)
'--- makine acilis zamani ---'
$os = Get-CimInstance Win32_OperatingSystem
Write-Output ('LastBootUpTime=' + $os.LastBootUpTime.ToString('dd.MM.yyyy HH:mm:ss') + '  simdi=' + (Get-Date).ToString('HH:mm:ss'))

'--- surecler ---'
Get-Process zula,ZulaHelper,OpenCode -ErrorAction SilentlyContinue |
  Select-Object ProcessName,Id,Responding,StartTime | Format-Table -AutoSize | Out-String

'--- Display / TDR (System, son 15 dk) ---'
$disp = Get-WinEvent -FilterHashtable @{ LogName='System'; StartTime=$since } -ErrorAction SilentlyContinue |
        Where-Object { $_.ProviderName -match 'Display|amd|nvlddmkm' -or $_.Id -in 4101,4103,41,1001 }
if ($disp) { foreach ($d in $disp | Select-Object -First 12) {
    Write-Output ($d.TimeCreated.ToString('HH:mm:ss') + ' ' + $d.ProviderName + ' id=' + $d.Id + ' :: ' + (($d.Message -replace "`r`n",' ').Substring(0, [Math]::Min(180, $d.Message.Length))))
} } else { 'display/TDR event YOK' }

'--- Application Error / Hang (son 15 dk) ---'
$app = Get-WinEvent -FilterHashtable @{ LogName='Application'; StartTime=$since } -ErrorAction SilentlyContinue |
       Where-Object { $_.Id -in 1000,1001,1002,1026 }
if ($app) { foreach ($a in $app | Select-Object -First 8) {
    Write-Output ($a.TimeCreated.ToString('HH:mm:ss') + ' id=' + $a.Id + ' :: ' + (($a.Message -replace "`r`n",' '))) }
} else { 'app error/hang YOK' }

'--- overlay.log son 10 ---'
Get-Content 'C:\zula\overlay.log' -Tail 10 -ErrorAction SilentlyContinue
'--- watch.log son 6 ---'
Get-Content 'C:\zula\watch.log' -Tail 6 -ErrorAction SilentlyContinue
