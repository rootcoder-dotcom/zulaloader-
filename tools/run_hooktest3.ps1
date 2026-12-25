$ErrorActionPreference = 'Continue'
"8 saniye sonra UAC cikacak..."
Start-Sleep -Seconds 8
if (Test-Path 'C:\zula\hooktest3.log') { Remove-Item 'C:\zula\hooktest3.log' -Force -ErrorAction SilentlyContinue }
$exe = 'C:\Users\Baran\Desktop\zula\build\hooktest3.exe'
$p = Start-Process -FilePath $exe -Verb RunAs -PassThru
if (-not $p) { 'UAC reddedildi'; exit 1 }
Start-Sleep -Seconds 15
if (Test-Path 'C:\zula\hooktest3.log') { Get-Content 'C:\zula\hooktest3.log' } else { 'log yok' }
