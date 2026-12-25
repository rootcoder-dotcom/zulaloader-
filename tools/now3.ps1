$ErrorActionPreference='SilentlyContinue'
"simdi=" + (Get-Date).ToString('HH:mm:ss')
Get-Process zula,ZulaHelper | Select-Object ProcessName,Id,Responding,StartTime,MainWindowHandle | Format-Table -AutoSize | Out-String
'--- config [graphics] ---'
Get-Content 'C:\Zula\Game\config.ini' -TotalCount 22
'--- login.ini ---'
Get-Content 'C:\Zula\login.ini'
'--- en yeni zula log ---'
Get-ChildItem 'C:\Zula\log' | Sort-Object LastWriteTime -Descending | Select-Object -First 3 Name,Length,LastWriteTime | Format-Table -AutoSize | Out-String
'--- overlay.log son 15 ---'
Get-Content 'C:\zula\overlay.log' -Tail 15
