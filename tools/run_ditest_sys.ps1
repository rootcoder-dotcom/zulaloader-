$ErrorActionPreference = 'Continue'
Set-Location 'C:\Users\Baran\Desktop\zula\build'
& '.\ditest.exe' 2>&1 | Out-String
'exit=' + $LASTEXITCODE
