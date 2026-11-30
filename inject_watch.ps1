# ERKEN ENJEKSIYON: launcher acilir, yeni zula.exe pidi cikar cikmaz
# (d3d9.dll henuz yuklenmeden) test_inject --pid ile hedeflenir.
# Sonra 60 sn gozlem + cheat.log + crash olaylari.
$ErrorActionPreference = 'SilentlyContinue'

$old = @()
Get-Process zula -ErrorAction SilentlyContinue | ForEach-Object { $old += $_.Id }
Write-Output ("==== mevcut zula pid'leri: " + ($old -join ','))

Write-Output "==== launcher baslatiliyor (yeni pid bekleniyor)..."
Start-Process -FilePath "C:\Zula\zula_launcher.exe"

$new = 0
for ($i = 0; $i -lt 600; $i++) {          # en fazla 120 sn (launcher login gecisi yavas)
    Start-Sleep -Milliseconds 100
    $cur = @(Get-Process zula -ErrorAction SilentlyContinue | ForEach-Object { $_.Id })
    foreach ($c in $cur) {
        if ($old -notcontains $c) { $new = $c; break }
    }
    if (-not $new -and $old.Count -eq 0 -and $cur.Count -gt 0) { $new = $cur[0] }
    if ($new) { break }
}
if (-not $new) {
    Write-Output "[!] yeni pid cikmadi - mevcut pid kullanilacak"
    $new = @() ; Get-Process zula -ErrorAction SilentlyContinue | ForEach-Object { $new += $_.Id }
    if ($new.Count) { $new = $new[-1] }
}
if (-not $new) { Write-Output "[!] zula.exe hiç yok"; exit 1 }

Write-Output "==== YENI pid=$new -> aninda enjeksiyon"
$log = "C:\zula\cheat.log"
Remove-Item $log -ErrorAction SilentlyContinue

$t0 = Get-Date
& "C:\Users\Baran\Desktop\zula\build\test_inject.exe" --pid $new 2>&1 |
    ForEach-Object { Write-Output $_ }
Write-Output ("enjeksiyon suresi: " + [int]((Get-Date) - $t0).TotalSeconds + " sn")

Write-Output ""
Write-Output "==== enjeksiyon sonrasi 60 sn gozlem:"
$die = $null
for ($i = 0; $i -lt 12; $i++) {
    Start-Sleep -Seconds 5
    $alive = Get-Process -Id $new -ErrorAction SilentlyContinue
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
Write-Output "==== yeni crash olaylari:"
$ev = Get-WinEvent -FilterHashtable @{ LogName = 'Application'; Id = 1000; StartTime = (Get-Date).AddMinutes(-3) }
foreach ($e in $ev) {
    $m = ($e.Message -split "`n") | Where-Object { $_ -match 'uygulama ad|Durum Kodu' }
    Write-Output ("$($e.TimeCreated) :: " + ($m -join ' | '))
}
