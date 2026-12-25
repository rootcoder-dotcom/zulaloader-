$ErrorActionPreference = 'Continue'
'--- whoami ---'
whoami
'--- device open ---'
try {
  $h = [System.IO.File]::Open('\\.\zuladrv2','Open','ReadWrite')
  'ACILDI \\.\zuladrv2'
  $h.Close()
} catch {
  'HATA: ' + $_.Exception.Message
}
'--- globalroot ---'
try {
  $h2 = [System.IO.File]::Open('\\.\GLOBALROOT\Device\zuladrv2','Open','ReadWrite')
  'ACILDI GLOBALROOT'
  $h2.Close()
} catch {
  'HATA2: ' + $_.Exception.Message
}
