$ErrorActionPreference='SilentlyContinue'
'--- ZulaHelper / loader / conhost ---'
Get-CimInstance Win32_Process -Filter "Name='ZulaHelper.exe' OR Name='loader.exe' OR Name='conhost.exe' OR Name='overlay.exe'" |
  Select-Object ProcessId,ParentProcessId,Name,CommandLine | Format-Table -AutoSize -Wrap | Out-String
'--- ZulaHelper parent zinciri ---'
$zh = Get-CimInstance Win32_Process -Filter "Name='ZulaHelper.exe'" | Select-Object -First 1
if ($zh) {
  'ZulaHelper pid=' + $zh.ProcessId + ' parent=' + $zh.ParentProcessId + ' cmd=' + $zh.CommandLine
  $par = Get-CimInstance Win32_Process -Filter ("ProcessId=" + $zh.ParentProcessId) | Select-Object -First 1
  if ($par) { 'parent ad=' + $par.Name + ' cmd=' + $par.CommandLine } else { 'parent yok (cikmis)' }
} else { 'ZulaHelper yok' }
'--- fps satirlari ---'
Get-Content 'C:\zula\overlay.log' | Select-String -Pattern '\[fps\]|\[perf\]' | Select-Object -Last 6 | ForEach-Object { $_.Line }
