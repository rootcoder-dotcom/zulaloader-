param(
  [Parameter(Mandatory=$true)][string]$Target,
  [string]$Out = 'C:\zula\elev_out.txt'
)
$ErrorActionPreference = 'Continue'
Remove-Item $Out -Force -ErrorAction SilentlyContinue
$arg = '/c ""' + $Target + '"" > "' + $Out + '" 2>&1'
$p = Start-Process -FilePath 'cmd.exe' -ArgumentList $arg -Verb RunAs -Wait -PassThru
'exit=' + $p.ExitCode
'--- out ---'
Get-Content $Out -ErrorAction SilentlyContinue
