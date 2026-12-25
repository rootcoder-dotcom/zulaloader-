$ErrorActionPreference = 'Continue'
if (Test-Path 'C:\zula\hooktest.log') { Remove-Item 'C:\zula\hooktest.log' -Force -ErrorAction SilentlyContinue }
$exe = 'C:\Users\Baran\Desktop\zula\build\hooktest2.exe'
$p = Start-Process -FilePath $exe -Verb RunAs -PassThru
Start-Sleep -Milliseconds 200
"started pid=$($p.Id)"
