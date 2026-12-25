$ErrorActionPreference = 'Continue'
if (Test-Path 'C:\zula\hidtest.log') { Remove-Item 'C:\zula\hidtest.log' -Force -ErrorAction SilentlyContinue }
"20 saniye sonra UAC cikacak - lutfen 'Evet' de..."
Start-Sleep -Seconds 20
$exe = 'C:\Users\Baran\Desktop\zula\build\hidtest.exe'
$p = Start-Process -FilePath $exe -Verb RunAs -PassThru
if (-not $p) { 'UAC reddedildi'; exit 1 }
"UAC onaylandi, test exe basladi (pid=$($p.Id)). Iki bip duydugunda 12 sn boyunca fare + INSERT bas."
Start-Sleep -Seconds 22
"--- hidtest.log ---"
if (Test-Path 'C:\zula\hidtest.log') { Get-Content 'C:\zula\hidtest.log' } else { 'log yok' }
