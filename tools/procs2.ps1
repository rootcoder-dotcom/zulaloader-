Get-Process | Where-Object { $_.ProcessName -match 'zula|launch' } |
    Select-Object ProcessName, Id, StartTime | Format-Table -AutoSize | Out-String
