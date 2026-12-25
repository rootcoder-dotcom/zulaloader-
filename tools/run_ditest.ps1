$ErrorActionPreference = 'Continue'
Copy-Item 'C:\Users\Baran\Desktop\zula\build\ditest.exe' 'C:\Zula\Game\ditest.exe' -Force
Remove-Item 'C:\zula\shinput.log' -Force -ErrorAction SilentlyContinue
Set-Location 'C:\Zula\Game'
& '.\ditest.exe' 2>&1 | Out-String
'exit=' + $LASTEXITCODE
'--- shinput.log ---'
Get-Content 'C:\zula\shinput.log' -ErrorAction SilentlyContinue
