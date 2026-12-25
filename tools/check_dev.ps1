$ErrorActionPreference = 'Continue'
try {
  $h = [System.IO.File]::Open('\\.\zuladrv2','Open','ReadWrite')
  'ACILDI \\.\zuladrv2'
  $h.Close()
} catch {
  'HATA: ' + $_.Exception.Message
}
