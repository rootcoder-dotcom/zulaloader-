$ErrorActionPreference='SilentlyContinue'
Remove-Item 'C:\zula\alt_test_out.txt','C:\zula\alt_test_err.txt' -Force
$p = Start-Process powershell -Verb RunAs -Wait -PassThru `
     -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File','C:\Users\Baran\Desktop\zula\tools\alt_tab_test.ps1' `
     -RedirectStandardOutput 'C:\zula\alt_test_out.txt' `
     -RedirectStandardError  'C:\zula\alt_test_err.txt'
'exit=' + $p.ExitCode
'--- out ---'
Get-Content 'C:\zula\alt_test_out.txt' -ErrorAction SilentlyContinue
'--- err ---'
Get-Content 'C:\zula\alt_test_err.txt' -ErrorAction SilentlyContinue
