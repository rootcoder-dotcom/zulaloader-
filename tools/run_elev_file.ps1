param([string]$Script)
$ErrorActionPreference = 'Continue'
$out = 'C:\zula\elev_out.txt'
Remove-Item $out -Force -ErrorAction SilentlyContinue
$arg = '/c powershell -NoProfile -ExecutionPolicy Bypass -File "' + $Script + '" > "' + $out + '" 2>&1'
$p = Start-Process -FilePath 'cmd.exe' -ArgumentList $arg -Verb RunAs -Wait -PassThru
'exit=' + $p.ExitCode
'--- out ---'
Get-Content $out -ErrorAction SilentlyContinue
