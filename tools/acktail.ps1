$ErrorActionPreference = 'Continue'
$m = Select-String -Path 'C:\zula\acklog.txt' -Pattern '3D Hardware|Program aborted|SwitchVideo|Device Lost|Reset3D|Video mode'
$m | Select-Object -Last 25 | ForEach-Object { "$($_.LineNumber): $($_.Line)" }
"--- toplam eslesme: $($m.Count) ---"
