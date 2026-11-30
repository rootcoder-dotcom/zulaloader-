# Mevcut surec uzerinde 60 sn gozlem + cheat.log + crash olaylari (launcher acmaz)
$ErrorActionPreference = 'SilentlyContinue'
$log = "C:\zula\cheat.log"
$pid0 = 0
Get-Process zula -ErrorAction SilentlyContinue | ForEach-Object { $pid0 = $_.Id }
Write-Output ("hedef pid=" + $pid0)
$die = $null
for ($i = 0; $i -lt 12; $i++) {
    Start-Sleep -Seconds 5
    $alive = Get-Process -Id $pid0 -ErrorAction SilentlyContinue
    $el = ($i + 1) * 5
    if (-not $alive) { Write-Output "t=$el s :: zula.exe OLDU"; $die = $el; break }
    $notes = (Get-Content $log -ErrorAction SilentlyContinue | Measure-Object -Line).Lines
    Write-Output "t=$el s :: ayakta, cheat.log satir=$notes"
}
if (-not $die) { Write-Output "60 sn ayakta kaldi" }

Write-Output ""
Write-Output "==== cheat.log:"
Get-Content $log -ErrorAction SilentlyContinue

Write-Output ""
Write-Output "==== yeni crash olaylari (son 5 dk):"
$ev = Get-WinEvent -FilterHashtable @{ LogName = 'Application'; Id = 1000; StartTime = (Get-Date).AddMinutes(-5) }
foreach ($e in $ev) {
    $m = ($e.Message -split "`n") | Where-Object { $_ -match 'uygulama ad|Durum Kodu' }
    Write-Output ("$($e.TimeCreated) :: " + ($m -join ' | '))
}
