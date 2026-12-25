$ErrorActionPreference='Continue'
'=== zuladrv2 service ==='
sc.exe query zuladrv2
'=== zuladrv service ==='
sc.exe query zuladrv
'=== services matching zula ==='
Get-CimInstance Win32_Service | Where-Object { $_.Name -like '*zula*' -or $_.PathName -like '*zula*' } | Select-Object Name,State,StartMode,PathName | Format-Table -AutoSize | Out-String
'=== driver file ==='
Get-Item 'C:\zula\zuladrv.sys','C:\Users\Baran\Desktop\zula\build\zuladrv.sys' -ErrorAction SilentlyContinue | Select-Object FullName,Length,LastWriteTime | Format-Table -AutoSize | Out-String
