# hang anlarinin ONCESINDEKI log satirlari (pattern var mi?)
$times = @('01:39:5','01:40:0','01:40:4','01:52:2','01:55:5','01:56:1')
$all = Get-Content 'C:\zula\overlay.log'
foreach ($t in $times) {
    Write-Output ('======== pencere ' + $t + ' ========')
    $all | Where-Object { $_ -match ('^\[' + [regex]::Escape($t)) } | ForEach-Object { $_ }
}
Write-Output '======== log toplam satir ========'
Write-Output $all.Count
