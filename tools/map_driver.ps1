$ErrorActionPreference='Continue'
$k = 'C:\Users\Baran\Desktop\zula\deps\kdmapper\kdmapper\kdmapper.exe'
$d = 'C:\zula\zuladrv.sys'
$out = 'C:\zula\kdmap_out.txt'
$err = 'C:\zula\kdmap_err.txt'
Remove-Item $out,$err -Force -ErrorAction SilentlyContinue
$p = Start-Process -FilePath $k -ArgumentList "`"$d`"" -WorkingDirectory (Split-Path $k) -Verb RunAs -Wait -PassThru -RedirectStandardOutput $out -RedirectStandardError $err
'exit=' + $p.ExitCode
'--- out ---'
Get-Content $out -ErrorAction SilentlyContinue | Select-Object -Last 40
'--- err ---'
Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 20
