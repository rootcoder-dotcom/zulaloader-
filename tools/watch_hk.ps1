# yeni [hk] INSERT/state satirlarini canli izle (90 sn) - eski satirlari tekrar yazmaz
$t0 = Get-Date
$seen = @{}
$pre = Select-String -Path 'C:\zula\overlay.log' -Pattern '\[hk\] INSERT|\[hk\] state' -ErrorAction SilentlyContinue
foreach ($l in $pre) { $seen[$l.LineNumber] = $true }
Write-Output ('--- izleme basladi (onceki hk satiri=' + @($pre).Count + '), 180 sn ---')
while (((Get-Date) - $t0).TotalSeconds -lt 180) {
    $cur = Select-String -Path 'C:\zula\overlay.log' -Pattern '\[hk\] INSERT|\[hk\] state' -ErrorAction SilentlyContinue
    foreach ($l in $cur) {
        if (-not $seen.ContainsKey($l.LineNumber)) {
            $seen[$l.LineNumber] = $true
            Write-Output $l.Line
        }
    }
    $p = Get-Process ZulaHelper -ErrorAction SilentlyContinue
    if (-not $p) { Write-Output 'ZulaHelper OLDU'; break }
    Start-Sleep -Milliseconds 800
}
Write-Output '--- izleme bitti ---'
