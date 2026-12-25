$ErrorActionPreference='SilentlyContinue'
'--- [vis]/[menu] satirlari ---'
Get-Content 'C:\zula\overlay.log' | Select-String -Pattern '\[vis\]|\[menu\]' | ForEach-Object { $_.Line }
'--- son 5 ---'
Get-Content 'C:\zula\overlay.log' -Tail 5
