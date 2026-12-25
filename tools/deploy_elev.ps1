# elevated overlay deploy: kopyala, eski overlay'i kapat, log temizle, yonetici baslat
$ErrorActionPreference='SilentlyContinue'
$z = Get-Process zula | Select-Object -First 1
if (-not $z) { Write-Output 'HATA: zula yok'; exit 1 }
Write-Output ('zula pid=' + $z.Id)
Get-Process ZulaHelper | Stop-Process -Force
Start-Sleep -Milliseconds 500
Copy-Item 'C:\Users\Baran\Desktop\zula\build\ZulaHelper.exe' 'C:\zula\ZulaHelper.exe' -Force
$shSrc = 'C:\Users\Baran\Desktop\zula\build\shinput\dinput8.dll'
$shDst = 'C:\Zula\Game\dinput8.dll'
if (Test-Path $shSrc) {
    $old = if (Test-Path $shDst) { (Get-Item $shDst).Length } else { -1 }
    if ($old -ne (Get-Item $shSrc).Length) {
        if ($old -ge 0) { Copy-Item $shDst ($shDst + '.bak_' + (Get-Date -Format 'yyyyMMdd_HHmmss')) -Force }
        Copy-Item $shSrc $shDst -Force
        Write-Output 'dinput8 proxy -> C:\Zula\Game (oyun yeniden baslatilinca etkin)'
    } else {
        Write-Output 'dinput8 proxy zaten guncel'
    }
}
Remove-Item 'C:\zula\overlay.log' -Force
Remove-Item 'C:\zula\watch.log' -Force
Start-Process -FilePath 'C:\zula\ZulaHelper.exe' -ArgumentList '--pid',"$($z.Id)" -WorkingDirectory 'C:\zula' -Verb RunAs
Start-Sleep -Seconds 4
Write-Output '--- overlay.log ---'
Get-Content 'C:\zula\overlay.log' -ErrorAction SilentlyContinue | Select-Object -First 25
$o = Get-Process ZulaHelper -ErrorAction SilentlyContinue
if ($o) { Write-Output ('ZulaHelper pid=' + $o.Id + ' yasiyor') } else { Write-Output 'ZulaHelper YOK (UAC reddedilmis olabilir)' }
