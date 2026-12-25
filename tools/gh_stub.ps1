# gh_stub.ps1 - FAZ H icin shinput stub'ini SURUCU IOCTL ile haritalar.
#   powershell -File tools\gh_stub.ps1
# Proxy (dinput8.dll) BE tarafindan engellendiginde H kaniti bu yolla alinir.
# stub_inject OpenProcess ile err=5 verir; stub_map zuladrv2 IOCTL kullanir.
$ErrorActionPreference = 'Continue'
$z = Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $z) { 'YOK: zula.exe yok'; exit 2 }
"zula pid=$($z.Id)"
$bat = 'C:\zula\gh_stub_run.bat'
$out = 'C:\zula\stub_out.txt'
Remove-Item $out -Force -ErrorAction SilentlyContinue
@(
  '@echo off',
  '"C:\zula\stub_map.exe" "C:\zula\shinput_stub.dll" ' + $z.Id + ' > "' + $out + '" 2>&1',
  'exit /b %errorlevel%'
) | Set-Content -Path $bat -Encoding Ascii
$p = Start-Process -FilePath $bat -Verb RunAs -Wait -PassThru
'exit=' + $p.ExitCode
'--- stub_out ---'
Get-Content $out -ErrorAction SilentlyContinue | Select-Object -Last 12
'--- shinput.log ---'
Get-Content C:\zula\shinput.log -Tail 10 -ErrorAction SilentlyContinue
