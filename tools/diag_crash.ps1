# ZulaHelper cokme sebebi: Application Error / WER (son 20 dk)
$since = (Get-Date).AddMinutes(-20)
$ev = Get-WinEvent -FilterHashtable @{
    LogName = 'Application'
    StartTime = $since
} -ErrorAction SilentlyContinue | Where-Object {
    $_.Message -match 'ZulaHelper' -or $_.ProviderName -match 'Application Error|Windows Error Reporting'
}
if (-not $ev) { 'ZulaHelper ile ilgili event YOK'; exit 0 }
foreach ($e in $ev | Select-Object -First 10) {
    Write-Output ('=== ' + $e.TimeCreated.ToString('HH:mm:ss') + ' ' + $e.ProviderName + ' id=' + $e.Id + ' ===')
    Write-Output $e.Message
    Write-Output ''
}
# uygulama crash (0xc0000005 vs)
$crash = Get-WinEvent -FilterHashtable @{ LogName = 'Application'; Id = 1000; StartTime = $since } -ErrorAction SilentlyContinue
foreach ($c in $crash | Select-Object -First 5) {
    Write-Output ('CRASH ' + $c.TimeCreated.ToString('HH:mm:ss') + ': ' + $c.Message)
}
