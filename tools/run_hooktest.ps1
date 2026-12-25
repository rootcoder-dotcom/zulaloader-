$ErrorActionPreference = 'Continue'
if (Test-Path 'C:\zula\hooktest.log') { Remove-Item 'C:\zula\hooktest.log' -Force -ErrorAction SilentlyContinue }
$exe = 'C:\Users\Baran\Desktop\zula\build\hooktest.exe'
$p = Start-Process -FilePath $exe -Verb RunAs -Wait -PassThru
"exit=$($p.ExitCode)"
Start-Sleep -Milliseconds 300
if (Test-Path 'C:\zula\hooktest.log') { Get-Content 'C:\zula\hooktest.log' } else { 'log yok' }
