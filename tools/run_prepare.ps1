$ErrorActionPreference = 'Continue'
$p = Start-Process -FilePath 'cmd.exe' -ArgumentList '/c','C:\Users\Baran\Desktop\zula\prepare_kdmapper.bat' -Verb RunAs -Wait -PassThru
'exit=' + $p.ExitCode
'--- prepare log ---'
Get-Content 'C:\Users\Baran\Desktop\zula\prepare_kdmapper_log.txt' -ErrorAction SilentlyContinue
