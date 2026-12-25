$ErrorActionPreference='Continue'
$k = 'C:\Users\Baran\Desktop\zula\deps\kdmapper\kdmapper\kdmapper.exe'
$d = 'C:\zula\zuladrv.sys'
$out = 'C:\zula\kdmap_out.txt'
Remove-Item $out -Force -ErrorAction SilentlyContinue
$arg = "/c `"`"$k`" `"$d`" > `"$out`" 2>&1`""
$p = Start-Process -FilePath 'cmd.exe' -ArgumentList $arg -WorkingDirectory (Split-Path $k) -Verb RunAs -Wait -PassThru
'exit=' + $p.ExitCode
'--- out ---'
Get-Content $out -ErrorAction SilentlyContinue | Select-Object -Last 60
