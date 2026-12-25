$ErrorActionPreference = 'SilentlyContinue'
'--- C:\Zula\Game BE/dinput dosyalari ---'
Get-ChildItem 'C:\Zula\Game' -Force |
    Where-Object { $_.Name -match 'Battl|BEClient|BEService|BEDaisy|dinput8' } |
    Select-Object Name, Length, LastWriteTime | Format-Table -AutoSize | Out-String
'--- BE klasorleri ---'
foreach ($base in @('C:\Zula', 'C:\Program Files (x86)\Common Files', 'C:\Program Files\Common Files')) {
    Get-ChildItem $base -Directory -Force |
        Where-Object { $_.Name -match 'Battl' } |
        ForEach-Object { $_.FullName }
}
'--- servisler ---'
Get-Service | Where-Object { $_.Name -match 'BE|Battl' } |
    Select-Object Name, Status, StartType | Format-Table -AutoSize | Out-String
'--- dinput8 durumu ---'
if (Test-Path 'C:\Zula\Game\dinput8.dll') { 'proxy VAR: ' + (Get-Item 'C:\Zula\Game\dinput8.dll').Length } else { 'dinput8.dll YOK' }
