# 75 sn boyunca zula sureclerini ve crash olaylarini gozlemler (enjeksiyonsuz kontrol)
$ErrorActionPreference = 'SilentlyContinue'
$t0 = Get-Date
for ($i = 0; $i -lt 15; $i++) {
    Start-Sleep -Seconds 5
    $ps = Get-Process | Where-Object { $_.ProcessName -match '^zula' } |
          ForEach-Object { "$($_.ProcessName):$($_.Id)" }
    $el = [int]((Get-Date) - $t0).TotalSeconds
    Write-Output ("t=$el s :: " + ($ps -join '  '))
}
Write-Output ""
Write-Output "==== bu surede yeni Event 1000 (crash):"
$ev = Get-WinEvent -FilterHashtable @{ LogName = 'Application'; Id = 1000; StartTime = $t0 }
foreach ($e in $ev) {
    $m = ($e.Message -split "`n") | Where-Object { $_ -match 'uygulama ad|Durum Kodu|mod.l ad' }
    Write-Output ("$($e.TimeCreated) :: " + ($m -join ' | '))
}
if (-not $ev) { Write-Output "(crash yok - oyun ayakta)" }

Write-Output ""
Write-Output "==== cheat.log (enjeksiyon olmadiysa bos olmali):"
Get-Content "C:\zula\cheat.log" -ErrorAction SilentlyContinue

Write-Output ""
Write-Output "==== zula.exe yuklu gfx DLL:"
$p = Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1
if ($p) {
    $p.Modules | Where-Object { $_.ModuleName -match 'd3d|dxgi|dx' } |
        ForEach-Object { Write-Output $_.ModuleName }
} else {
    Write-Output "(zula.exe su an yok)"
}
