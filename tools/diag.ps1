# tanI: zulaHelper yanit vermiyor - log + surec + olcum durumu
'--- surecler ---'
Get-Process | Where-Object { $_.ProcessName -match '^(ZulaHelper|PresentMon|powershell|loader)$' } |
    Select-Object ProcessName, Id, StartTime, @{n='Yanit';e={ $_.Responding }} |
    Format-Table -AutoSize | Out-String
'--- pm_baseline.txt ---'
if (Test-Path 'C:\zula\pm_baseline.txt') { Get-Content 'C:\zula\pm_baseline.txt' } else { 'YOK' }
'--- overlay.log son 20 ---'
if (Test-Path 'C:\zula\overlay.log') { Get-Content 'C:\zula\overlay.log' -Tail 20 } else { 'YOK' }
