$ErrorActionPreference = 'Continue'
"=== Display/TDR olaylari (son 30) ==="
try {
  Get-WinEvent -FilterHashtable @{ LogName='System'; StartTime=(Get-Date).AddDays(-2) } -ErrorAction Stop |
    Where-Object { $_.ProviderName -match 'Display|amd|nvlddmkm' -or $_.Message -match 'TDR|timeout|yanıt vermeyi durdurdu|stopped responding' } |
    Select-Object -First 30 TimeCreated, Id, ProviderName, LevelDisplayName, Message |
    Format-List | Out-String -Width 200
} catch { "hata: $($_.Exception.Message)" }
"=== Application Error / zula (son 20) ==="
try {
  Get-WinEvent -FilterHashtable @{ LogName='Application'; StartTime=(Get-Date).AddDays(-2) } -ErrorAction Stop |
    Where-Object { $_.Message -match 'zula' } |
    Select-Object -First 20 TimeCreated, Id, ProviderName, Message |
    Format-List | Out-String -Width 200
} catch { "hata: $($_.Exception.Message)" }
