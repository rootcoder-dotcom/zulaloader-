$ErrorActionPreference='SilentlyContinue'
$l=Get-Content 'C:\Zula\acklog.txt'
for ($i=0; $i -lt $l.Count; $i++) {
  if ($l[$i] -match 'DEVICENOTRESET|Reset3DEnvironment|3D Hardware|Program aborted|ACTIVATEAPP') {
    Write-Output (($i+1).ToString()+': '+$l[$i])
  }
}
