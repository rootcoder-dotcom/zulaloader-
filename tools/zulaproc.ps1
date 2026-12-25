$ErrorActionPreference='SilentlyContinue'
Get-Process | Where-Object { $_.ProcessName -like '*zula*' -or $_.ProcessName -like '*Zula*' } | Select-Object ProcessName,Id,MainWindowHandle,MainWindowTitle,StartTime | Format-Table -AutoSize | Out-String
