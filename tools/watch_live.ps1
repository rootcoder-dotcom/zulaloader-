# canli izleme: [hk] INSERT + [vis] + [menu] + [inp] yeni satirlar (300 sn)
$t0 = Get-Date
$seen = @{}
$pre = Select-String -Path 'C:\zula\overlay.log' -ErrorAction SilentlyContinue
foreach ($l in $pre) { $seen[$l.LineNumber] = $true }
Write-Output ('--- izleme basladi (onceki satir=' + @($pre).Count + '), 300 sn ---')
while (((Get-Date) - $t0).TotalSeconds -lt 300) {
    $cur = Select-String -Path 'C:\zula\overlay.log' -Pattern '\[hk\] INSERT|\[vis\]|\[menu\]|\[inp\]' -ErrorAction SilentlyContinue
    foreach ($l in $cur) {
        if (-not $seen.ContainsKey($l.LineNumber)) {
            $seen[$l.LineNumber] = $true
            Write-Output $l.Line
        }
    }
    $p = Get-Process ZulaHelper -ErrorAction SilentlyContinue
    if (-not $p) { Write-Output 'ZulaHelper OLDU'; break }
    Start-Sleep -Milliseconds 700
}
Write-Output '--- izleme bitti ---'
