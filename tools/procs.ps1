Get-Process zula_launcher, zula, ZulaHelper -ErrorAction SilentlyContinue |
    Select-Object Name, Id, StartTime | Format-Table -AutoSize | Out-String
