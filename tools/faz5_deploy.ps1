$ErrorActionPreference='SilentlyContinue'
# --- deploy ---
cmd /c "C:\zula\loader.exe --console eject" | Out-Null
Start-Sleep -Milliseconds 800
Copy-Item 'C:\Users\Baran\Desktop\zula\build\ZulaHelper.exe' 'C:\zula\ZulaHelper.exe' -Force
Copy-Item 'C:\Users\Baran\Desktop\zula\build\loader.exe' 'C:\zula\loader.exe' -Force
Remove-Item 'C:\zula\overlay.log' -Force
Remove-Item 'C:\zula\watch.log' -Force

# --- overlay baslat ---
$z = Get-Process zula | Select-Object -First 1
if (-not $z) { Write-Output 'HATA: zula yok'; exit 1 }
Start-Process -FilePath 'C:\zula\ZulaHelper.exe' -ArgumentList '--pid',"$($z.Id)" -WorkingDirectory 'C:\zula'
Start-Sleep -Seconds 3

Write-Output '--- overlay.log (baslangic) ---'
Get-Content 'C:\zula\overlay.log' | ForEach-Object { Write-Output ("  " + $_) }

Write-Output '--- loader scan (acknex_ver + modul) ---'
cmd /c "C:\zula\loader.exe --console scan"
Write-Output ("kod=" + $LASTEXITCODE)

Write-Output '--- loader status (halka) ---'
cmd /c "C:\zula\loader.exe --console status"
Write-Output ("kod=" + $LASTEXITCODE)
