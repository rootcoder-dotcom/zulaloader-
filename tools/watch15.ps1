# 15sn izleme: hk yasiyor + respond + log sonu
Start-Sleep -Seconds 15
$p = Get-Process ZulaHelper -ErrorAction SilentlyContinue
if ($p) {
    Write-Output ('ZulaHelper pid=' + $p.Id + ' respond=' + $p.Responding)
} else {
    Write-Output 'ZulaHelper YOK (oldu/olduruldu)'
}
'--- log son 12 ---'
Get-Content 'C:\zula\overlay.log' -Tail 12
