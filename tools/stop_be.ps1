$ErrorActionPreference = 'Continue'
'--- stop BEDaisy ---'
sc.exe stop BEDaisy
'--- stop BEService ---'
sc.exe stop BEService
Start-Sleep -Seconds 3
'--- query ---'
sc.exe query BEDaisy
sc.exe query BEService
