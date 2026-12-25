# kabul 16 kesin test: loader --quiet -> 2 sn icinde loader + onun conhost'u yok mu?
$t0 = Get-Date
$p = Start-Process -FilePath 'C:\zula\loader.exe' -ArgumentList '--quiet' -PassThru
Start-Sleep -Milliseconds 300
$newCon = @(Get-Process conhost -ErrorAction SilentlyContinue |
            Where-Object { $_.StartTime -ge $t0.AddSeconds(-1) })
Write-Output ('loader pid=' + $p.Id + ' 300ms sonra yasiyor=' + (-not $p.HasExited))
Write-Output ('yeni conhost sayisi=' + $newCon.Count)
Start-Sleep -Seconds 2
$alive2 = $false
try { $null = Get-Process -Id $p.Id -ErrorAction Stop; $alive2 = $true } catch { $alive2 = $false }
Write-Output ('2sn sonra loader yasiyor=' + $alive2)
$fin = Get-Date
$ch2 = @(Get-Process conhost -ErrorAction SilentlyContinue |
         Where-Object { $_.StartTime -ge $t0.AddSeconds(-1) -and $_.StartTime -le $fin })
foreach ($c in $ch2) { Write-Output ('conhost pid=' + $c.Id + ' start=' + $c.StartTime.ToString('HH:mm:ss.fff')) }
if (-not $alive2 -and $ch2.Count -eq 0) { Write-Output 'KABUL16: GECTI (konsol yok, loader 2sn icinde cikti)' }
elseif (-not $alive2 -and $ch2.Count -gt 0) {
    Write-Output 'KABUL16: kismi - loader cikti ama conhost kaldi'
    foreach ($c in $ch2) { Stop-Process -Id $c.Id -Force -ErrorAction SilentlyContinue }
} else { Write-Output 'KABUL16: GECMEDİ (loader 2sn sonra hala var)' }
