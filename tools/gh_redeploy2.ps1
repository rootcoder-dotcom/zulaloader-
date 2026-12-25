# gh_redeploy2.ps1 - YONETICI: overlay'i durdur, guncel binary'yi kopyala,
# oyunun GUNCEL pid'i ile yeniden baslat.
$ErrorActionPreference='Continue'
$z = Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $z) { 'HATA: zula yok'; exit 2 }
"pid=$($z.Id)"
Get-Process ZulaHelper -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 500
Copy-Item 'C:\Users\Baran\Desktop\zula\build\overlay.exe' 'C:\zula\overlay.exe' -Force
Copy-Item 'C:\Users\Baran\Desktop\zula\build\ZulaHelper.exe' 'C:\zula\ZulaHelper.exe' -Force
Remove-Item 'C:\zula\overlay.log' -Force -ErrorAction SilentlyContinue
Remove-Item 'C:\zula\ui.log' -Force -ErrorAction SilentlyContinue
Start-Process -FilePath 'C:\zula\ZulaHelper.exe' -ArgumentList '--pid',"$($z.Id)" -WorkingDirectory 'C:\zula'
Start-Sleep -Seconds 3
$o = Get-Process ZulaHelper -ErrorAction SilentlyContinue
if ($o) { "OK ZulaHelper pid=$($o.Id)" } else { 'ZulaHelper baslamadi' }
